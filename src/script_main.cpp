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

    DWORD lastCleanup = 0, lastSync = 0, lastFlushRetry = 0;
    Vehicle prevVeh = 0;

    while (true) {
        WAIT(0);
        if (nat::NETWORK_IS_SESSION_STARTED()) continue;      // 不在单机模式
        if (nat::GET_IS_LOADING_SCREEN_ACTIVE()) continue;    // 读条/过场暂停

        menu::tick();

        // 菜单打开期间屏蔽游戏侧对方向键/Esc 的响应（SHV 键盘 hook 无法拦截按键）：
        // control 27 = INPUT_PHONE（↑ 方向键/滚轮按下 → 打开手机）；前端屏蔽防 Esc 进暂停菜单。
        // 鼠标支持配套：左/右键在菜单外是开枪(24)/瞄准(25)，移动是视角(1/2)，近战左键(142)，
        // 车载滚轮切枪(99/100)，飞机/乘员右键(331/91)。
        // DISABLE_CONTROL_ACTION/DISABLE_FRONTEND 只维持一帧，须每帧调用；菜单关闭自动恢复。
        // 我们的读取走 DISABLED 变体（IS_DISABLED_CONTROL_JUST_PRESSED），被禁用也能读到。
        if (menu::isOpen()) {
            nat::DISABLE_CONTROL_ACTION(0, 27, TRUE);
            nat::DISABLE_CONTROL_ACTION(2, 27, TRUE);
            nat::DISABLE_CONTROL_ACTION(0, 1, TRUE);    // INPUT_LOOK_LR（鼠标视角）
            nat::DISABLE_CONTROL_ACTION(0, 2, TRUE);    // INPUT_LOOK_UD
            nat::DISABLE_CONTROL_ACTION(0, 37, TRUE);   // INPUT_SELECT_WEAPON（Tab → 武器轮；菜单里 Tab=切焦点区域）
            nat::DISABLE_CONTROL_ACTION(0, 24, TRUE);   // INPUT_ATTACK（鼠标左键开枪）
            nat::DISABLE_CONTROL_ACTION(0, 25, TRUE);   // INPUT_AIM（鼠标右键瞄准）
            nat::DISABLE_CONTROL_ACTION(0, 99, TRUE);   // INPUT_VEH_SELECT_NEXT_WEAPON（滚轮上）
            nat::DISABLE_CONTROL_ACTION(0, 100, TRUE);  // INPUT_VEH_SELECT_PREV_WEAPON（滚轮下）
            nat::DISABLE_CONTROL_ACTION(0, 142, TRUE);  // INPUT_MELEE_ATTACK_ALTERNATE（鼠标左键）
            nat::DISABLE_CONTROL_ACTION(0, 331, TRUE);  // INPUT_VEH_FLY_ATTACK2（右键）
            nat::DISABLE_CONTROL_ACTION(0, 91, TRUE);   // INPUT_VEH_PASSENGER_AIM（右键）
            nat::DISABLE_FRONTEND_THIS_FRAME();
        }

        DWORD now = GetTickCount();
        Vehicle veh = currentPlayerVehicle();

        // 上次落盘失败时每秒重试一次（成功后提示，与常规同步区分）
        if (g_store.isDirty() && now - lastFlushRetry > 1000) {
            lastFlushRetry = now;
            if (g_store.flushActive()) showToast("载具数据已补写保存", 1);
        }
        // 兜底目录切换提示（一次）
        if (g_store.consumeFallbackNotice())
            showToast("主目录写入被拒绝，数据改存到 %LOCALAPPDATA%\\VehicleSave", 2);

        if (now - lastCleanup > 500) { lastCleanup = now; g_service.cleanupDead(); }
        g_service.tickDeferred(g_store);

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
        // 离开载具时：落盘"最后已知位置"，并安排延迟补采（兜改车王出场过渡态）
        if (prevVeh && !veh) {
            int pid = g_service.identify(prevVeh);
            if (pid && g_store.findById(pid)) {
                g_service.updateLastSeen(g_store, prevVeh, pid, true);
                g_service.scheduleExitChecks(prevVeh, pid);
            }
        }
        prevVeh = veh;
        updateMinimapName(veh);
    }
}
