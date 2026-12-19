# VehicleSave — GTA5 载具持久化保存 mod

单机（Story Mode）载具收藏 mod：保存当前载具的完整改装配置，随时召唤，改车王修改自动同步。
详见 `plans/mvp.md`（需求与现状）与 `plans/tech-design.md`（当前实现，含实测踩坑记录）。

已实测环境：**GTA V Enhanced（DX12）+ ScriptHookV 1158.13**（Legacy 理论兼容，未长期验证）。

## 功能

- **保存**：开车时按 F7 → 游戏原生屏幕键盘命名（默认车型名，同名自动加序号）→ 全套配置立即落盘
  （颜色/涂装/改装件/轮毂/霓虹/轮胎烟雾/车窗贴膜/livery/车牌文字与样式/氙气灯色/漂移胎/敞篷顶篷；不存损伤）
- **召唤**：菜单一键召唤到面前，驾驶位一侧朝向玩家；删除旧实体再生成保证全游戏唯一
- **改车同步**：驾驶已保存载具时 1Hz 轮询，变化经 2.5s 去抖（稳定才落盘，过滤改车王过渡态/预览瞬态）
  后写盘；写盘失败每秒自动重试；下车后再补采 3 次（+2/+6/+12s），兜住"出场瞬间购买项才生效"的竞态
- **固定车辆**：菜单"车辆"Tab 右栏 = "装备栏"，长列表时快捷召唤；每个列表独立、槽位按固定顺序排列、不限数量；
  固定/取消固定在条目操作菜单里，取消固定只移出装备栏不删车
- **载具名显示**：小地图上方，未保存显示"车型名（未保存）"，可在菜单关闭
- **多列表**：新建/切换/重命名/删除，激活列表重启后保留
- **原生 UI**：单页双 Tab 布局（按钮区 → Tab 区 → 双栏内容区，引擎绘制，DX11/DX12 通吃），游戏原生通知作为反馈，
  无任何渲染 hook；键盘 + 鼠标双导航（Tab 键切焦点区域/悬停高亮/左键选择/滚轮滚动/右键关闭）；菜单打开期间每帧
  屏蔽游戏输入（INPUT_PHONE=27 / 前端响应 / 鼠标射击·瞄准·视角·滚轮切枪 / Tab 武器轮）——菜单内操作不再误触游戏，
  菜单关闭即恢复（屏蔽只维持一帧）

## 按键

| 键 | 作用 |
|---|---|
| F6 | 开关菜单 |
| F7 | 保存当前载具（开车时） |
| F8 | 单机加钱 +$50,000（当前角色，即改 stat SP0/1/2_TOTAL_CASH） |
| Tab | 切换焦点区域：按钮区 → Tab 区 → 左栏(所有车辆) → 右栏(固定车辆) 循环 |
| ↑↓ / 小键盘 2、8 | 栏内导航 |
| ←→ / 小键盘 4、6 | 按钮区/Tab 区内移动；左右栏互切 |
| Enter / 小键盘 5 | 激活（按钮/Tab/行/操作菜单） |
| Esc / Backspace | 返回 / 关闭菜单 |
| R / D（列表管理 Tab） | 重命名 / 删除列表（删除需按两次 D 确认） |
| 鼠标悬停 | 置焦点 + 高亮 |
| 鼠标左键 | 激活悬停元素（仅菜单打开时；菜单外已屏蔽误触） |
| 鼠标滚轮 | 滚动光标所在栏 |
| 鼠标右键 | 返回 / 关闭菜单 |

## 构建

依赖（`fetch_deps.cmd` 自动拉取，需联网）：
- ScriptHookV SDK 头文件与导入库（镜像仓库 deepdrive-scripthookv，仅使用 `inc`/`lib`；**不重分发 ScriptHookV.dll**）
- nlohmann/json 单头文件（已入库 `vendor/nlohmann/json.hpp`）
- ~~imgui~~：已不再使用（当前 UI 为原生绘制），`fetch_deps.cmd` 仍会克隆可忽略

需要：Visual Studio 2022/2026（MSVC v143+ + CMake）。

```
fetch_deps.cmd
build.cmd
```

产物：`build/VehicleSave.asi`

## 安装（GTA V Enhanced）

1. 按 [Script Hook V 官方页](http://www.dev-c.com/gtav/scripthookv/) 安装 Enhanced 版 SHV：
   - `ScriptHookV.dll` → 游戏根目录
   - ASI 加载器用 **`xinput1_4.dll`**（SHV 包内附带；Legacy 版才是 dinput8.dll——Enhanced 的 exe 不导入 dinput8）
2. `VehicleSave.asi` → 游戏根目录
3. 进 Story Mode，F6 打开菜单

数据文件在游戏根目录 `VehicleSave/`（UTF-8 JSON，可直接备份/编辑）；日志 `VehicleSave/vsave.log`。

**写盘可靠性**：所有数据原子写盘（临时文件+替换），失败会记日志（含 Win32 错误码，err=5
多半是文件被编辑器等程序占用）；失败后每秒自动重试；主目录连续 10 次写失败会自动切换到
`%LOCALAPPDATA%\VehicleSave` 兜底（先复制现有数据，并在主目录留 `use_fallback.txt` 标记，
下次启动沿用；想回主目录存储删掉该标记即可）。退出游戏时有未落盘数据会尝试最后一次落盘。

## 已知限制

- **自定义 RGB 车漆**（改车王购买的漆）不支持采集/还原——召唤后颜色回退。故事模式改车王无 RGB 自选盘，
  该状态不可自然产生；配合训练器/其他改车 mod 时才会遇到（决定不做，2026-12-10，详见 `plans/mvp.md`）
- 改车王里长时间停留的"预览"（挑色未买，>2.5s 稳定）仍会被同步捕获；快速浏览预览已被去抖过滤。
  有意保留实时保存语义（不做店内门控延迟提交——玩家可能出店后立即关游戏）
- 召唤时模型加载（最多 ~3 秒）会短暂阻塞脚本
- 载具名显示位置/字号为固定坐标（(0.035, 0.715)），不同分辨率/安全区可能需微调
- 仅支持单机；进入线上模式自动停摆

## 目录结构

```
plans/             需求（mvp.md）与当前实现技术文档（tech-design.md）
src/               mod 源码
  dllmain.cpp        SHV 注册 + 键盘 hook（只投递按键）
  script_main.cpp    脚本主循环（同步/显示/守卫）
  native_menu.*      原生绘制菜单 + 屏幕键盘
  vehicle_service.*  采集/应用/识别/召唤/定向查找/同步（含 SEH 保护的实体操作）
  vehicle_store.*    多列表存储（原子写盘）
  snapshot.h         快照结构；snapshot_json.cpp 序列化
  vehicle_types.h    类别判定/召唤朝向/Decor 编码
  natives.h          native 封装（哈希经 Native DB 校验；存在性检查）
  keyring.h          键盘事件环（主线程 → 脚本线程）
  log.* / util.*     日志 / 路径与原子写
vendor/            SDK 头文件与 json.hpp
build.cmd          一键构建
fetch_deps.cmd     依赖拉取
```
