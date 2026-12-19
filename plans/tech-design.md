# 技术方案 — GTA5 载具持久化保存 mod（当前实现）

> 本文档描述**当前仓库的实际实现**，与代码逐文件核对过。
> 需求与现状见 `plans/mvp.md`。含实测踩坑记录，避免重复走弯路。

## 1. 总览

```
GTA5 进程
 ├─ ScriptHookV.dll（用户提供，Enhanced 版 + xinput1_4.dll 加载器）
 │    ├─ scriptRegister ──────────► ScriptMain 纤维（脚本线程：所有 native 调用/存储变更/UI 绘制）
 │    └─ keyboardHandlerRegister ─► 键盘 hook（主线程：只投递 VK 码到 KeyRing）
 │
 └─ VehicleSave.asi
      ├─ script_main    主循环状态机
      ├─ native_menu    原生绘制菜单 + 屏幕键盘（DX11/DX12 通吃）
      ├─ vehicle_service capture / apply / identify / summon / findAndRemoveOld / sync
      ├─ vehicle_store  lists.json + lists/<id>.json + config.json（原子写盘）
      ├─ snapshot(_json) 快照结构与序列化
      ├─ natives        native 封装（哈希经 alloc8or DB 校验）
      ├─ vehicle_types  类别判定 / 召唤朝向 / Decor id 编解码
      ├─ keyring        键盘事件 SPSC 环（主线程 → 脚本线程）
      ├─ log            vsave.log
      └─ util/globals   路径/原子写/编码转换、全局对象声明
```

**线程模型**：所有 native 调用、存储变更、菜单绘制都在 **SHV 脚本线程**（`scriptRegister` 的纤维）；键盘 hook 在主线程只做 `g_keys.push(vk)`（无锁 SPSC 环）。**没有 Present hook、没有 ImGui、没有窗口子类化**——完全不碰渲染管线，因此 DX11（Legacy）/DX12（Enhanced）通吃。

## 2. 与 ScriptHookV 的集成

- 链接 SDK 的 `ScriptHookV.lib`（仅导入库，不重分发 SHV 本体）；SDK 头文件来自镜像仓库（`vendor/shv_sdk`）
- `DllMain`：`vlog::init()` → `scriptRegister` → `keyboardHandlerRegister`；卸载时反注册
- 主循环：`WAIT(0)` 每帧；守卫 `NETWORK_IS_SESSION_STARTED()`（在线模式跳过）与 `GET_IS_LOADING_SCREEN_ACTIVE()`（读条/过场暂停）
- **KeyboardHandler 只投递非重复按下沿的 VK 码**；F6/F7 的处理在脚本线程（menu::tick）完成

### 实测要点（Enhanced，SHV 1158.13）

| 事实 | 影响 |
|---|---|
| GTA5_Enhanced.exe 不导入 dinput8.dll | ASI 加载器必须用 **xinput1_4.dll**（SHV 包或 Ultimate ASI Loader） |
| SHV Enhanced 无 `getNativeHandler` 导出 | `requireNative()` 存在性检查退化为"默认存在"（Legacy 上有效） |
| SHV 对 legacy PC 哈希做运行时翻译 | 代码统一使用 legacy 哈希 |

## 3. 数据模型（与 `snapshot_json.cpp` 一致）

文件布局：

```
<游戏目录>/VehicleSave/
├─ lists.json        // 列表索引 { version, next_list, lists:[{id,name,created}] }
├─ config.json       // { version, active_list, show_vehicle_name }（可能不存在，load 有回退）
├─ lists/<id>.json   // 每列表：{ version, next_id, vehicles:[{ id, name, snapshot:{...}, last_pos:[x,y,z] }], pinned:[条目id…] }
├─ use_fallback.txt  // 兜底标记：存在 = 本次及以后写入 %LOCALAPPDATA%\VehicleSave（内容为兜底路径）
└─ vsave.log
```

快照 JSON（`snapshot` 字段，写入端嵌套、读取端兼容扁平旧格式）：

