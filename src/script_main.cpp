#include "vehicle_service.h"
#include "vehicle_store.h"
#include "native_menu.h"
#include "globals.h"
#include "natives.h"
#include "util.h"
#include "log.h"

#include <string>

VehicleStore g_store;
VehicleService g_service;

void showToast(const std::string& text, int kind) {
    vlog::line("toast(%d): %s", kind, text.c_str());
    // 游戏右上角原生通知（文本系统按 UTF-8 解析，直传）
    nat::BEGIN_TEXT_COMMAND_THEFEED_POST("STRING");
    nat::ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(text.c_str());
    nat::END_TEXT_COMMAND_THEFEED_POST_TICKER(FALSE, FALSE);
}

// ---------- 小地图上方载具名（原生 HUD 文本，每帧绘制） ----------

static void drawMinimapName(const std::string& text) {
    nat::SET_TEXT_FONT(7);
    nat::SET_TEXT_SCALE(0.34f, 0.34f);
    nat::SET_TEXT_COLOUR(255, 255, 255, 255);
    nat::SET_TEXT_OUTLINE();
    nat::BEGIN_TEXT_COMMAND_DISPLAY_TEXT("STRING");
    nat::ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(text.c_str()); // UTF-8 直传
    nat::END_TEXT_COMMAND_DISPLAY_TEXT(0.035f, 0.715f, 0);
}

static void updateMinimapName(Vehicle veh) {
    std::string text;
    if (veh && g_store.nameDisplay()) {
        int id = g_service.identify(veh);
        if (id) {
            if (auto* e = g_store.findById(id)) text = e->name;
        }
        if (text.empty()) {
            text = modelDisplayName(nat::GET_ENTITY_MODEL(veh));
            if (text.empty()) text = "载具";
            text += "（未保存）";
        }
    }
    if (!text.empty()) drawMinimapName(text);
}

// ---------- script main ----------

void scriptMainEntry() {
    vlog::init();
    vlog::line("script main started");

    g_service.init();
    g_store.load();
    menu::init(&g_store, &g_service);
    vlog::line("store loaded: lists=%d active=%d entries=%d",
        (int)g_store.lists().size(), g_store.activeListId(), (int)g_store.entries().size());

    DWORD lastCleanup = 0, lastSync = 0;
    Vehicle prevVeh = 0;

    while (true) {
        WAIT(0);
        if (nat::NETWORK_IS_SESSION_STARTED()) continue;      // 不在单机模式
        if (nat::GET_IS_LOADING_SCREEN_ACTIVE()) continue;    // 读条/过场暂停

        menu::tick();

        DWORD now = GetTickCount();
        Vehicle veh = currentPlayerVehicle();

        if (now - lastCleanup > 500) { lastCleanup = now; g_service.cleanupDead(); }

        if (veh) {
            int id = g_service.identify(veh);
            if (id && g_store.findById(id)) {
                g_service.ensureBound(veh, id);
                if (now - lastSync > 1000) {
                    lastSync = now;
                    if (g_service.syncIfChanged(g_store, veh, id))
                        showToast("载具修改已同步", 1);
                }
            }
        }
        // 离开载具时落盘"最后已知位置"
        if (prevVeh && !veh) {
            int pid = g_service.identify(prevVeh);
            if (pid && g_store.findById(pid))
                g_service.updateLastSeen(g_store, prevVeh, pid, true);
        }
        prevVeh = veh;
        updateMinimapName(veh);
    }
}
