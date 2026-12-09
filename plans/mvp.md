# gta5 载具持久化保存 mod（MVP 需求与现状）

> 状态：MVP 功能已实现并通过实机验证（GTA V Enhanced / SHV 1158.13）。
> 本文档描述**当前仓库实际行为**，与代码同步（2026-12-09）。

## 功能与操作（已实现）

| 功能 | 操作 | 说明 |
|---|---|---|
| 保存 | 开车时按 **F7**（或菜单里选"保存当前载具"） | 弹游戏原生屏幕键盘命名（默认车型名，同名自动加序号）→ 采集全套配置 → 立即写盘 |
| 召唤 | F6 → 选中条目 → Enter → "召唤到面前" | 满血满油、熄火、解锁、无 NPC；**删除旧实体再生成**保证唯一 |
| 唯一性 | 自动 | 会话内：映射表直接删；跨会话：按"最后已知位置"+玩家位置定向搜索（Decor/车牌匹配才删） |
| 改车同步 | 自动 | 驾驶已保存载具时 1Hz 轮询比对，变化稳定 2.5s 才提交落盘（去抖）；写盘失败自动重试；下车后 +2/+6/+12s 补采 |
| 载具名显示 | 自动 | 小地图上方显示收藏名；未保存显示"车型名（未保存）"；菜单可开关 |
| 多列表 | 菜单"列表管理" | 新建/切换（Enter）/重命名（R）/删除（D 按两次确认）；至少保留一个 |
| 反馈 | 自动 | 所有结果走游戏右上角原生通知（THEFEED）+ vsave.log |

**按键**：F6 开关菜单 · F7 保存当前载具 · ↑↓（或小键盘 2/8）导航 · Enter（小键盘 5）选择 · Esc/Backspace 返回/关闭

**菜单**：原生绘制的 trainer 风格菜单（`DRAW_RECT` + 文本 natives，**DX11/DX12 通吃**），纯键盘导航。

## 技术栈（实际）

- ScriptHookV + C++（.asi），无 ImGui（已移除，改用原生绘制菜单）
- 数据：`VehicleSave/lists.json`（索引）+ `VehicleSave/lists/<id>.json`（每列表）+ `VehicleSave/config.json`，均原子写盘（临时文件+替换）；
  写失败带错误码记日志、每秒重试、连续 10 次失败自动切 `%LOCALAPPDATA%\VehicleSave` 兜底（复制数据+留 use_fallback.txt 标记）；
  退出游戏时未落盘数据做最后尝试
- 日志：`VehicleSave/vsave.log`（追加、带时间戳、verbose 分级）
- 无 Present hook、无窗口子类化——不碰渲染管线

## 实测结论（已验证，勿再走弯路）

1. **GTA V Enhanced 不导入 dinput8.dll**——ASI 加载器必须用 `xinput1_4.dll`（SHV 包或 Ultimate ASI Loader）；Legacy 用 dinput8.dll
2. **SHV Enhanced（1158.13）没有导出 `getNativeHandler`**——native 存在性检查在该版本退化为"默认存在"（Legacy 有效）
3. **指针参数 native**：`DELETE_VEHICLE(Vehicle*)` / `DELETE_ENTITY` / `DELETE_PED` 是 in/out 指针传参（native 会把句柄清零）；`GET_VEHICLE_EXTRA_COLOUR_5/_6`、`GET_VEHICLE_COLOURS`、`GET_VEHICLE_NEON_COLOUR`、`GET_VEHICLE_TYRE_SMOKE_COLOR`、`GET_GROUND_Z_FOR_3D_COORD`(6 参)、`GET_MODEL_DIMENSIONS` 等都是输出指针参数。手写封装必须对齐 SDK natives.h
4. **HUD 文本**：中文渲染必须 **font 7 + UTF-8 直传**（文本 native 按 UTF-8 解析；不要转 GBK）
5. **Decor 不跨游戏存档持久**：跨会话识别不能依赖 Decor（会话内可靠）
6. mod 召唤的车是任务实体，**不进游戏存档**——重启游戏自动消失，无旧车堆积问题

## 已知问题 / 限制（按优先级）

1. **自定义 RGB 车漆未支持**：改车王买的 RGB 漆（`SET_VEHICLE_CUSTOM_*_COLOUR` 一族）不在采集/应用范围。后果：召唤后颜色回退；且 1Hz 同步会把未还原的颜色写回模板（模板被覆写）。修复方向已调研（IS_CUSTOM + GET/SET/CLEAR_CUSTOM natives），尚未实施
2. **改车王预览污染**（已大幅缓解）：快速浏览预览被 2.5s 去抖过滤；长时间停留的预览仍会提交。彻底方案仍是改车王位置启发式门控（只更新内存，出店/下车落盘）。暂缓实施
3. `enveffScale` 浮点未量化，存在 diff 噪音（量化为 1/255 的修复已设计未实施）
4. ~~`customTires` 标志恒为 false~~ 已修：经 `GET_VEHICLE_MOD_VARIATION(veh, 23)` 采集；轮毂 variation 存了不应用
5. 菜单纯键盘导航（无鼠标）； summon 过程阻塞脚本线程（模型加载最多 ~3 秒）
6. `util.cpp` 里 `utf8ToGame/gameToUtf8` 已弃用未删（undo 恢复的残留）

## 里程碑记录

| 状态 | 内容 |
|---|---|
| ✅ M1 | .asi 骨架、SHV 集成、json 存储、日志 |
| ✅ M2 | 保存/召唤/唯一性/多列表/原生菜单（汽车+摩托及通用类别） |
| ✅ M2.5 | Enhanced 适配（xinput1_4 加载器、指针 native、字体/编码实测） |
| ✅ M2.6 | 改车同步可靠性修复（2026-12-09 实测定位+修复）：写盘失败静默丢失数据（文件被占用时 MoveFileExW err=5）→ 失败日志+脏标记重试+LOCALAPPDATA 兜底+detach 最终落盘；同步 2.5s 去抖；下车补采；召唤后归一化（logDiff 逐字段）；customTires 采集。实测：LSC 改色→关游戏→重启召唤，颜色正确还原 |
| ✅ M2.7 | 菜单输入屏蔽（2026-12-10）：菜单打开期间每帧 DISABLE_CONTROL_ACTION(27)/DISABLE_FRONTEND_THIS_FRAME，方向键导航不再误开手机、Esc 不再误开暂停菜单，关闭即恢复。实测通过 |
| ⬜ M3 | 自定义 RGB 车漆、LSC 预览门控（去抖已缓解，彻底方案可选）、enveff 量化 |
| ⬜ M4 | 特殊载具类别召唤优化（直升机旋翼半径/船/飞机，当前已有基础分支） |
| ⬜ M5 | 打磨：鼠标支持、README 终稿、稳定性长期测试 |
| ⬜ 低优先 | 自动恢复配置（车型+车牌收养）：仅在使用"收藏真实世界车辆"场景有价值；当前召唤流不依赖跨会话识别（召唤车为任务实体，重启即消失，实测召唤链路正确），暂缓 |