```jsonc
{
  "model": "<显示名>", "model_hash": 486987393, "plate": "67OGO843", "category": 2,
  "plate_index": 0,                       // 车牌样式 0-5（2026-12-11 新增；-1=旧档跳过）
  "roof_state": 0,                        // 敞篷顶篷 0=关 2=开（新增；-1=跳过）
  "colors": { "primary": 3, "secondary": 3, "pearl": 23, "wheel_color": 156,
              "interior": 0, "dashboard": 0, "enveff": 0.376 },
  "mods":   { "kit": 0, "custom_tires": false,
              "items": { "<modType>": <idx> },        // 全量 map（int 键手动转字符串，nlohmann 不支持 int 键）
              "variations": { "23": 1 }, "extras": { "12": true } },
  // "kit" 键保留但恒写 0、读取端忽略：modkit 不再持久化（GET 是全局 id，SET 只认每车序号 0）
  "wheels": { "type": 3, "bulletproof": false, "drift_tires": false,
              "smoke_color": [255,255,255], "smoke_enabled": false },
  "toggles": { "neon": [f,f,f,f], "neon_color": [255,0,255], "xenon": false,
               "xenon_color": -1, "turbo": false, "window_tint": -1,
               "livery": -1, "livery2": -1 }      // xenon_color 0-12，255/未设置→-1 跳过（新增）
}
```

写盘：`writeFileAtomic` = 写 `<file>.tmp` → `MoveFileExW(REPLACE_EXISTING)`。所有变更（保存/改名/删除/切列表/同步）**同步执行写盘**，满足"立即持久化"。

