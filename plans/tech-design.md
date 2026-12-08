# 技术方案 — GTA5 载具持久化保存 mod

对应需求：`plans/mvp.md`

## 1. 总体架构

```
┌──────────────────────────────────────────────────────┐
│  VehicleSave.asi (DLL, 注入到 GTA5.exe)               │
│                                                      │
│  ┌────────────┐  ┌────────────┐  ┌────────────────┐  │
│  │ ScriptMain │  │  Renderer  │  │  VehicleStore  │  │
│  │ (主循环tick)│  │ (ImGui UI) │  │ (json 读写)     │  │
│  └─────┬──────┘  └─────┬──────┘  └───────┬────────┘  │
│        │               │                 │           │
│  ┌─────▼───────────────▼─────────────────▼────────┐  │
│  │                VehicleService                  │  │
│  │  capture / apply / spawn / identify / sync     │  │
│  └────────────────────┬───────────────────────────┘  │
└───────────────────────┼──────────────────────────────┘
                        │ natives
              ┌─────────▼─────────┐
              │ ScriptHookV (getNativeHandler) │
              └───────────────────┘
```

模块职责：

| 模块 | 职责 |
|---|---|
| `dllmain` | DllMain、安装 DX11 Present hook、启动脚本线程 |
| `ScriptMain` | ScriptHookV 注册的脚本主循环，每 tick 分发：输入 → 逻辑状态机 → 绘制 |
| `VehicleService` | 核心业务：采集快照、应用快照、召唤、识别、改车同步 |
| `VehicleStore` | 保存列表的内存模型 + json 原子读写 |
| `Ui` | ImGui 界面（保存对话框 / 召唤菜单 / 提示 toast） |
| `Notifier` | 小地图上方载具名绘制 + 屏幕提示 |
| `VehicleTypes` | 载具类别判定（汽车/摩托/船/飞机/直升机…）与每类的驾驶座位标/召唤规则 |

## 2. 与 ScriptHookV 的集成

- 依赖：`ScriptHookV.dll`（调用 `getNativeHandler`）、`scriptHookV.lib` 导入库。**不重分发** SHV，用户自行安装（README 说明）。
- 注册脚本：`scriptRegister(hModule, ScriptMain)`；键盘通过 SHV 的 `presentCallback` 之外的 **WndProc**：SHV 提供键盘 hook（`GetKeyboardData` / 注册键盘处理），ImGui 的输入由我们自己从 WndProc 转 ImGuiIO。
  - 做法：SHV 提供 `scriptRegisterAdditionalThread`（后台线程）与 WndProc 键盘消息转发。我们把 SHV 转发的键盘消息喂给 `ImGui_ImplWin32` 的处理函数，鼠标数据来自 ImGui Win32 后端（游戏窗口 frontmost 时接收）。
- 渲染：SHV **不提供** Present hook，需自行 hook：
  - 游戏使用 DX11。在 DllMain 里枚举 `IDXGIFactory` → `CreateSwapChain` hook（对新建的 swap chain 挂 vtable hook，取 vtable 索引 8 = Present），或对游戏已有 swap chain 直接 vtable hook。
  - Present 回调中初始化 `ImGui_ImplDX11_Init`，之后每帧 `NewFrame` → 绘制 → `Render` → Present 原函数。
  - 卸载时安全还原（SHV 卸载少见，做尽力而为 + 防呆）。
- Native 调用：统一封装 `Invoke<native>(args...)`，走 `getNativeHandler`；常用类型包装（`Hash`、`Vehicle`、`Ped`、`Vector3`）。

## 3. 数据模型（json schema）

文件布局（**多列表**）：

```
VehicleSave/
├─ lists.json        // 列表索引：id / 名称 / 创建时间
├─ config.json       // 设置：当前激活列表、热键、显示开关等
└─ lists/
   ├─ 1.json         // 每个列表一份载具记录
   └─ ...
```

`lists/<id>.json`（单个列表的数据）：

