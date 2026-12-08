# VehicleSave — GTA5 载具持久化保存 mod

单机（Story Mode）载具收藏 mod：保存当前载具的完整改装配置，随时召唤，改车王修改自动同步。详见 `plans/mvp.md`（需求）与 `plans/tech-design.md`（技术方案）。

## 功能（MVP）

- **保存**：驾驶载具时按 F7（或菜单里点"保存当前载具"），弹出命名对话框（默认车型名，同名自动加序号），保存全套改装配置（颜色/涂装/改装件/轮毂/霓虹/轮胎烟雾/车窗贴膜/livery/车牌），不保存车况损伤
- **召唤**：菜单列表中一键召唤到面前，驾驶位一侧朝向玩家；同一载具全游戏唯一存在（召唤会先移除旧的）；玩家正驾驶目标载具时禁止召唤
- **改车同步**：驾驶已保存的载具进改车王改装，约 1 秒轮询同步，一改立即落盘
- **小地图上方载具名显示**：已保存显示收藏名，未保存显示"车型名（未保存）"，可在设置里关闭
- **多列表**：新建/切换/重命名/删除收藏列表，激活列表重启后保留
- **按键**：F6 开关菜单，F7 保存当前载具

## 构建

依赖（脚本 `fetch_deps.cmd` 自动拉取，需联网）：
- [Dear ImGui](https://github.com/ocornut/imgui)
- [nlohmann/json](https://github.com/nlohmann/json)（单头文件）
- ScriptHookV SDK 头文件 + 导入库（来自 [deepdrive-scripthookv](https://github.com/zmonoid/deepdrive-scripthookv)，仅使用其 `inc`/`lib`，**不重分发 ScriptHookV.dll 本体**）

需要：Visual Studio 2022/2026（含 MSVC v143+ 工具集与 CMake）。

```
fetch_deps.cmd
build.cmd
```

产物：`build/VehicleSave.asi`

## 安装

1. 按 [Script Hook V 官方页](http://www.dev-c.com/gtav/scripthookv/) 安装 ScriptHookV（游戏根目录放 `ScriptHookV.dll` + ASI loader，版本需匹配游戏版本）
2. 把 `VehicleSave.asi` 复制到游戏根目录
3. 进 Story Mode，F6 打开菜单

数据文件生成在游戏根目录 `VehicleSave/`（lists.json + lists/<id>.json + config.json），均为 UTF-8 JSON，可直接备份/编辑。

## 已知限制 / TODO

- 自定义轮胎（customTires）标志暂未采集（capture 时恒为 false）
- 轮毂 variation 已存储但暂无对应应用 native
- 召唤唯一性检查基于会话内映射 + Decorator；游戏重启后世界里遗留的已保存载具依赖 Decor 是否保留
- 菜单为键盘导航（ImGui NavEnableKeyboard），暂不支持鼠标点击
- 未做 BattlEye 之外的完整性测试，游戏版本更新导致 native 变更时需关注 SHV 日志

## 目录结构

```
plans/            需求与技术方案
src/              mod 源码
  natives.h       native 封装（哈希经 alloc8or Native DB 校验）
  snapshot.h      载具快照数据结构
  snapshot_json.* 快照 JSON 序列化
  vehicle_store.* 多列表存储（原子写盘）
  vehicle_service.* 采集/应用/召唤/识别/同步
  vehicle_types.h 载具类别与召唤朝向
  ui.*            ImGui 界面
  script_main.cpp 脚本主循环 + 命令处理
  dllmain.cpp     SHV 注册 / Present 回调 / 窗口消息分流
vendor/           第三方依赖（不入库）
build.cmd         一键构建
fetch_deps.cmd    依赖拉取
```