**写盘可靠性（实测教训，必须保留）**：
- `writeFileAtomic` 失败即记日志（步骤 + Win32 错误码；err=5 多半是目标文件被其他程序占用，如编辑器开着该文件——曾因此静默丢掉整晚的同步数据）
- `flushActive()` 返回 bool；失败置**脏标记**，主循环每秒重试直到成功（成功 toast"载具数据已补写保存"）
- 连续 10 次失败 → 自动切 `%LOCALAPPDATA%\VehicleSave` 兜底：先复制主目录数据（lists.json/config.json/lists/*.json），主目录留 `use_fallback.txt` 标记，下次启动沿用；切换时 toast 提示（`consumeFallbackNotice`）
- `flushActive` 捕获 json 序列化异常（防无效 UTF-8 之类炸脚本线程）
- DLL detach 时若 `isDirty()` 做最后一次落盘（纯文件 IO，不碰 native）
- `listFilePath` 必须走 `basePath()`（兜底感知）——曾写死主目录导致切兜底后数据仍写原处

`last_pos`：条目级"最后已知位置"。保存时写入；驾驶已识别车时 1Hz 内存更新；**下车瞬间 flush 落盘**；召唤失败删除旧车前作为搜索锚点。

`pinned`（M5）：列表级"固定车辆槽位"（条目 id 数组，**数组顺序=槽位顺序**，"装备栏"语义）。读取端缺字段=空（旧文件天然兼容，不 bump 版本），且只保留仍存在的条目 id（防手改/损坏）；`removeById` 同步移出；`pin/unpin` 追加/移除后立即 flush。每列表独立（随列表文件存取）。

## 4. 快照：采集（capture）与应用（apply）

### 4.1 capture（`vehicle_service.cpp`，7 组打点，verbose 日志）

| 数据 | Native | 备注 |
|---|---|---|
| 车型/类别/车牌 | `GET_ENTITY_MODEL` / `GET_VEHICLE_CLASS` / `GET_VEHICLE_NUMBER_PLATE_TEXT` | plate 为 char* 返回 |
| 主/副色 | `GET_VEHICLE_COLOURS(veh, int*, int*)` | 输出指针 |
| 珍珠/轮毂色 | `GET_VEHICLE_EXTRA_COLOURS(veh, int*, int*)` | 输出指针 |
| 内饰/仪表台色 | `GET_VEHICLE_EXTRA_COLOUR_5/6(veh, int*)` | **输出指针**（曾因传值崩溃） |
| enveff | `GET_VEHICLE_ENVEFF_SCALE(veh)` → float | 未量化（已知噪音源） |
| mod kit | ~~`GET_VEHICLE_MOD_KIT`~~ **不再持久化**（2026-12-11） | GET 返回全局 kit id（如 95/104），SET 只接受每车序号 0，回传会导致改装应用整体失效 |
| 改装件 | `GET_NUM_VEHICLE_MODS(veh,t)` × t=0..49 → `GET_VEHICLE_MOD` → `GET_VEHICLE_MOD_VARIATION`(仅 t=23/24) | idx<0 跳过；t=23 的 variation 同时写入 customTires（轮胎 variation 即自定义胎纹标志） |
| extras | `DOES_EXTRA_EXIST` + `IS_VEHICLE_EXTRA_TURNED_ON` × i=0..15 | |
| 轮子 | `GET_VEHICLE_WHEEL_TYPE`、`GET_VEHICLE_TYRES_CAN_BURST`（取反=防爆胎）、`GET_DRIFT_TYRES_SET`（漂移胎）、`GET_VEHICLE_TYRE_SMOKE_COLOR(veh,int*,int*,int*)` | |
| 开关 | `IS_TOGGLE_MOD_ON`（18 涡轮/20 烟雾/22 氙气）+ `GET_VEHICLE_XENON_LIGHT_COLOR_INDEX`（0-12，255→-1 跳过） | |
| 车牌样式 | `GET_VEHICLE_NUMBER_PLATE_TEXT_INDEX`（0-5，越界→-1 跳过） | 不在 mod 槽位体系内 |
| 敞篷顶篷 | `IS_VEHICLE_A_CONVERTIBLE(F)` → `GET_CONVERTIBLE_ROOF_STATE`（仅记 0=关/2=开，过渡态跳过） | 不在 mod 槽位体系内 |
| 霓虹 | `GET_VEHICLE_NEON_ENABLED(veh,i)` ×4 + `GET_VEHICLE_NEON_COLOUR(veh,int*,int*,int*)` | |
| 贴膜/涂装 | `GET_VEHICLE_WINDOW_TINT` / `GET_VEHICLE_LIVERY` / `GET_VEHICLE_LIVERY2` | -1 = 跳过 |

**不采集**：损伤、血量、变形、着火、油量、位置（位置单独存 last_pos）、乘客。
**未采集**（已知缺口）：自定义 RGB 车漆（`GET_IS_VEHICLE_*_COLOUR_CUSTOM` / `GET_VEHICLE_CUSTOM_*_COLOUR` 一族）。
**注意**：`customTires` 曾恒为 false 造成"每秒永久差异反复重写"——现已用轮组 mod 的 variation 读取修复。

所有 capture/apply 的封装带 `requireNative()` 存在性检查（Enhanced 上退化为直通）。

### 4.2 apply（顺序敏感）

```
SET_VEHICLE_MOD_KIT(veh, 0)   ← 固定 0（SET 只接受每车 kit 序号；快照里 GET 的
                                全局 kit id 如 95 回传会静默失效并连带所有改装失败）
→ SET_VEHICLE_NUMBER_PLATE_TEXT（非空）+ SET_VEHICLE_NUMBER_PLATE_TEXT_INDEX（≥0）
→ SET_VEHICLE_WHEEL_TYPE（先轮型再改装件，防覆盖）
→ SET_VEHICLE_TYRES_CAN_BURST(=!防爆胎) + SET_DRIFT_TYRES(漂移胎)
→ 逐个 SET_VEHICLE_MOD(t, idx, ct)：ct 仅对 23 传 customTires / 24 传各自
   variation（缺省回退 customTires 兼容旧档），其余槽位恒 FALSE
→ TOGGLE_VEHICLE_MOD 18/22/20 + SET_VEHICLE_TYRE_SMOKE_COLOR
   + SET_VEHICLE_XENON_LIGHT_COLOR_INDEX（开氙气且 ≥0 时）
→ SET_VEHICLE_NEON_ENABLED ×4 + SET_VEHICLE_NEON_COLOUR
→ SET_VEHICLE_COLOURS + SET_VEHICLE_EXTRA_COLOURS + SET_VEHICLE_EXTRA_COLOUR_5/6
→ SET_VEHICLE_WINDOW_TINT（≥0）+ SET_VEHICLE_LIVERY/2（≥0）
→ SET_VEHICLE_EXTRA × extras
→ SET_VEHICLE_ENVEFF_SCALE（≥0）
→ 敞篷顶篷：IS_VEHICLE_A_CONVERTIBLE(F) 且 roofState≥0 → RAISE/LOWER(instant)
→ 收尾：SET_VEHICLE_DIRT_LEVEL(0)、SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER(TRUE)
```

已知缺陷：LSC 购买的 RGB 自定义漆此路径无效（见 mvp.md 已知问题 1）。

## 5. 唯一性识别（会话内）

锚点 = 条目 `id`（自增）。Decor 编码：`0x5653 << 16 | (id & 0xFFFF)`（magic 校验）。

```
identify(veh):
  1. entityMap[handle] → id        // 保存/召唤/ensureBound 时登记，500ms 清理死实体
  2. DECOR_EXIST_ON(veh,"vsave_id") → DECOR_GET_INT → 解码校验 → id
  3. 都没有 → 0（未保存）
```

实测：**Decor 不跨游戏存档持久**；mod 召唤的车是任务实体**不进存档**（重启消失，无堆积）。
跨会话识别暂无方案（规划中的"车型+车牌收养"未实施）。

## 6. 召唤（summon，8 步打点）

```
[1/8] 取条目；identify(玩家当前车) == entryId → 禁止"正在驾驶目标载具"
[2/8] 移除旧车：
      ├─ 会话映射命中 → IS_ENTITY_A_MISSION_ENTITY(2a) → 非任务则 SET_ENTITY_AS_MISSION_ENTITY(2b)
      │                → DELETE_VEHICLE(&handle)(2c)     ← 全部 SEH 包裹，崩溃则跳过并记日志
      └─ 未命中 → findAndRemoveOld()（见下）
[3/8] REQUEST_MODEL → WAIT(0) 循环等加载，200 帧(~3s) 超时报"载具模型加载失败"
[4/8] 玩家坐标 + 前向向量
[5/8] 落点：8 方向（前/±45/±90/±135/后）× 5 距离（base/+2/+5/+9/+15）搜索；
      非船每点要求 GET_GROUND_Z（失败从 z+6 重探）+ 合理性校验
      （gz ∈ 玩家z-5..+3，拒悬崖/海底；水面高于 gz 拒淹车）。
      室内过滤已移除（2026-12-12 实测：Vespucci 海滩/码头整片室外被 interior
      代理覆盖，GET_INTERIOR_AT_COORDS 恒非 0，误毙全部落点；探地+落差+水面
      校验已足够，玩家在室内时车就近生成属合理行为）；
      候选全失败走兜底链（仅陆载）：GET_SAFE_COORD_FOR_PED →
      GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(1,3.0,0) → 玩家前方 4m 玩家脚下高度
      （船仍保留"附近没有水面"语义）
[6/8] CREATE_VEHICLE(model,x,y,z,heading,F,F,F) → SET_ENTITY_AS_MISSION_ENTITY(T,T)
      → 非船 SET_VEHICLE_ON_GROUND_PROPERLY
      heading = spawnHeadingForClass(cls, atan2f(dx,dy)·57.296)：
        摩托/自行车/飞机 = a+180（车头朝玩家）；其余 = a-90（左侧驾驶位朝玩家）
[7/8] apply(snapshot)（verbose）→ **改装落盘校验**：modsAppliedOk 逐项回读
      （改装件槽值/轮组 variation/轮型/涡轮·氙气·胎烟开关/车牌样式），
      不一致则 WAIT(0) 重试 apply（≤5 次）——Enhanced 上 CREATE_VEHICLE 同帧的
      SET 可能被静默丢弃（2026-12-11 实测：远途 R 尾翼/轮毂/侧裙全丢，且 kit
      回传 95 加剧了失败）；重试仍失败 → toast 警告，绝不静默
      → **归一化回读**：立即 capture 一次，有差异则 logDiff 逐字段打印（verbose）；
      **仅当回读的改装项 ⊇ 存储项时才采纳回读值**——应用失败时的新车必然缺改装，
      直接采信会把存档里的改装永久清空（同日实测事故：尾翼数据被抹）；不采纳时
      保留原快照并记日志。防伪差异反复写盘的初衷不变（实测案例：
      LSC 临时挂的 modKit 104 新车上 SET 后 GET 仍回 0，modKit 已不持久化）
[8/8] SET_VEHICLE_ENGINE_ON(false) + SET_VEHICLE_DOORS_LOCKED(1=解锁) + bind(新句柄)
```

### findAndRemoveOld（跨会话旧车定向查找）

锚点 = `last_pos`（有效时）+ 玩家位置；半径 80/300/1000 逐级扩大；
`GET_CLOSEST_VEHICLE(x,y,z,半径, modelHash, flags=127)`（flags 127 未充分验证，偶发漏检时先查这里）；
候选车必须 **Decor 匹配或车牌精确匹配** 才删（防误删同款路车，实测有效）；玩家驾驶的候选跳过；SEH 删除。

## 7. 改车同步（1Hz 轮询 + 去抖 + 下车补采）

- 驾驶已识别载具时每秒 `syncIfChanged`：更新内存 lastPos → capture → 与条目快照比对
- **去抖提交**：与存储有差异的采集结果先作为"候选"暂存，**须连续稳定 ≥2.5s（`kStableMs`）才提交落盘**。
  过滤改车王出场时"还原→逐项应用购买项"的每秒跳变与预览色快速切换，只落最终稳定状态
- 候选不匹配存储时重置计时；与存储一致即清候选。写盘成功才 toast"载具修改已同步"；
  写盘失败记日志（脏标记重试兜底），不弹成功提示
- **下车补采**：离开已识别载具时安排 +2s/+6s/+12s 延迟回读（`scheduleExitChecks`/`tickDeferred`），
  兜住"开出改车王立刻下车/购买项在出场后才生效"的竞态；同车重复下车会重置
- 离开载具瞬间：`updateLastSeen(flush=true)` 落盘最后位置
- 采集/提交共用 `syncDebounced`（候选状态按 entryId 区分，切列表 `clearIdentity` 时清空）
- 实测验证（2026-12-09）：LSC 改主色→关游戏→重启→召唤，颜色正确还原；
  召唤后回读与存储逐字段一致（无 diff[summon]，上车不弹伪同步）

## 8. UI（原生绘制，`native_menu.cpp`，M5 重构为单页双 Tab 布局）

- 绘制：`DRAW_RECT` 面板/标题栏/栏头/行格（外框+内填两个矩形拼描边）+ 文本 natives；
  **font 7 + UTF-8 直传**（实测中文正常；勿用其他字体/编码）
- **布局（M5）**：单页双 Tab，自上而下 = 标题栏（车辆保存器）→ 按钮区（保存当前载具 / 小地图显示开关，
  **宽度按文字内容自适应**（`textWidth` 估算：CJK≈0.05×scale/ASCII≈0.024×scale，标定自标题栏实测）、
  左对齐排布、**圆角**（`DRAW_RECT` 竖切 20 细带按圆弧内缩近似，rad≈0.006，不用 sprite 贴图——依赖纹理字典 Enhanced 上不可靠））
  → Tab 区（当前列表名 / 列表管理）→ 内容区（固定 8 行高，空槽位画暗色占位格，切 Tab 不跳版）→ 页脚提示
  - "车辆"Tab：所有车辆│固定车辆 双栏（仓库/装备栏），各自独立滚动；左栏已固定条目加"[固定]"标记
  - "列表管理"Tab：单栏（列表行 + 栏尾"[新建列表]"行）；点击/Enter 直接切换当前列表；R=重命名、D×2=删除
- **焦点区域模型（键盘）**：Tab 键循环 按钮区→Tab区→左栏→右栏（列表管理 Tab 时为 按钮区→Tab区→列表栏）；
  ←→ 在按钮区/Tab 区内移动、在左/右栏间互切；↑↓ 栏内移动；Enter 激活焦点元素；Esc 关闭；切 Tab 后焦点落到内容栏
- **操作菜单**（Actions 页）：召唤 / 固定到装备栏（从左栏进入）或 取消固定（从右栏进入，只移出不删车）/
  重命名 / 删除 / 返回
- 鼠标：见 §8.1（M5 起命中元素扩展到按钮/Tab/双栏/列表栏，滚轮滚动"光标所在栏"）
- 命名：`DISPLAY_ONSCREEN_KEYBOARD(0,"FMMC_KEY_TIP8","",默认名,...,32)`；`UPDATE_ONSCREEN_KEYBOARD` 0=进行中 1=完成 2/3=取消；结果按 UTF-8 处理
- toast：`BEGIN_TEXT_COMMAND_THEFEED_POST("STRING") + ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME + END_TEXT_COMMAND_THEFEED_POST_TICKER`
- 小地图上方载具名：`BEGIN_TEXT_COMMAND_DISPLAY_TEXT` 在 (0.035, 0.715)、font 7、scale 0.34，每帧绘制
- 按键经 KeyRing 投递；键盘模态期间忽略菜单键；召唤（s_busy）期间暂停菜单绘制防重入
- 布局函数（`computeMainLayout`/`computeActionsLayout`）每帧先算一次供鼠标命中，鼠标可能改滚动/选中后再算一次供绘制
- **输入屏蔽**（SHV keyboardHandler 只通知、拦不住按键，须游戏侧每帧屏蔽）：菜单打开期间每帧
  `DISABLE_CONTROL_ACTION(0/2, 27)`（INPUT_PHONE，↑ 方向键/滚轮按下 → 手机）+ control 37（INPUT_SELECT_WEAPON，
  **Tab → 武器轮**，M5 起 Tab 被菜单用作焦点键）+ `DISABLE_FRONTEND_THIS_FRAME`
  （防 Esc 弹暂停菜单）；均只维持一帧，菜单关闭自动恢复。hash 均经 SDK natives.h 验证
  （0xFE99B66D079CF6BC / 0x6D3465A73092F0E6），2026-12-10 实测通过

### 8.1 鼠标支持（M4，2026-12-10 实现并实测通过）

设计原则：不碰渲染管线、不加 Win32 hook——光标位置/点击/滚轮全部经控制组 natives 读取，仍在脚本线程。

| 数据 | Native（legacy 哈希，SHV 运行时翻译） | 说明 |
|---|---|---|
| 光标位置 | `GET_CONTROL_NORMAL(0, 239/240)` | 0..1 归一化，(0,0)=左上角，与绘制坐标系一致（无需翻转）。与 LemonUI/SHVDN 菜单库同方案 |
| 光标显示 | `SET_MOUSE_CURSOR_THIS_FRAME()`（0xAAE7CE1D63167423，HUD 组） | 每帧调用本帧显示原生前端光标（绘制在 HUD 菜单之上）；不在 SDK natives.h 中，已加 requireNative 兜底 |
| 左键 | `IS_DISABLED_CONTROL_JUST_PRESSED(0, 237)`（INPUT_CURSOR_ACCEPT） | 用 DISABLED 变体：控件被禁用时也能读到（严格优于普通变体，两种状态均有效） |
| 右键 | `IS_DISABLED_CONTROL_JUST_PRESSED(0, 238)`（INPUT_CURSOR_CANCEL） | = Esc（返回/关闭） |
| 滚轮 | `IS_DISABLED_CONTROL_JUST_PRESSED(0, 241/242)` | 241=上 242=下；移动可视窗口，并把选中行钳到可视区内 |

- **命中测试与绘制共用同一布局函数**（`computeMainLayout`/`computeActionsLayout`）：面板几何常量 + 行区矩形一致，
  杜绝绘制/命中错位；悬停即置焦点+高亮（与键盘导航共用同一套选中状态）；点击 = 与 Enter 等效激活焦点元素，点面板外忽略
- **配套输入屏蔽**（在 M2.7 基础上扩展，均只维持一帧）：鼠标左/右键在菜单外是开枪/瞄准（24 INPUT_ATTACK /
  25 INPUT_AIM）、移动是视角（1/2 INPUT_LOOK_LR/UD）、近战左键（142）、车载滚轮切枪（99/100）、
  飞机/乘员右键（331/91）——屏蔽不影响我们读取（DISABLED 变体绕过禁用状态）
- 滚轮滚动与 ↑↓ 键共用选中/可视窗口钳位逻辑（`clampCol`/`wheelCol` 统一处理）
- 屏幕键盘模态、召唤 busy 期间跳过鼠标处理
- **实测（Enhanced，2026-12-10）**：原生光标正常显示（0xAAE7CE1D63167423 无缺失告警）、悬停/左键/滚轮/右键均正常、
  菜单外点击不再误触射击/瞄准/视角，vsave.log 全程零异常
- 回退方案（未启用，留存）：若将来某版本原生光标不显示，可在 (239/240) 坐标 DRAW_RECT 自绘 8×14px
  白色小方块+黑边，位置数据来源不变，仅替换显示层

## 9. 日志

`vsave.log`：追加模式，每条带毫秒时间戳并 flush。覆盖：dll attach/detach、SHV 导出探测、脚本启动、存储加载摘要、按键、每条命令、保存 capture 7 组、召唤 8 步（verbose）、findOld、toast、native 缺失告警。
`vlog::setVerbose` 在保存/召唤流程临时打开，避免 1Hz 同步刷屏。

## 10. F8 单机加钱热键（2026-12-20）

- 功能：任意时刻按 F8 给当前角色加 $50,000（菜单开/关均生效；线上模式主循环停摆不会触发）
- 原理：单机没有"加钱" native，玩家现金是 stat（`SP0/SP1/SP2_TOTAL_CASH` = Michael/Franklin/Trevor）。
  `hotkeyAddMoney()`（native_menu.cpp，与 F7 同一按键消费点）按玩家 ped 模型哈希选 stat
  （0x0D7114C9 / 0x9B22DBAF / 0x9B810FA2，ScriptHookV.NET PedHash 校验；未知模型兜底 SP0 并记日志）
  → `GET_HASH_KEY` 算 stat 哈希 → `STAT_GET_INT` 读余额 → `STAT_SET_INT(余额+50000, save=TRUE)` 写回，立即随存档持久
- natives.h 新增：`GET_HASH_KEY`(0xD24D37CC275948CC) / `STAT_GET_INT`(0x767FBC2AC802EF3D) /
  `STAT_SET_INT`(0xB3271D7AB655B441)；STAT_* 带 `requireNative()` 兜底（缺失 → toast "加钱失败" + 日志，不崩）
- 反馈：成功 toast "已加 $50,000（余额 $X）"，成功/失败均记 vsave.log
- 实测：Enhanced，2026-12-20 验证通过（toast 显示新余额，现金随存档持久）
- 稳定性说明：`STAT_SET_INT` 无纯增量接口，必须先读后写；stat 名硬编码字符串、stat 哈希运行时计算，
  主角模型哈希是游戏内容固定 joaat 值（与版本/机器无关）；native 哈希的跨版本/跨机可用性由 SHV 运行时翻译保障（同全 mod 现有 natives）

## 11. 实测踩坑记录（重要，防止回归）

1. `DELETE_VEHICLE/DELETE_ENTITY/DELETE_PED` 必须**传指针**（in/out，句柄被清零）——按值传参 = native 解引用垃圾地址 = 崩溃（曾因此旧车删不掉）
2. `GET_VEHICLE_EXTRA_COLOUR_5/_6` 是 `(veh, int* color)` 输出参数——曾按返回值误用导致游戏崩溃
3. UTF-8 直传 + font 7 是中文正确显示的唯一实测组合；UTF-8→GBK 转换会产生"整齐方框"
4. SHV Enhanced 崩溃弹窗的 "Last called native 0x0" 不指向具体 native——必须靠自建日志定位
5. SEH（`__try/__except`，无 C++ 对象的独立函数）可兜住 native handler 内的 AV，把"游戏崩溃"降级为"功能跳过+日志"
6. nlohmann json 的 `std::map<int,T>` 序列化有坑（int 键），手动转字符串键
7. 写入端嵌套 `snapshot` 字段、读取端必须取 `e["snapshot"]`（曾因读写不对称导致 modelHash=0 → "载具模型加载失败"）
8. **写盘失败必须可见且可重试**（2026-12-09 定位的同步丢失根因）：`MoveFileExW(REPLACE_EXISTING)` 对被其他程序占用的目标文件返回 err=5（ACCESS_DENIED），而 tmp 创建/写入、目录内新建文件、日志追加全都正常——极具迷惑性。曾因 flush 返回值被丢弃 + toast 照发"已同步"，整晚的改车数据只在内存里，关游戏即丢。任何持久化写入都要检查返回值、失败记错误码、置脏标记重试
9. **apply→capture 不保证幂等**：LSC 会临时挂 mod kit（GET 返回 104），新车 SET 后 GET 回 0；召唤后必须归一化回读并采纳，否则上车即弹伪"已同步"且假差异反复写盘
10. 1Hz "最后采集者赢"的同步会冻结瞬态状态（LSC 出场时状态每秒跳变）——变化须稳定数秒才提交，且玩家下车后车辆仍可能被游戏脚本改写（补采兜底）
11. **布局函数必须幂等**（M5 实测踩坑）：`computeMainLayout`/`computeActionsLayout` 同帧会被调用两次（鼠标命中→绘制前重算），函数内 append 前必须先 `clear()`——否则列表条目翻倍，且 Actions 的固定 `rows[5]` 数组会越界
12. **font 7 文本度量标定**（M5）：字形高 ≈ 0.067×scale（由标题栏 0.038/scale0.36/偏移-0.012 恰好居中反推）；CJK 字宽 ≈ 0.05×scale、ASCII ≈ 0.024×scale（标题"车辆保存器"5 字 @scale0.36 实测 0.09 屏宽）。所有格内文字用 `drawTextIn` 垂直居中，手写偏移必偏

## 12. 已知问题与后续方向（对齐 mvp.md）

**M3 已决定放弃（2026-12-10）**，三项不再实施：
1. 自定义 RGB 车漆——故事模式改车王无 RGB 自选盘，该状态不可自然产生；natives 调研留存（`GET_IS_VEHICLE_*_COLOUR_CUSTOM` + `GET/SET/CLEAR_VEHICLE_CUSTOM_*_COLOUR`），将来若需要可按此实现
2. LSC 预览门控（位置启发式：门店坐标表 + 店内暂停提交）——**与实时保存语义冲突**：玩家完全可能开出改车王后立即关游戏，门控的延迟提交会丢数据；2.5s 去抖已缓解快速浏览场景，保留现状
3. enveff 量化——游戏内部已按 1/255 精度存储（实测 SET→GET 回读一致），diff 噪音可忽略

4. util.cpp 中 `utf8ToGame/gameToUtf8` 已弃用未删除；`fetch_deps.cmd` 仍克隆已不再使用的 imgui（可精简）；
   vsave.log 在游戏重启后追加的段落开头带 UTF-8 BOM（纯外观，不影响解析，待顺手修）

**低优先（已降级，2026-12-10）**：自动恢复/上车收养（车型+车牌）——仅在使用"收藏真实世界车辆"场景有价值；当前召唤流不依赖跨会话识别（召唤车为任务实体，重启即消失，实测召唤→还原链路正确），暂缓。若将来开始收藏真实世界车辆再加回。
