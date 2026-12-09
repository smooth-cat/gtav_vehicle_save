# 技术方案 — GTA5 载具持久化保存 mod（当前实现）

> 本文档描述**当前仓库的实际实现**（HEAD 9bd1de6），与代码逐文件核对过。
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
├─ lists/<id>.json   // 每列表：{ version, next_id, vehicles:[{ id, name, snapshot:{...}, last_pos:[x,y,z] }] }
└─ vsave.log
```

快照 JSON（`snapshot` 字段，写入端嵌套、读取端兼容扁平旧格式）：

```jsonc
{
  "model": "<显示名>", "model_hash": 486987393, "plate": "67OGO843", "category": 2,
  "colors": { "primary": 3, "secondary": 3, "pearl": 23, "wheel_color": 156,
              "interior": 0, "dashboard": 0, "enveff": 0.376 },
  "mods":   { "kit": 0, "custom_tires": false,
              "items": { "<modType>": <idx> },        // 全量 map（int 键手动转字符串，nlohmann 不支持 int 键）
              "variations": { "23": 1 }, "extras": { "12": true } },
  "wheels": { "type": 3, "bulletproof": false,
              "smoke_color": [255,255,255], "smoke_enabled": false },
  "toggles": { "neon": [f,f,f,f], "neon_color": [255,0,255], "xenon": false,
               "turbo": false, "window_tint": -1, "livery": -1, "livery2": -1 }
}
```

写盘：`writeFileAtomic` = 写 `<file>.tmp` → `MoveFileExW(REPLACE_EXISTING)`。所有变更（保存/改名/删除/切列表/同步）**同步执行写盘**，满足"立即持久化"。

`last_pos`：条目级"最后已知位置"。保存时写入；驾驶已识别车时 1Hz 内存更新；**下车瞬间 flush 落盘**；召唤失败删除旧车前作为搜索锚点。

## 4. 快照：采集（capture）与应用（apply）

### 4.1 capture（`vehicle_service.cpp`，7 组打点，verbose 日志）

| 数据 | Native | 备注 |
|---|---|---|
| 车型/类别/车牌 | `GET_ENTITY_MODEL` / `GET_VEHICLE_CLASS` / `GET_VEHICLE_NUMBER_PLATE_TEXT` | plate 为 char* 返回 |
| 主/副色 | `GET_VEHICLE_COLOURS(veh, int*, int*)` | 输出指针 |
| 珍珠/轮毂色 | `GET_VEHICLE_EXTRA_COLOURS(veh, int*, int*)` | 输出指针 |
| 内饰/仪表台色 | `GET_VEHICLE_EXTRA_COLOUR_5/6(veh, int*)` | **输出指针**（曾因传值崩溃） |
| enveff | `GET_VEHICLE_ENVEFF_SCALE(veh)` → float | 未量化（已知噪音源） |
| mod kit | `GET_VEHICLE_MOD_KIT(veh)` | **65535(0xFFFF) 钳位为 0** |
| 改装件 | `GET_NUM_VEHICLE_MODS(veh,t)` × t=0..49 → `GET_VEHICLE_MOD` → `GET_VEHICLE_MOD_VARIATION`(仅 t=23/24) | idx<0 跳过 |
| extras | `DOES_EXTRA_EXIST` + `IS_VEHICLE_EXTRA_TURNED_ON` × i=0..15 | |
| 轮子 | `GET_VEHICLE_WHEEL_TYPE`、`GET_VEHICLE_TYRES_CAN_BURST`（取反=防爆胎）、`GET_VEHICLE_TYRE_SMOKE_COLOR(veh,int*,int*,int*)` | |
| 开关 | `IS_TOGGLE_MOD_ON`（18 涡轮/20 烟雾/22 氙气） | |
| 霓虹 | `GET_VEHICLE_NEON_ENABLED(veh,i)` ×4 + `GET_VEHICLE_NEON_COLOUR(veh,int*,int*,int*)` | |
| 贴膜/涂装 | `GET_VEHICLE_WINDOW_TINT` / `GET_VEHICLE_LIVERY` / `GET_VEHICLE_LIVERY2` | -1 = 跳过 |

**不采集**：损伤、血量、变形、着火、油量、位置（位置单独存 last_pos）、乘客。
**未采集**（已知缺口）：自定义 RGB 车漆（`GET_IS_VEHICLE_*_COLOUR_CUSTOM` / `GET_VEHICLE_CUSTOM_*_COLOUR` 一族）、customTires 标志。

所有 capture/apply 的封装带 `requireNative()` 存在性检查（Enhanced 上退化为直通）。

### 4.2 apply（顺序敏感）

```
SET_VEHICLE_MOD_KIT（65535/负值钳 0）
→ SET_VEHICLE_NUMBER_PLATE_TEXT
→ SET_VEHICLE_WHEEL_TYPE（先轮型再改装件，防覆盖）
→ SET_VEHICLE_TYRES_CAN_BURST(=!防爆胎)
→ 逐个 SET_VEHICLE_MOD(t, idx, customTires)
→ TOGGLE_VEHICLE_MOD 18/22/20 + SET_VEHICLE_TYRE_SMOKE_COLOR
→ SET_VEHICLE_NEON_ENABLED ×4 + SET_VEHICLE_NEON_COLOUR
→ SET_VEHICLE_COLOURS + SET_VEHICLE_EXTRA_COLOURS + SET_VEHICLE_EXTRA_COLOUR_5/6
→ SET_VEHICLE_WINDOW_TINT（≥0）+ SET_VEHICLE_LIVERY/2（≥0）
→ SET_VEHICLE_EXTRA × extras
→ SET_VEHICLE_ENVEFF_SCALE（≥0）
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
[5/8] 落点：半径 = spawnRadiusForClass(类别, 车模尺寸) 起，+2/+5/+9 逐级退让；
      船→GET_WATER_HEIGHT，其他→GET_GROUND_Z_FOR_3D_COORD + GET_INTERIOR_AT_COORDS==0（拒室内）
      全失败 → 提示（船=无水面 / 其他=无合适空地）
