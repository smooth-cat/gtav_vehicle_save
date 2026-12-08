#include "native_menu.h"
#include "globals.h"
#include "keyring.h"
#include "natives.h"
#include "util.h"
#include "log.h"
#include "vehicle_types.h"
#include "vehicle_service.h"   // 完整类型（含 vehicle_store.h）

#include <string>
#include <vector>
#include <cmath>

static VehicleStore* s_store = nullptr;
static VehicleService* s_svc = nullptr;

void menu::init(VehicleStore* store, VehicleService* svc) { s_store = store; s_svc = svc; }

// ---------- 状态 ----------
enum class Page { None, Main, EntryActions, Lists };
static Page s_page = Page::None;
static int s_sel = 0;
static int s_offset = 0;
static int s_actionEntry = 0;      // EntryActions 页对应条目
static int s_listDeleteConfirm = -1;
static bool s_busy = false;        // 召唤执行中（阻塞脚本线程期间防重入）

// 屏幕键盘模态
enum class Kb { None, SaveName, NewList, RenameList, RenameEntry };
static Kb s_kb = Kb::None;
static int s_kbTarget = 0;
static Vehicle s_saveVeh = 0;      // 待命名保存的载具

bool menu::isOpen() { return s_page != Page::None; }

// ---------- toast ----------
static void toast(const std::string& text, int kind) {
    showToast(text, kind);
}

// ---------- 屏幕键盘 ----------
static void startKb(Kb purpose, const std::string& defaultText, int target = 0) {
    s_kb = purpose;
    s_kbTarget = target;
    nat::DISPLAY_ONSCREEN_KEYBOARD(0, "FMMC_KEY_TIP8", "", defaultText.c_str(), "", "", "", 32); // UTF-8 直传
    vlog::line("onscreen keyboard open purpose=%d default=%s", (int)purpose, defaultText.c_str());
}

static void finishKb(Kb purpose, const std::string& res, bool confirmed) {
    if (!confirmed || util::trim(res).empty()) {
        toast("已取消", 0);
        return;
    }
    switch (purpose) {
    case Kb::SaveName: {
        if (!s_saveVeh || !nat::DOES_ENTITY_EXIST(s_saveVeh)) { toast("载具已不存在", 2); s_saveVeh = 0; break; }
        VehicleSnapshot snap;
        if (VehicleService::capture(s_saveVeh, snap)) {
            int id = s_store->addEntry(res, snap);
            s_svc->bind(s_saveVeh, id);
            toast("已保存：" + res, 1);
            vlog::line("saved: id=%d name=%s", id, res.c_str());
        } else {
            toast("读取载具信息失败", 2);
        }
        s_saveVeh = 0;
        break;
    }
    case Kb::NewList:
        s_store->createList(res);
        toast("已新建列表：" + res, 1);
        break;
    case Kb::RenameList:
        s_store->renameList(s_kbTarget, res);
        toast("已重命名", 1);
        break;
    case Kb::RenameEntry:
        s_store->renameById(s_kbTarget, res);
        toast("已重命名：" + res, 1);
        break;
    default: break;
    }
}

// ---------- 保存流程 ----------
static void startSaveFlow() {
    if (s_busy) { toast("正在处理其他操作", 2); return; }
    Vehicle veh = currentPlayerVehicle();
    if (!veh) { toast("未在驾驶载具", 2); return; }
    int id = s_svc->identify(veh);
    if (id) {
        if (auto* e = s_store->findById(id)) { toast("该载具已保存：" + e->name, 0); return; }
    }
    vlog::line("save flow: begin capture veh=%d (verbose on)", (int)veh);
    vlog::setVerbose(true);
    VehicleSnapshot snap;
    bool ok = VehicleService::capture(veh, snap);
    vlog::setVerbose(false);
    vlog::line("save flow: capture done ok=%d model=%s plate=%s", (int)ok,
        snap.modelName.c_str(), snap.plate.c_str());
    if (!ok) { toast("读取载具信息失败", 2); return; }
    s_saveVeh = veh;
    std::string def = snap.modelName.empty() ? "载具" : snap.modelName;
    startKb(Kb::SaveName, def);
}

// ---------- 菜单条目模型 ----------
struct Item {
    std::string text;
    int kind = 0;   // 含义随页而变
    int id = 0;
    std::string sub; // 附加显示（如车牌）
};
enum { K_SAVE = 1, K_ENTRY = 2, K_LISTS = 3, K_NAMEDISP = 4, K_LISTSEL = 5, K_NEWLIST = 6, K_SUMMON = 7, K_RENAME = 8, K_DELETE = 9, K_BACK = 10 };