```json
{
  "version": 1,
  "next_id": 7,
  "vehicles": [
    {
      "id": 3,                          // 自增唯一 ID，跨会话稳定
      "name": "Bati 801",
      "model": "bati",                  // model hash 名（用于重建）
      "plate": "48BXT942",              // 8 字符车牌
      "category": "bike",               // car|bike|boat|helicopter|plane|quadcycle|cycle|trailer|train|blimp|submarine
      "colors": {
        "primary": 112, "secondary": 0, "pearl": 0, "wheel_color": 156,
        "interior": 0, "dashboard": 0,
        "paint_fade": { "enabled": false, "enveff": 0 }
      },
      "mods": {
        "kit": 0,                       // mod kit type (GET_VEHICLE_MOD_KIT)
        "items": { "0": 2, "1": 0, "11": 3 },  // modType -> modIndex；含引擎/刹车等 Stat 级改装
        "vary_ground_clearance": true,
        "has_unkown_mods": false
      },
      "extras": { "1": true, "2": false },
      "wheels": {
        "type": 4,                      // wheel type（越野/肌肉/运动…）
        "custom": true,                 // 自定义轮胎
        "variation": 3,                 // 轮毂型号（modType 23/24）
        "bulletproof": false,
        "smoke_color": [255, 0, 255],
        "smoke_enabled": true
      },
      "toggles": {
        "neon_left": true, "neon_right": true, "neon_front": false, "neon_back": false,
        "neon_color": [222, 0, 255],
        "xenon": true,
        "turbo": true,
        "tire_locked": false,
        "window_tint": 3,
        "livery": 2,
        "livery2": -1,
        "roof_livery": -1,
        "emp": false, "contamination": false, "hop_mode": -1,
        "emergency_lights": false
      },
      "special": {                      // 特殊类别才用
        "heli_tailBoom": -1, "heli_stabiliser": -1, "plane_wingTips": -1
      }
    }
  ]
}
```

要点：
- `id` 自增（`next_id`），**是唯一性的锚点**，永不依赖 plate/model 判重。
- 数值型字段全部以"采集到的原生值"直接落盘，应用时原样写回，避免二次换算。
- 未知 modType（未来 DLC 车）也不丢：`items` 用 map 存，遍历 `GET_NUM_VEHICLE_MODS` 全量采集。

`lists.json`（列表索引）+ `config.json`（设置）：

```json
// lists.json
{
  "version": 1,
  "next_list": 3,
  "lists": [
    { "id": 1, "name": "默认列表", "created": "2026-12-09T20:00:00" },
    { "id": 2, "name": "摩托车收藏", "created": "2026-12-10T10:00:00" }
  ]
}

// config.json
{
  "version": 1,
  "active_list": 1,
  "menu_key": "F6",
  "show_vehicle_name": true
}
```

## 3.1 多列表管理

- **不做存档跟随**（已确认）：不检测当前游戏存档，数据与存档进度无关；三个角色共享当前激活列表。
- 模型：`VehicleStore` 维护"激活列表"上下文（`active_list`），所有读写 API（upsert / capture / spawn / sync / identify 判定）均作用于激活列表。
- UI：主菜单顶部显示当前列表名（下拉切换）；"设置"页提供列表管理：新建（默认名 `列表 N`，可重命名）/ 重命名 / 删除（二次确认，删除其中全部载具记录）/ 切换。
- 切换语义（`SwitchList(id)`）：
  1. `flush()` 当前列表（如有未落盘修改）
  2. 原子替换内存列表为新列表内容
  3. 清空 Decorator/entityMap 并重新识别（`identify` 的锚点是"记录 id"，切换后同一实体可能命中新列表的记录，属正常语义；切换即刻生效）
  4. 更新 `config.json` 的 `active_list`
- 保存/召唤入口始终使用激活列表；列表切换在非"待确认"弹窗状态下即时生效。
- 新启动：读 `config.json` 恢复上次的激活列表；该列表文件缺失则回退到第一个存在的列表，全缺则新建"默认列表"。

## 4. 载具快照：采集与应用（VehicleService）

### 4.1 采集（capture）

在保存/同步时执行一次，全部走 natives：

| 数据 | Native |
|---|---|
| 车型 | `GET_VEHICLE_MODEL`（entity model hash） |
| 车牌 | `GET_VEHICLE_NUMBER_PLATE_TEXT` |
| 主/副/珍珠/轮毂/内饰/仪表颜色 | `GET_VEHICLE_COLOURS` / `GET_VEHICLE_EXTRA_COLOURS` |
| mod kit | `GET_VEHICLE_MOD_KIT` |
| 改装全量 | `GET_NUM_VEHICLE_MODS(vehicle, modType)` → 循环 `GET_VEHICLE_MOD(vehicle, modType)`；`GET_VEHICLE_MOD_VARIATION` |
| Stat 级改装（引擎/刹车/变速箱/悬挂/装甲） | 同上（modType 11/12/13/15/16…），值即等级 |
| 涂装 livery | `GET_VEHICLE_LIVERY` / `GET_VEHICLE_LIVERY2` |
| 车窗贴膜 | `GET_VEHICLE_WINDOW_TINT` |
| 霓虹 | `IS_VEHICLE_NEON_LIGHT_ENABLED` × 4 + `GET_VEHICLE_NEON_LIGHT_COLOUR` |
| 轮胎烟雾 | `GET_VEHICLE_TYRE_SMOKE_COLOR` + `IS_TOGGLE_MOD_ON(vehicle, 20)` |
| 防爆胎 | `GET_VEHICLE_TYRES_CAN_BURST` |
| 氙气灯 | `IS_TOGGLE_MOD_ON(vehicle, 22)` |
| 涡轮 | `IS_TOGGLE_MOD_ON(vehicle, 18)` |
| extras | `IS_VEHICLE_EXTRA_TURNED_ON` × `GET_NUM_EXTRA...`（0..n） |
| 涂装褪色/ENVEFF | `GET_VEHICLE_ENVEFF_SCALE` 等 |

