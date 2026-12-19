#define NOMINMAX
#include <windows.h>
#include "main.h"       // ScriptHookV SDK
#include "keyring.h"
#include "log.h"
#include "vehicle_store.h"

KeyRing g_keys;

// script_main.cpp 中的全局存储
extern VehicleStore g_store;

void scriptMainEntry();  // script_main.cpp

// 键盘 hook：只做按键投递（非重复按下沿），菜单逻辑在脚本线程处理
static void KeyboardHandlerProc(DWORD key, WORD repeats, BYTE scanCode, BOOL isExtended,
    BOOL isWithAlt, BOOL wasKeyDown, BOOL isKeyUp) {
    if (isKeyUp || wasKeyDown) return; // 只处理按下沿
    g_keys.push(key);
    if (key == VK_F6 || key == VK_F7 || key == VK_F8) {
        const char* names[3] = { "F6", "F7", "F8" };
        int idx = key == VK_F6 ? 0 : key == VK_F7 ? 1 : 2;
        vlog::line("hotkey %s", names[idx]);
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        vlog::init();
        vlog::line("dll attached");
        scriptRegister(module, scriptMainEntry);
        keyboardHandlerRegister(KeyboardHandlerProc);
        vlog::line("scriptRegister/keyboardHandlerRegister done");
    } else if (reason == DLL_PROCESS_DETACH) {
        vlog::line("dll detach");
        keyboardHandlerUnregister(KeyboardHandlerProc);
        // 最后一搏：把尚未写盘的数据落盘（纯文件 IO，不碰 native）
        if (g_store.isDirty()) {
            bool ok = g_store.flushActive();
            vlog::line("detach final flush: %s", ok ? "ok" : "FAILED (data may be lost)");
        }
    }
    return TRUE;
}
