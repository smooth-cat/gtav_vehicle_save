#include "vehicle_service.h"
#include "vehicle_store.h"
#include "shared.h"
#include "natives.h"
#include "util.h"
#include "log.h"

#include <string>

VehicleStore g_store;
std::atomic<bool> g_menuOpen{ false };
std::atomic<bool> g_dxReady{ false };
SharedState g_shared;
CommandQueue g_cmds;

static Vehicle g_pendingSaveVeh = 0; // 待命名保存的载具

// ---------- toast ----------

static float nowSec() { return (float)(GetTickCount64() / 1000.0); }

static void pushToast(const std::string& text, int kind) {
    std::lock_guard<std::mutex> lk(g_shared.mtx);
    g_shared.toasts.push_back({ text, nowSec() + 4.0f, kind });
    while (g_shared.toasts.size() > 6) g_shared.toasts.pop_front();
    vlog::line("toast(%d): %s", kind, text.c_str());

    // ImGui 未就绪时（Enhanced 上 DX11 后端初始化会失败），用游戏右上角通知兜底
    if (!g_dxReady.load(std::memory_order_relaxed)) {
        std::string acp = util::utf8ToGame(text);
        nat::BEGIN_TEXT_COMMAND_THEFEED_POST("STRING");
        nat::ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(acp.c_str());
        nat::END_TEXT_COMMAND_THEFEED_POST_TICKER(FALSE, FALSE);
    }
}

static void pruneToasts() {
    std::lock_guard<std::mutex> lk(g_shared.mtx);
    float t = nowSec();
    while (!g_shared.toasts.empty() && g_shared.toasts.front().until < t) g_shared.toasts.pop_front();
}

// ---------- shared mirror ----------

static void refreshShared() {
    std::lock_guard<std::mutex> lk(g_shared.mtx);
    g_shared.entries.clear();
    for (auto& e : g_store.entries())
        g_shared.entries.push_back({ e.id, e.name, e.snap.modelName, e.snap.plate, e.snap.vehicleClass });
    g_shared.lists.clear();
    for (auto& l : g_store.lists())
        g_shared.lists.push_back({ l.id, l.name });
    g_shared.activeListId = g_store.activeListId();
    g_shared.activeListName = g_store.activeListName();
    g_shared.nameDisplayEnabled = g_store.nameDisplay();
}

// ---------- save flow ----------

static void openSaveFlow() {
    Vehicle veh = currentPlayerVehicle();
    if (!veh) { pushToast("未在驾驶载具", 2); return; }
    int id = g_service.identify(veh);
    if (id) {
        if (auto* e = g_store.findById(id)) { pushToast("该载具已保存：" + e->name, 0); return; }
    }
    vlog::line("save flow: begin capture veh=%d (verbose on)", (int)veh);
    vlog::setVerbose(true);
    VehicleSnapshot snap;
    bool ok = VehicleService::capture(veh, snap);
    vlog::setVerbose(false);
    vlog::line("save flow: capture done ok=%d model=%s plate=%s", (int)ok,
        snap.modelName.c_str(), snap.plate.c_str());
    if (!ok) { pushToast("读取载具信息失败", 2); return; }
    std::string def = snap.modelName.empty() ? "载具" : snap.modelName;
    {
        std::lock_guard<std::mutex> lk(g_shared.mtx);
        g_shared.saveDialogOpen = true;
        g_shared.saveDefaultName = def;
    }
    g_pendingSaveVeh = veh;
}

// ---------- commands ----------