不采集：血量、变形、着火、轮胎爆、油量、位置、朝向、乘客。

### 4.2 应用（apply）

对一辆**新生成**的载具按快照逐项写回：`SET_VEHICLE_*` 系列镜像上面的采集清单。顺序注意：

1. 先 `SET_VEHICLE_MOD_KIT`
2. 再设置轮子类型（`SET_VEHICLE_WHEEL_TYPE`）→ 否则轮毂型号会被覆盖
3. 再逐个 `SET_VEHICLE_MOD`
4. 颜色/霓虹/贴膜/livery 最后
5. extras 开关
6. 收尾：`SET_VEHICLE_DIRT_LEVEL(0)`、`SET_VEHICLE_ENGINE_ON(false)`、`SET_VEHICLE_UNDESTRUCTIBLE(false)`、`SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER(true)`（避免立即被 NPC 侵占/洗掉）
- 逐项应用失败（某 mod 不存在）静默跳过并记录日志，不阻塞整体。

## 5. 唯一性识别（会话内）

锚点 = 保存记录的 `id`（int64）。会话内识别链：

1. **召唤时绑定**：召唤成功后写入 `entityMap[vehicleHandle] = id`，同时给实体打 Decorator：`DECOR_REGISTER("vsave_id", 2)`（int）+ `DECOR_SET_INT(vehicle, "vsave_id", id)`。
   - Decorator 注册必须在脚本初始化时执行一次；DECOR 存在实体的扩展元数据里，**会话内**可靠（车被移走、易手都还在），跨会话不保证。
2. **识别函数** `identify(vehicle) -> id?`：
   - 先查 `entityMap`（快）；
   - miss 时读 Decorator（覆盖"玩家用别的 mod 重新生成实体"或 handle 重生场景）；
   - 都 miss → 未保存。
3. **entityMap 清理**：每 tick（或每秒）遍历 map，`DOES_ENTITY_EXIST` 为假则移除，防泄漏。
4. **边界**（按已确认决议）：游戏重启后世界里遗留的车 Decorator 可能仍在（DECOR 部分情况会持久），此时仍识别成功反而更符合直觉——"会话内可靠识别"按"重启后不承诺"处理：识别成功就正常提示已保存，识别失败允许另存，**不额外维护持久化映射**。

## 6. 保存流程（状态机）

```
[驾驶中按 F6] → 打开主菜单
     ├─ [保存当前载具]
     │     → identify(当前载具)
     │        ├─ 已保存 → toast "该载具已保存：<name>"（菜单内直接高亮对应条目）
     │        └─ 未保存 → 打开保存对话框（列表 + 输入框 + 保存/取消）
     │              → 名称默认 = 载具显示名（GET_DISPLAY_NAME_FROM_VEHICLE_MODEL，
     │                  再查本地 manufacturer 修饰；同名自动加序号）
     │              → [保存] → capture() → store.upsert() → 原子写盘 → toast 已保存
     │              → Decorator/绑定立即建立
     ├─ [召唤…]（见 §8）
     ├─ [重命名] / [删除]
     └─ [设置]（热键、显示开关）
```

- 名称输入：ImGui `InputText`，直接吃键盘；输入框聚焦时**拦截按键**（设置 `ImGui::GetIO().WantTextInput` 期间不把按键透传给游戏——通过 `DISABLE_FRONTEND_THIS_FRAME` 不行，对世界按键用 `SetControlNormal` 屏蔽 或直接在 WndProc 层 return 1）。
- 原子写：写 `<file>.tmp` → `MoveFileEx(REPLACE_EXISTING)`。保存点击后同步执行（文件小，<1ms 量级），满足"立即持久化"。
- 保存默认名：`GET_VEHICLE_MODEL_LABEL` / `GET_DISPLAY_NAME_FROM_VEHICLE_MODEL`，做 GXT label 解析失败时退化为 model 名。

