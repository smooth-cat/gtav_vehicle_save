#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <atomic>
#include "main.h"       // ScriptHookV SDK
#include "ui.h"
#include "shared.h"
#include "log.h"
#include "util.h"

static HMODULE g_module = nullptr;
static WNDPROC g_origProc = nullptr;
static HWND g_hwnd = nullptr;

void scriptMainEntry();  // script_main.cpp

LRESULT CALLBACK HookWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (uiWndProc(h, msg, wp, lp)) return 0; // ImGui 吃掉（菜单打开时）
    return CallWindowProcW(g_origProc, h, msg, wp, lp);
}

static void OnPresent(void* scPtr) {
    auto* sc = (IDXGISwapChain*)scPtr;
    if (!g_dxReady.load(std::memory_order_acquire)) {
        static bool probed = false;
        if (probed) return;
        probed = true;

        DXGI_SWAP_CHAIN_DESC desc{};
        if (SUCCEEDED(sc->GetDesc(&desc)))
            vlog::line("present: swapchain %dx%d format=%d windowed=%d, hwnd=0x%p",
                desc.BufferDesc.Width, desc.BufferDesc.Height, (int)desc.BufferDesc.Format,
                (int)desc.Windowed, (void*)desc.OutputWindow);

        ID3D11Device* dev = nullptr;
        HRESULT hr11 = sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev);
        vlog::line("present: GetDevice(ID3D11Device) hr=0x%08lX %s",
            (unsigned long)hr11, SUCCEEDED(hr11) && dev ? "(DX11 ok)" : "(fail -> DX12 game?)");
        if (SUCCEEDED(hr11) && dev) {
            ID3D11DeviceContext* ctx = nullptr;
            dev->GetImmediateContext(&ctx);
            HWND hwnd = desc.OutputWindow;
            if (!hwnd || !IsWindow(hwnd)) hwnd = FindWindowW(L"GrcWindow", nullptr);
            if (hwnd) {
                g_hwnd = hwnd;
                g_origProc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)HookWndProc);
                vlog::line("present: wndproc subclassed, hwnd=0x%p", (void*)hwnd);
            } else {
                vlog::line("present: WARN no game window found");
            }
            uiInit(hwnd, dev, ctx);
            if (ctx) ctx->Release();
            dev->Release();
            g_dxReady.store(true, std::memory_order_release);
            vlog::line("present: ImGui(DX11) initialized");
        } else {
            vlog::line("present: DX12 游戏版检测到，ImGui 暂不支持（UI/提示走 HUD 通知兜底）");
            vlog::line("present: DX12 backend TODO");
        }
        return;
    }
    if (g_dxReady.load(std::memory_order_acquire)) {
        // 有内容（菜单/提示/小地图名）才跑 ImGui，关闭时零开销
        bool needDraw;
        {
            needDraw = g_menuOpen.load(std::memory_order_relaxed);
            if (!needDraw) {
                std::lock_guard<std::mutex> lk(g_shared.mtx);
                needDraw = !g_shared.toasts.empty() || !g_shared.overlayText.empty();
            }
        }
        if (needDraw) uiDraw();
    }
}

static void KeyboardHandlerProc(DWORD key, WORD repeats, BYTE scanCode, BOOL isExtended,
    BOOL isWithAlt, BOOL wasKeyDown, BOOL isKeyUp) {
    if (isKeyUp || wasKeyDown) return; // 只处理按下沿
    if (key == VK_F6) {
        bool v = g_menuOpen.load(std::memory_order_relaxed);
        g_menuOpen.store(!v, std::memory_order_relaxed);
        vlog::line("hotkey F6 -> menu %s", !v ? "open" : "close");
    } else if (key == VK_F7) {
        Command c; c.type = CmdType::SaveCurrent;
        g_cmds.push(std::move(c));
        vlog::line("hotkey F7 -> SaveCurrent");
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
        vlog::init();
        vlog::line("dll attached, module=0x%p", (void*)module);
        scriptRegister(module, scriptMainEntry);
        presentCallbackRegister(OnPresent);
        keyboardHandlerRegister(KeyboardHandlerProc);
        vlog::line("scriptRegister/presentCallbackRegister/keyboardHandlerRegister done");
    } else if (reason == DLL_PROCESS_DETACH) {
        vlog::line("dll detach");
        keyboardHandlerUnregister(KeyboardHandlerProc);
        presentCallbackUnregister(OnPresent);
        if (g_hwnd && g_origProc)
            SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)g_origProc);
        uiShutdown();
    }
    return TRUE;
}