static void processCommands() {
    Command c;
    bool changed = false;
    while (g_cmds.pop(c)) {
        changed = true;
        vlog::line("cmd: type=%d id=%d str=%s", (int)c.type, c.id, c.str.c_str());
        switch (c.type) {
        case CmdType::SaveCurrent:
            openSaveFlow();
            break;
        case CmdType::ConfirmSave: {
            if (!g_pendingSaveVeh) break;
            vlog::line("confirm save: capture veh=%d (verbose on)", (int)g_pendingSaveVeh);
            vlog::setVerbose(true);
            VehicleSnapshot snap;
            bool ok = VehicleService::capture(g_pendingSaveVeh, snap);
            vlog::setVerbose(false);
            if (ok) {
                int id = g_store.addEntry(c.str, snap);
                g_service.bind(g_pendingSaveVeh, id);
                vlog::line("saved: id=%d name=%s", id, c.str.c_str());
                pushToast("已保存：" + c.str, 1);
            } else {
                vlog::line("confirm save: capture FAILED");
                pushToast("读取载具信息失败", 2);
            }
            g_pendingSaveVeh = 0;
            g_shared.mtx.lock();
            g_shared.saveDialogOpen = false;
            g_shared.mtx.unlock();
            break;
        }
        case CmdType::CancelSave:
            g_pendingSaveVeh = 0;
            g_shared.mtx.lock();
            g_shared.saveDialogOpen = false;
            g_shared.mtx.unlock();
            break;
        case CmdType::Summon: {
            g_shared.mtx.lock(); g_shared.busy = true; g_shared.mtx.unlock();
            std::string err;
            bool ok = g_service.summon(g_store, c.id, err);
            g_shared.mtx.lock(); g_shared.busy = false; g_shared.mtx.unlock();
            if (ok) {
                auto* e = g_store.findById(c.id);
                pushToast("已召唤：" + (e ? e->name : ""), 1);
            } else {
                pushToast(err.empty() ? "召唤失败" : err, 2);
            }
            break;
        }
        case CmdType::RenameEntry:
            if (!c.str.empty()) g_store.renameById(c.id, c.str);
            break;
        case CmdType::DeleteEntry:
            g_store.removeById(c.id);
            break;
        case CmdType::NewList: {
            int id = g_store.createList(c.str);
            g_store.switchList(id);
            g_service.clearIdentity();
            pushToast("已切换到：" + g_store.activeListName(), 1);
            break;
        }
        case CmdType::SwitchList:
            if (g_store.switchList(c.id)) {
                g_service.clearIdentity();
                pushToast("已切换到：" + g_store.activeListName(), 1);
            }
            break;
        case CmdType::RenameList:
            if (!c.str.empty()) g_store.renameList(c.id, c.str);
            break;
        case CmdType::DeleteList:
            if (g_store.deleteList(c.id)) {
                g_service.clearIdentity();
                pushToast("列表已删除", 1);
            } else {
                pushToast("至少保留一个列表", 2);
            }
            break;
        case CmdType::ToggleNameDisplay:
            g_store.setNameDisplay(c.str == "1");
            break;
        }
    }
    if (changed) refreshShared();
}

// ---------- overlay 文本（脚本线程算，UI 线程画） ----------

static void updateOverlayText(Vehicle veh) {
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
    std::lock_guard<std::mutex> lk(g_shared.mtx);
    g_shared.overlayText = text;
}

// ---------- script main ----------

void scriptMainEntry() {
    vlog::init();
    vlog::line("script main started");

    g_service.init();
    g_store.load();
    refreshShared();
    {
        std::lock_guard<std::mutex> lk(g_shared.mtx);
        vlog::line("store loaded: lists=%d active=%d(%s) entries=%d",
            (int)g_shared.lists.size(), g_shared.activeListId,
            g_shared.activeListName.c_str(), (int)g_shared.entries.size());
    }

    DWORD lastCleanup = 0, lastSync = 0;

    while (true) {
        WAIT(0);
        if (nat::NETWORK_IS_SESSION_STARTED()) continue;      // 不在单机模式
        if (nat::GET_IS_LOADING_SCREEN_ACTIVE()) continue;    // 读条/过场暂停

        pruneToasts();
        processCommands();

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
                        pushToast("载具修改已同步", 1);
                }
            }
        }
        updateOverlayText(veh);
    }
}