[6/8] CREATE_VEHICLE(model,x,y,z,heading,F,F,F) → SET_ENTITY_AS_MISSION_ENTITY(T,T)
      → 非船 SET_VEHICLE_ON_GROUND_PROPERLY
      heading = spawnHeadingForClass(cls, atan2f(dx,dy)·57.296)：
        摩托/自行车/飞机 = a+180（车头朝玩家）；其余 = a-90（左侧驾驶位朝玩家）
[7/8] apply(snapshot)（verbose）
[8/8] SET_VEHICLE_ENGINE_ON(false) + SET_VEHICLE_DOORS_LOCKED(1=解锁) + bind(新句柄)
```

### findAndRemoveOld（跨会话旧车定向查找）

锚点 = `last_pos`（有效时）+ 玩家位置；半径 80/300/1000 逐级扩大；
`GET_CLOSEST_VEHICLE(x,y,z,半径, modelHash, flags=127)`（flags 127 未充分验证，偶发漏检时先查这里）；
候选车必须 **Decor 匹配或车牌精确匹配** 才删（防误删同款路车，实测有效）；玩家驾驶的候选跳过；SEH 删除。

## 7. 改车同步（1Hz 轮询）

- 驾驶已识别载具时每秒 `syncIfChanged`：更新内存 lastPos → capture → 与条目快照比对 → 有差异则写盘
- **静默**：同步只记 vsave.log（`diff:` 明细当前版本无——上轮的 logDiff 被撤销，重新排期）
- 已知问题：改车王"预览"（挑色未买）会被当作真实修改捕获（暂缓修复，方向=改车王位置启发式门控）
- 离开载具瞬间：`updateLastSeen(flush=true)` 落盘最后位置

## 8. UI（原生绘制菜单，`native_menu.cpp`）

- 绘制：`DRAW_RECT` 面板/标题栏/高亮行 + 文本 natives；**font 7 + UTF-8 直传**（实测中文正常；勿用其他字体/编码）
- 页面：Main（保存/条目列表/列表管理/小地图显示开关）→ EntryActions（召唤/重命名/删除/返回）→ Lists（Enter=设为当前，R=重命名，D×2=删除）
- 命名：`DISPLAY_ONSCREEN_KEYBOARD(0,"FMMC_KEY_TIP8","",默认名,...,32)`；`UPDATE_ONSCREEN_KEYBOARD` 0=进行中 1=完成 2/3=取消；结果按 UTF-8 处理
- toast：`BEGIN_TEXT_COMMAND_THEFEED_POST("STRING") + ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME + END_TEXT_COMMAND_THEFEED_POST_TICKER`
- 小地图上方载具名：`BEGIN_TEXT_COMMAND_DISPLAY_TEXT` 在 (0.035, 0.715)、font 7、scale 0.34，每帧绘制
- 按键经 KeyRing 投递；键盘模态期间忽略菜单键；召唤（s_busy）期间暂停菜单绘制防重入

## 9. 日志

`vsave.log`：追加模式，每条带毫秒时间戳并 flush。覆盖：dll attach/detach、SHV 导出探测、脚本启动、存储加载摘要、按键、每条命令、保存 capture 7 组、召唤 8 步（verbose）、findOld、toast、native 缺失告警。
`vlog::setVerbose` 在保存/召唤流程临时打开，避免 1Hz 同步刷屏。

## 10. 实测踩坑记录（重要，防止回归）

1. `DELETE_VEHICLE/DELETE_ENTITY/DELETE_PED` 必须**传指针**（in/out，句柄被清零）——按值传参 = native 解引用垃圾地址 = 崩溃（曾因此旧车删不掉）
2. `GET_VEHICLE_EXTRA_COLOUR_5/_6` 是 `(veh, int* color)` 输出参数——曾按返回值误用导致游戏崩溃
3. UTF-8 直传 + font 7 是中文正确显示的唯一实测组合；UTF-8→GBK 转换会产生"整齐方框"
4. SHV Enhanced 崩溃弹窗的 "Last called native 0x0" 不指向具体 native——必须靠自建日志定位
5. SEH（`__try/__except`，无 C++ 对象的独立函数）可兜住 native handler 内的 AV，把"游戏崩溃"降级为"功能跳过+日志"
6. nlohmann json 的 `std::map<int,T>` 序列化有坑（int 键），手动转字符串键
7. 写入端嵌套 `snapshot` 字段、读取端必须取 `e["snapshot"]`（曾因读写不对称导致 modelHash=0 → "载具模型加载失败"）

## 11. 已知问题与后续方向（对齐 mvp.md）

1. 自定义 RGB 车漆（natives 已调研：`GET_IS_VEHICLE_*_COLOUR_CUSTOM` + `GET/SET/CLEAR_VEHICLE_CUSTOM_*_COLOUR`）
2. LSC 预览门控（改车王位置启发式：5 家 LSC + Benny's 坐标表，≤50m 视为在店；店内只更新内存，出店/下车 flush）
3. enveff 量化（round(x*255)/255）
4. 自动恢复/上车收养（车型+车牌）：曾被实施后随 commit 一起被撤销，方向已确认，待重做
5. 跨会话识别（Decor 不持久 → 依赖 4 的收养）
6. util.cpp 中 `utf8ToGame/gameToUtf8` 已弃用未删除；`fetch_deps.cmd` 仍克隆已不再使用的 imgui（可精简）