static std::vector<Item> buildItems(Page page) {
    std::vector<Item> items;
    if (page == Page::Main) {
        items.push_back({ "[保存当前载具]  (F7)", K_SAVE });
        for (auto& e : s_store->entries())
            items.push_back({ e.name, K_ENTRY, e.id, e.snap.plate });
        items.push_back({ "[列表管理]", K_LISTS });
        items.push_back({ std::string("[小地图显示载具名: ") + (s_store->nameDisplay() ? "开" : "关") + "]", K_NAMEDISP });
    } else if (page == Page::EntryActions) {
        const VehicleStore::Entry* e = s_store->findById(s_actionEntry);
        std::string title = e ? e->name : "(已删除)";
        items.push_back({ "召唤到面前", K_SUMMON });
        items.push_back({ "重命名", K_RENAME });
        items.push_back({ "删除", K_DELETE });
        items.push_back({ "返回", K_BACK });
        (void)title;
    } else if (page == Page::Lists) {
        for (auto& l : s_store->lists())
            items.push_back({ l.name + (l.id == s_store->activeListId() ? "  [当前]" : ""), K_LISTSEL, l.id });
        items.push_back({ "[新建列表]", K_NEWLIST });
    }
    return items;
}

static void setPage(Page p) { s_page = p; s_sel = 0; s_offset = 0; s_listDeleteConfirm = -1; }

static void activateItem(Page page, const Item& it) {
    if (page == Page::Main) {
        switch (it.kind) {
        case K_SAVE: startSaveFlow(); break;
        case K_ENTRY: s_actionEntry = it.id; setPage(Page::EntryActions); break;
        case K_LISTS: setPage(Page::Lists); break;
        case K_NAMEDISP:
            s_store->setNameDisplay(!s_store->nameDisplay());
            toast(std::string("小地图显示已") + (s_store->nameDisplay() ? "开启" : "关闭"), 1);
            break;
        }
    } else if (page == Page::EntryActions) {
        switch (it.kind) {
        case K_SUMMON: {
            if (s_busy) { toast("正在处理其他操作", 2); break; }
            s_busy = true;
            std::string err;
            bool ok = s_svc->summon(*s_store, s_actionEntry, err);
            s_busy = false;
            if (ok) {
                auto* e = s_store->findById(s_actionEntry);
                toast("已召唤：" + (e ? e->name : ""), 1);
            } else {
                toast(err.empty() ? "召唤失败" : err, 2);
            }
            break;
        }
        case K_RENAME: {
            const VehicleStore::Entry* e = s_store->findById(s_actionEntry);
            startKb(Kb::RenameEntry, e ? e->name : "", s_actionEntry);
            break;
        }
        case K_DELETE:
            s_store->removeById(s_actionEntry);
            toast("已删除", 1);
            setPage(Page::Main);
            break;
        case K_BACK: setPage(Page::Main); break;
        }
    } else if (page == Page::Lists) {
        switch (it.kind) {
        case K_LISTSEL:
            if (s_store->switchList(it.id)) {
                s_svc->clearIdentity();
                toast("已切换到：" + s_store->activeListName(), 1);
            }
            break;
        case K_NEWLIST: startKb(Kb::NewList, ""); break;
        }
    }
}

static void handleKey(DWORD vk, Page page) {
    std::vector<Item> items = buildItems(page);
    if (items.empty()) return;
    if (s_sel >= (int)items.size()) s_sel = (int)items.size() - 1;

    switch (vk) {
    case VK_UP: case VK_NUMPAD8:
        if (s_sel > 0) { s_sel--; s_listDeleteConfirm = -1; }
        break;
    case VK_DOWN: case VK_NUMPAD2:
        if (s_sel + 1 < (int)items.size()) { s_sel++; s_listDeleteConfirm = -1; }
        break;
    case VK_RETURN: case VK_NUMPAD5:
        activateItem(page, items[s_sel]);
        break;
    case VK_BACK: case VK_ESCAPE:
        if (page == Page::Main) setPage(Page::None);
        else setPage(Page::Main);
        break;
    default:
        // Lists 页专用键
        if (page == Page::Lists) {
            if (vk == 'R') {
                auto& lists = const_cast<std::vector<VehicleStore::ListMeta>&>(s_store->lists());
                if (s_sel < (int)lists.size())
                    startKb(Kb::RenameList, lists[s_sel].name, lists[s_sel].id);
            } else if (vk == 'D') {
                if (s_listDeleteConfirm == s_sel) {
                    if (s_store->deleteList(items[s_sel].id)) {
                        s_svc->clearIdentity();
                        toast("列表已删除", 1);
                    } else toast("至少保留一个列表", 2);
                    s_listDeleteConfirm = -1;
                } else {
                    s_listDeleteConfirm = s_sel;
                    toast("再按一次 D 确认删除", 2);
                }
            }
        }
        break;
    }
}

// ---------- 绘制 ----------
static int s_font = 4;   // F8 循环 0..7
static int s_enc = 0;    // F9 切换：0=UTF-8 直传 1=UTF-8→GBK

