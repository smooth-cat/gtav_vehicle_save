#define NOMINMAX
#include <windows.h>
#include "main.h"       // ScriptHookV SDK
#include "keyring.h"
#include "log.h"

KeyRing g_keys;

void scriptMainEntry();  // script_main.cpp

// 键盘 hook：只做按键投递（非重复按下沿），菜单逻辑在脚本线程处理
static void KeyboardHandlerProc(DWORD key, WORD repeats, BYTE scanCode, BOOL isExtended,
    BOOL isWithAlt, BOOL wasKeyDown, BOOL isKeyUp) {
    if (isKeyUp || wasKeyDown) return; // 只处理按下沿
    g_keys.push(key);
    if (key == VK_F6 || key == VK_F7)
        vlog::line("hotkey %s", key == VK_F6 ? "F6" : "F7");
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
    }
    return TRUE;
}
