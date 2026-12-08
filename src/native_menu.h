#pragma once
#include <string>

struct VehicleStore;
struct VehicleService;

// 原生绘制菜单（trainer 风格，DX11/DX12 通吃，全部在脚本线程运行）
namespace menu {

void init(VehicleStore* store, VehicleService* svc);
bool isOpen();
void tick();   // 每帧调用：按键消费、屏幕键盘轮询、菜单绘制、保存流程

} // namespace menu