static std::string encText(const std::string& utf8) {
    return s_enc == 0 ? utf8 : util::utf8ToGame(utf8);
}

static void drawText(float x, float y, const std::string& utf8, float scale, int r, int g, int b, bool center = false) {
    nat::SET_TEXT_FONT(s_font);
    nat::SET_TEXT_SCALE(scale, scale);
    nat::SET_TEXT_COLOUR(r, g, b, 255);
    nat::SET_TEXT_OUTLINE();
    nat::SET_TEXT_CENTRE(center ? TRUE : FALSE);
    nat::BEGIN_TEXT_COMMAND_DISPLAY_TEXT("STRING");
    nat::ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(encText(utf8).c_str());
    nat::END_TEXT_COMMAND_DISPLAY_TEXT(x, y, 0);
}

static void drawMenu() {
    Page page = s_page;
    std::vector<Item> items = buildItems(page);
    if (items.empty()) return;
    if (s_sel >= (int)items.size()) s_sel = (int)items.size() - 1;
    if (s_offset > s_sel) s_offset = s_sel;
    const int kMaxRows = 10;
    if (s_offset + kMaxRows <= s_sel) s_offset = s_sel - kMaxRows + 1;
    if (s_offset < 0) s_offset = 0;

    const float x = 0.115f, y = 0.07f, w = 0.17f, rowH = 0.032f, titleH = 0.038f, footerH = 0.032f;
    int visible = (int)items.size() - s_offset;
    if (visible > kMaxRows) visible = kMaxRows;
    float totalH = titleH + visible * rowH + footerH;

    // 面板
    nat::DRAW_RECT(x + w / 2, y + 0.06f + totalH / 2, w, totalH, 15, 15, 15, 210, FALSE);
    // 标题栏
    nat::DRAW_RECT(x + w / 2, y + 0.06f + titleH / 2, w, titleH, 40, 90, 200, 235, FALSE);
    const char* title = page == Page::Main ? "载具收藏" : page == Page::Lists ? "列表管理" : "载具操作";
    drawText(x + w / 2, y + 0.06f + titleH / 2 - 0.012f, title, 0.36f, 255, 255, 255, true);

    for (int i = 0; i < visible; i++) {
        int idx = s_offset + i;
        float rowTop = y + 0.06f + titleH + i * rowH;
        if (idx == s_sel)
            nat::DRAW_RECT(x + w / 2, rowTop + rowH / 2, w, rowH, 60, 130, 240, 130, FALSE);
        Item& it = items[idx];
        std::string line = it.text + (it.sub.empty() ? "" : ("  " + it.sub));
        drawText(x + 0.004f, rowTop + 0.004f, line, 0.31f, 235, 235, 235);
    }

    // 页脚提示
    float footTop = y + 0.06f + titleH + visible * rowH;
    nat::DRAW_RECT(x + w / 2, footTop + footerH / 2, w, footerH, 25, 25, 25, 220, FALSE);
    const char* hint =
        page == Page::Main ? "Enter=选择 F7=保存 Esc=关闭 | F8=字体 F9=编码" :
        page == Page::Lists ? "Enter=当前 R=重命名 D=删除" :
        "Enter=选择  Esc=返回";
    drawText(x + w / 2, footTop + 0.006f, hint, 0.24f, 180, 180, 180, true);
}

// ---------- 每帧 tick ----------
void menu::tick() {
    // 屏幕键盘轮询
    if (s_kb != Kb::None) {
        int r = nat::UPDATE_ONSCREEN_KEYBOARD();
        if (r != 0) {
            Kb purpose = s_kb;
            s_kb = Kb::None;
            std::string res;
            if (r == 1) {
                const char* p = nat::GET_ONSCREEN_KEYBOARD_RESULT();
                if (p) res = p; // 结果按 UTF-8 处理
            }
            finishKb(purpose, res, r == 1);
        }
    }

    // 按键消费
    DWORD vk;
    while (g_keys.pop(vk)) {
        if (s_kb != Kb::None) continue; // 键盘模态期间忽略
        if (vk == VK_F6) {
            setPage(s_page == Page::None ? Page::Main : Page::None);
            vlog::line("menu %s", s_page == Page::None ? "closed" : "open");
            continue;
        }
        if (vk == VK_F7) { startSaveFlow(); continue; }
        if (vk == VK_F8) { // 字体循环调试
            s_font = (s_font + 1) % 8;
            toast("字体 = " + std::to_string(s_font), 0);
            continue;
        }
        if (vk == VK_F9) { // 编码切换调试
            s_enc = 1 - s_enc;
            toast(s_enc == 0 ? "编码 = UTF-8" : "编码 = GBK", 0);
            continue;
        }
        if (s_page != Page::None) handleKey(vk, s_page);
    }

    if (s_page != Page::None && s_kb == Kb::None && !s_busy)
        drawMenu();
}