## 7. 改车王同步（轮询差异）

- 判定"在改车王"：`IS_VEHICLE_IN_MOD_SHOP(vehicle)` 或检测载具坐标落入改车王触发区；更稳的是跟踪 `GET_VEHICLE_MOD` 序列变化，无需精确判定位置。
- 策略（已确认）：
  1. 当玩家**在驾驶一辆已识别（identify 命中）的载具**时，开启 1Hz 轮询：重新 `capture()`，与 store 中该 id 的快照比对（结构体逐字段 diff）。
  2. 有差异 → 更新 store + 原子写盘（一改立即持久化）。
  3. 玩家**离开驾驶位/载具停止存在**时做一次兜底 capture + flush。
- 未识别的载具：不轮询、不提示（已确认"不做任何处理"）。
- diff 成本：约 100 个字段的整数比对，可忽略；1Hz 意味着改车过程中改动最迟 1 秒后落盘，"一改立即"在体感上成立。

## 8. 召唤（spawn）

```
请求召唤(entry)
 1. 若 identify(玩家当前载具) == entry.id → 禁止 + toast（已确认）
 2. 找到世界里已存在的该 id 实体（entityMap/Decor）：
       若玩家正驾驶它 → 禁止（同上）
       否则 DELETE_VEHICLE（或任务实体则先 SET_ENTITY_AS_MISSION_ENTITY 再删）
 3. 定位落点：
       pos = 玩家坐标 + 玩家朝向 * 6.0m
       逐级尝试：直接放 / 地面高度吸附 GET_GROUND_Z / 后退重试(6→8→10→13m)
       检测碰撞：GET_INTERIOR_AT_COORDS(室内拒绝) / 体积探测
       全失败 → toast 召唤失败
 4. 生成：
       REQUEST_MODEL → 等加载 → CREATE_VEHICLE(pos, heading)
       SET_ENTITY_AS_MISSION_ENTITY（防 NPC/警察抢）
 5. apply(snapshot)（§4.2）
 6. 朝向：计算该类别"驾驶座门"的世界坐标向量，
       旋转 heading 使驾驶座一侧朝向玩家（每类别的 driverSeatIndex 不同，见 VehicleTypes）
 7. entityMap[id] = 新 handle；DECOR_SET_INT(id)
 8. SET_VEHICLE_ENGINE_ON(false)，解锁
```

### VehicleTypes（按类别差异化）

| 类别 | 判定（`GET_VEHICLE_CLASS` / model flags） | 驾驶座偏移 | 特殊处理 |
|---|---|---|---|
| 汽车/摩托 | 0/1/2/3/4 等 | 标准门位 | 摩托无需门，直接按车头朝向 |
| 直升机 | 15 | 机身左侧/驾驶舱 | 落点留更大半径（主旋翼半径）；朝向=机头对玩家偏左 |
| 飞机 | 16 | 机头驾驶舱 | 落点需跑道级空间，半径按翼展放大 |
| 船 | 12 | 驾驶座在舱内 | 必须落水：找最近水面 `GET_WATER_HEIGHT`，找不到提示失败 |
| 自行车 | 8? | 无动力 | 不存改装/颜色多数无效，仍允许保存与召唤 |
| 列车/拖车/blimp | 特殊 | — | MVP 允许保存，召唤按各自规则；失败场景提示 |

- 驾驶座数据来源：`GET_VEHICLE_MODEL_MAX_PASSENGERS` + `GET_IN_VEHICLE_COORDS` 或每类别查一次标定偏移（可离线预生成一张表放进代码，避免运行时反复查询）。

## 9. UI（ImGui）

三块界面，ImGui 每帧按状态机渲染其一：

1. **主菜单**（F6 切换）：顶部当前列表名（下拉切换），左侧已保存列表（名字 + 类别图标 + 车牌），右侧操作按钮：召唤 / 重命名 / 删除 / 保存当前载具 / 设置。ImGui 支持鼠标与键盘导航。
2. **保存对话框**：上方"已保存列表"（只读，高亮同名冲突），下方名称输入框 + [保存] [取消]。
3. **Toast/通知**：右上角淡入淡出文本（已保存 / 已召唤 / 召唤失败 / 该载具已保存：<name> / 目标载具正在驾驶中）。

