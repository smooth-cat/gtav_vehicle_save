#pragma once
struct HWND__;

// Present 线程（渲染）里绘制全部 ImGui 界面；只读 shared 镜像，动作通过命令队列下发
// device/context 在首次 present 时从游戏交换链获取
void uiInit(struct HWND__* hwnd, struct ID3D11Device* device, struct ID3D11DeviceContext* context);
void uiDraw();            // 每帧调用（含 NewFrame/Render）
void uiShutdown();
// WndProc 分流：菜单打开时喂给 ImGui 并吞掉游戏按键；返回 true 表示消息已被吃掉
bool uiWndProc(struct HWND__* hwnd, unsigned int msg, unsigned long long wParam, long long lParam);