- 输入焦点期间屏蔽游戏按键（WndProc 层吃掉键盘消息 + `ImGui::GetIO().WantCaptureKeyboard`）。
- 载具名显示（小地图上方）：不走 ImGui（避免与游戏 UI 层级冲突），用 SHV 允许的 `BEGIN_TEXT_COMMAND_DISPLAY_TEXT` + `SET_TEXT_FONT/SCALE/COLOUR` + `END_TEXT_COMMAND_DISPLAY_TEXT(0.29, 0.955)`（小地图上方的常用屏幕坐标），每 tick 绘制；显示开关由菜单控制。

## 10. 主循环（ScriptMain tick）

```
while (true):
    wait(0)
    update entityMap 存活性（节流：每 500ms）
    if 玩家在驾驶已识别载具: 改车同步轮询（1Hz 节流）
    处理热键
    if 菜单开: 绘制 ImGui（由 Present hook 实际画）
    载具名显示绘制
```

- 所有实体操作遵守 SHV 线程模型：只在脚本主线程做 native 调用；Present hook 回调里**只做 ImGui 绘制**，不调用 natives。
- 游戏状态防御：过场/读条时（`GET_IS_LOADING_SCREEN_ACTIVE`）暂停逻辑。

## 11. 错误处理与日志

- 日志：`VehicleSave/vsave.log`，环形追加，含时间戳、动作、native 失败码；`ENABLE_LOG` 宏控制。
- 失败路径统一 toast + 日志，不崩溃不卡死：任何 native 句柄无效先 `DOES_ENTITY_EXIST` 校验。
- json 读取失败：备份损坏文件为 `.bak`，从空列表启动，避免永久坏档。

## 12. 项目结构

```
VehicleSave/
├─ CMakeLists.txt
├─ src/
│  ├─ dllmain.cpp            // DX hook + SHV 注册
│  ├─ script_main.cpp        // tick 状态机
│  ├─ vehicle_service.{h,cpp}// capture/apply/spawn/identify/sync
│  ├─ vehicle_store.{h,cpp}  // json 模型 + 原子读写 (nlohmann/json)
│  ├─ vehicle_types.{h,cpp}  // 类别判定 + 座位/半径表
│  ├─ ui.{h,cpp}             // ImGui 界面
│  ├─ notifier.{h,cpp}       // 文本叠加 + toast
│  ├─ natives.h              // native 封装
│  └─ log.h
├─ vendor/                   // imgui, nlohmann/json (git submodule 或 vendored)
└─ plans/
```

- 构建：CMake + MSVC，输出 `VehicleSave.asi`；依赖 SHV 的 `ScriptHookV.lib`（仅导入库）。
- 第三方：`imgui`（MIT）、`nlohmann/json`（MIT）。

## 13. 里程碑（对应 MVP 分批交付）

| 里程碑 | 内容 |
|---|---|
| M1 | 骨架：.asi 加载、DX11 hook + ImGui 出现、SHV native 封装、json 读写（lists.json/config.json/列表文件） |
| M2 | 汽车+摩托：保存（capture/apply/名称/持久化/已保存判定/Decorator 识别）、召唤（定位/朝向/唯一性）、主菜单 UI |
| M3 | 改车王轮询同步、toast、小地图载具名显示、删除/重命名、多列表管理（新建/切换/删除/重命名） |
| M4 | 直升机/飞机/船 的类别化召唤；特殊载具兜底 |
| M5 | 打磨：设置项、热键可配置、日志、README |

## 14. 主要风险

| 风险 | 缓解 |
|---|---|
| Present hook 与游戏版本不兼容（DX11/DX12 切换） | 游戏当前仍是 DX11；启动时探测 `IDXGIFactory` 创建的交换链接口版本，仅支持 DX11，其他打日志退出 |
| 改装项随 DLC 更新变化 | `items` 用 map + 全量遍历，未知 modType 不丢 |
| DECOR 需要先注册 | 脚本初始化时一次性 `DECOR_REGISTER`；失败打日志 |
| 召唤落点在室内/载具卡死 | 多级重试 + 碰撞检测 + 失败 toast |
| ImGui 输入和游戏按键冲突 | WndProc 层按 `WantCaptureKeyboard` 分流 |
| SHV 版本差异 | 锁定最低 SHV 版本要求写入 README |
| 游戏内读档后旧实体句柄失效 | entityMap 存活性定期清理 + identify 双通道（map + Decorator）兜底；读档后 Decorator 仍有效则正常识别 |
| 多列表删除/切换时数据竞争 | 切换前 flush 原子写；删除二次确认；所有写盘走"临时文件+替换" |
