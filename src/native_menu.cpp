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
#include <cstdio>
#include <cmath>
#include <algorithm>

static VehicleStore* s_store = nullptr;
static VehicleService* s_svc = nullptr;

void menu::init(VehicleStore* store, VehicleService* svc) { s_store = store; s_svc = svc; }

// ---------- 页面 / Tab / 焦点区域 ----------
// 主界面是单页双 Tab（车辆 / 列表管理），键盘焦点按"区域"组织：
//   Tab 键循环区域：按钮区 → Tab 区 → 左栏(所有车辆) → 右栏(固定车辆)
//   ←→ 在按钮区/Tab 区内移动；↑↓ 在栏内移动；Enter 激活；Esc 关闭菜单
//   鼠标：全元素可点（悬停=置焦点+高亮，左键=激活，右键=关闭，滚轮=滚动所在栏）
enum class Page { None, Main, Actions };
enum class Tab { Vehicles = 0, Lists = 1 };
enum class Zone { Buttons = 0, Tabs, ColAll, ColFix, ColLists };

static Page s_page = Page::None;
static Tab s_tab = Tab::Vehicles;
static Zone s_zone = Zone::Buttons;
static int s_btnSel = 0;                 // 按钮区：0=保存当前载具 1=小地图显示开关
static int s_tabSel = 0;                 // Tab 区：0=车辆 1=列表管理
static int s_selAll = 0, s_offAll = 0;   // 左栏（所有车辆=仓库）
static int s_selFix = 0, s_offFix = 0;   // 右栏（固定车辆=装备栏）
static int s_fixDelHover = -1;           // 鼠标悬停的固定行 × 按钮（条目索引，-1=无）
static int s_selList = 0, s_offList = 0; // 列表管理栏
static int s_listDeleteConfirm = -1;

static int s_actionEntry = 0;            // 操作菜单对应条目
static bool s_actionFromFixed = false;   // 从固定栏进入（决定 固定/取消固定 文案与行为）
static int s_actionSel = 0;
static bool s_busy = false;              // 召唤执行中（阻塞脚本线程期间防重入）

// 屏幕键盘模态
enum class Kb { None, SaveName, NewList, RenameList, RenameEntry };
static Kb s_kb = Kb::None;
static int s_kbTarget = 0;
static Vehicle s_saveVeh = 0;            // 待命名保存的载具

bool menu::isOpen() { return s_page != Page::None; }

// ---------- toast ----------
static void toast(const std::string& text, int kind) {
    showToast(text, kind);
}

// ---------- F8 加钱（单机现金是 stat，按玩家模型选 SP0/1/2_TOTAL_CASH） ----------
// 主角模型哈希（ScriptHookV.NET PedHash 校验）：Michael/Franklin/Trevor
static constexpr Hash kPedMichael = 0x0D7114C9, kPedFranklin = 0x9B22DBAF, kPedTrevor = 0x9B810FA2;

static void hotkeyAddMoney(int amount) {
    Ped ped = nat::GET_PLAYER_PED(nat::PLAYER_ID());
    Hash model = nat::GET_ENTITY_MODEL(ped);
    const char* statName = "SP0_TOTAL_CASH";
    if (model == kPedFranklin) statName = "SP1_TOTAL_CASH";
    else if (model == kPedTrevor) statName = "SP2_TOTAL_CASH";
    else vlog::line("hotkeyAddMoney: unknown player model 0x%08x, fallback SP0", (unsigned)model);

    Hash stat = nat::GET_HASH_KEY(statName);
    int cur = 0;
    if (!nat::STAT_GET_INT(stat, &cur, -1)) { toast("加钱失败：STAT_GET_INT 不可用", 2); return; }
    if (!nat::STAT_SET_INT(stat, cur + amount, TRUE)) { toast("加钱失败：STAT_SET_INT 不可用", 2); return; }
    vlog::line("hotkeyAddMoney: %s +%d (%d -> %d)", statName, amount, cur, cur + amount);
    char buf[96];
    snprintf(buf, sizeof(buf), "已加 $%d（余额 $%d）", amount, cur + amount);
    toast(buf, 1);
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
            Vector3 p = nat::GET_ENTITY_COORDS(s_saveVeh, FALSE);
            s_store->setLastPos(id, p.x, p.y, p.z, true);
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
    int kind = 0;   // 含义随区域而变
    int id = 0;
    std::string sub; // 附加显示（如车牌）
};
enum { K_SAVE = 1, K_NAMEDISP = 2, K_ENTRY = 3, K_LISTSEL = 4, K_NEWLIST = 5,
       K_SUMMON = 6, K_PIN = 7, K_RENAME = 8, K_DELETE = 9, K_BACK = 10 };

// ---------- 布局（绘制与鼠标命中测试共用，杜绝两套坐标错位） ----------
struct Rect { float x, y, w, h; }; // 左上角坐标
static bool inRect(const Rect& r, float mx, float my) {
    return mx >= r.x && mx <= r.x + r.w && my >= r.y && my < r.y + r.h;
}

static const float kX = 0.085f, kY = 0.05f;   // 面板左上角
static const float kPad = 0.012f;             // 面板内边距
static const float kGap = 0.008f;             // 元素间距
static const float kPanelW = 0.36f;
static const float kTitleH = 0.038f, kBtnH = 0.042f, kTabH = 0.034f;
static const float kRowH = 0.032f, kHeadH = 0.032f, kFootH = 0.032f;
static const int kMaxRows = 8;                // 每栏可视行数（内容区固定高度，空槽位占位）
static const float kColW = (kPanelW - 2 * kPad - kGap) / 2;
static const float kTabW = 0.12f;
static const float kFixDelW = 0.024f;         // 固定行右侧 × 按钮（取消固定）

// 固定行 × 按钮矩形（与行同高居中的小方块，贴行右缘）
static Rect fixDelRect(const Rect& row) {
    float h = row.h * 0.72f;
    float w = row.h * 0.72f;
    return { row.x + row.w - w - row.h * 0.15f, row.y + (row.h - h) / 2, w, h };
}

// UTF-8 感知的截断（防长名撑爆 Tab/行）
static std::string utf8Clip(const std::string& s, size_t maxChars) {
    size_t i = 0, chars = 0;
    while (i < s.size() && chars < maxChars) {
        unsigned char c = (unsigned char)s[i];
        i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        chars++;
    }
    if (i < s.size()) return s.substr(0, i) + "..";
    return s;
}

// 文字显示宽度估算（x 方向，占屏宽比）：font 7 下 CJK ≈ 0.05×scale、ASCII ≈ 0.024×scale、空格 ≈ 0.012×scale
// 标定：标题"车辆保存器"5 个 CJK @scale0.36 实测 0.09（0.018/字 = 0.05×scale）
static float textWidth(const std::string& utf8, float scale) {
    float w = 0;
    for (size_t i = 0; i < utf8.size();) {
        unsigned char c = (unsigned char)utf8[i];
        int len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (len == 1) w += utf8[i] == ' ' ? 0.012f : 0.024f;
        else w += 0.05f;
        i += len;
    }
    return w * scale;
}

// 栏选中/滚动钳位（键盘移动、滚轮、内容变化共用）
static void clampCol(int& sel, int& off, int size) {
    if (size <= 0) { sel = 0; off = 0; return; }
    if (sel >= size) sel = size - 1;
    if (sel < 0) sel = 0;
    if (off > sel) off = sel;
    if (off + kMaxRows <= sel) off = sel - kMaxRows + 1;
    if (off < 0) off = 0;
}
static int fixedCount() { // 有效固定条目数（id 都经 readListFile 校验，这里兜底再查一次）
    int n = 0;
    for (int pid : s_store->pinnedIds()) if (s_store->findById(pid)) n++;
    return n;
}

// ---------- 主界面布局 ----------
struct MainLayout {
    Rect title, btn[2], tab[2], head[2];
    Rect colAll, colFix, listRows;   // 行区
    Rect foot;
    std::string btnLabel[2];         // 按钮文案（小地图按钮带开/关状态，宽度自适应用）
    int visAll = 0, visFix = 0, visList = 0;
    std::vector<Item> all, fixed, lists;
};

static void computeMainLayout(MainLayout& L) {
    // 幂等：同一 Layout 可能在一帧内被计算两次（鼠标命中 → 绘制前重算），必须先清空
    L.all.clear();
    L.fixed.clear();
    L.lists.clear();
    // 数据：所有车辆（含已固定标记）+ 固定车辆（槽位顺序）+ 列表 + 新建
    for (auto& e : s_store->entries()) {
        bool pin = s_store->isPinned(e.id);
        L.all.push_back({ e.name + (pin ? "  [固定]" : ""), K_ENTRY, e.id, e.snap.plate });
    }
    for (int pid : s_store->pinnedIds())
        if (const VehicleStore::Entry* e = s_store->findById(pid))
            L.fixed.push_back({ e->name, K_ENTRY, e->id, e->snap.plate });
    for (auto& l : s_store->lists())
        L.lists.push_back({ utf8Clip(l.name, 20) + (l.id == s_store->activeListId() ? "  [当前]" : ""),
                            K_LISTSEL, l.id });
    L.lists.push_back({ "[新建列表]", K_NEWLIST });

    clampCol(s_selAll, s_offAll, (int)L.all.size());
    clampCol(s_selFix, s_offFix, (int)L.fixed.size());
    clampCol(s_selList, s_offList, (int)L.lists.size());
    L.visAll = std::min(kMaxRows, (int)L.all.size() - s_offAll);
    L.visFix = std::min(kMaxRows, (int)L.fixed.size() - s_offFix);
    L.visList = std::min(kMaxRows, (int)L.lists.size() - s_offList);

    // 几何（左上角坐标系）
    float innerX = kX + kPad;
    float btnY = kY + kTitleH + kGap;
    float tabY = btnY + kBtnH + kGap;
    float rowY = tabY + kTabH + kGap + kHeadH; // 行区（含栏头）
    L.title = { kX, kY, kPanelW, kTitleH };
    // 按钮：宽度按内容自适应（文字宽估算 + 0.012 左右内边距），左对齐排布，不再各占半幅
    L.btnLabel[0] = "保存当前载具";
    L.btnLabel[1] = std::string("小地图显示载具名: ") + (s_store->nameDisplay() ? "开" : "关");
    {
        float bx = innerX;
        for (int i = 0; i < 2; i++) {
            float w = textWidth(L.btnLabel[i], 0.30f) + 0.024f;
            if (w < 0.08f) w = 0.08f;
            L.btn[i] = { bx, btnY, w, kBtnH };
            bx += w + kGap;
        }
    }
    L.tab[0] = { innerX, tabY, kTabW, kTabH };
    L.tab[1] = { innerX + kTabW, tabY, kTabW, kTabH };
    L.head[0] = { innerX, tabY + kTabH + kGap, kColW, kHeadH };
    L.head[1] = { innerX + kColW + kGap, tabY + kTabH + kGap, kColW, kHeadH };
    L.colAll = { innerX, rowY, kColW, L.visAll * kRowH };
    L.colFix = { innerX + kColW + kGap, rowY, kColW, L.visFix * kRowH };
    L.listRows = { innerX, rowY, kPanelW - 2 * kPad, L.visList * kRowH };
    float footY = rowY + kMaxRows * kRowH + kGap; // 内容区固定高度（与行数无关，防切 Tab 跳动）
    L.foot = { kX, footY, kPanelW, kFootH };
}

// ---------- 页面切换 ----------
static void setPage(Page p) {
    s_page = p;
    s_listDeleteConfirm = -1;
    if (p == Page::Actions) s_actionSel = 0;
}

static void switchTab(int idx) {
    s_tab = idx == 0 ? Tab::Vehicles : Tab::Lists;
    s_tabSel = idx;
    s_listDeleteConfirm = -1;
    s_zone = idx == 0 ? Zone::ColAll : Zone::ColLists; // 切 Tab 后焦点落到内容栏
}

static void openActions(int entryId, bool fromFixed) {
    s_actionEntry = entryId;
    s_actionFromFixed = fromFixed;
    setPage(Page::Actions);
}

// ---------- 固定栏快捷操作（左键召唤 / × 取消固定 / Ctrl+↑↓ 排序） ----------
static void summonEntry(int entryId) {
    if (s_busy) { toast("正在处理其他操作", 2); return; }
    s_busy = true;
    std::string err;
    bool ok = s_svc->summon(*s_store, entryId, err);
    s_busy = false;
    if (ok) {
        auto* e = s_store->findById(entryId);
        toast("已召唤：" + (e ? e->name : ""), 1);
    } else {
        toast(err.empty() ? "召唤失败" : err, 2);
    }
}

static void unpinEntry(int entryId) {
    if (s_store->unpin(entryId)) {
        toast("已取消固定", 1);
        clampCol(s_selFix, s_offFix, fixedCount());
    } else {
        toast("该载具不在固定栏", 2);
    }
}

// Ctrl+↑/↓：在固定栏内交换槽位，选中跟随条目移动
static bool ctrlHeld() { return (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0; }

static void moveFixedSel(int d) {
    MainLayout L;
    computeMainLayout(L);
    if (s_selFix < 0 || s_selFix >= (int)L.fixed.size()) return;
    int id = L.fixed[s_selFix].id;
    if (!s_store->movePinned(id, d)) return; // 已在顶/底
    s_selFix += d;
    clampCol(s_selFix, s_offFix, fixedCount());
}

// ---------- 操作菜单（EntryActions） ----------
struct ActionsLayout {
    Rect title, foot;
    Rect rows[5];
    int count = 0;
    std::vector<Item> items;
};

static void computeActionsLayout(ActionsLayout& L) {
    L.items.clear(); // 幂等（同帧可能计算两次）
    const VehicleStore::Entry* e = s_store->findById(s_actionEntry);
    L.items.clear();
    L.items.push_back({ "召唤到面前", K_SUMMON });
    L.items.push_back({ s_actionFromFixed ? "取消固定" : "固定到装备栏", K_PIN });
    L.items.push_back({ "重命名", K_RENAME });
    L.items.push_back({ "删除", K_DELETE });
    L.items.push_back({ "返回", K_BACK });
    L.count = (int)L.items.size();
    if (s_actionSel >= L.count) s_actionSel = L.count - 1;
    if (s_actionSel < 0) s_actionSel = 0;
    float w = 0.20f, titleH = 0.036f;
    L.title = { kX, kY, w, titleH };
    for (int i = 0; i < L.count; i++)
        L.rows[i] = { kX, kY + titleH + i * kRowH, w, kRowH };
    L.foot = { kX, kY + titleH + L.count * kRowH, w, kFootH };
}

static void activateAction(const Item& it) {
    switch (it.kind) {
    case K_SUMMON:
        summonEntry(s_actionEntry);
        setPage(Page::None); // 召唤后自动关闭界面（与固定栏召唤行为一致）
        break;
    case K_PIN:
        if (s_actionFromFixed) {
            if (s_store->unpin(s_actionEntry)) { toast("已取消固定", 1); setPage(Page::Main); }
            else toast("该载具不在固定栏", 2);
        } else {
            if (s_store->pin(s_actionEntry)) { toast("已固定", 1); setPage(Page::Main); }
            else toast("该载具已在固定栏", 0);
        }
        break;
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
    case K_BACK:
        setPage(Page::Main);
        break;
    }
}

// ---------- 激活主界面焦点元素 ----------
static void activateZone(MainLayout& L) {
    switch (s_zone) {
    case Zone::Buttons:
        if (s_btnSel == 0) startSaveFlow();
        else {
            s_store->setNameDisplay(!s_store->nameDisplay());
            toast(std::string("小地图显示已") + (s_store->nameDisplay() ? "开启" : "关闭"), 1);
        }
        break;
    case Zone::Tabs:
        switchTab(s_tabSel);
        break;
    case Zone::ColAll:
        if (s_selAll < (int)L.all.size()) openActions(L.all[s_selAll].id, false);
        break;
    case Zone::ColFix:
        if (s_selFix < (int)L.fixed.size()) {
            summonEntry(L.fixed[s_selFix].id);
            setPage(Page::None); // 召唤后自动关闭界面（与左键点击行为一致）
        }
        break;
    case Zone::ColLists:
        if (s_selList < (int)L.lists.size()) {
            Item& it = L.lists[s_selList];
            if (it.kind == K_NEWLIST) {
                startKb(Kb::NewList, "");
            } else if (s_store->switchList(it.id)) {
                s_svc->clearIdentity();
                toast("已切换到：" + s_store->activeListName(), 1);
            }
        }
        break;
    }
}

// ---------- 键盘 ----------
static void cycleZone() {
    Zone order[4];
    int n = 0;
    if (s_tab == Tab::Vehicles) {
        order[n++] = Zone::Buttons; order[n++] = Zone::Tabs;
        order[n++] = Zone::ColAll;  order[n++] = Zone::ColFix;
    } else {
        order[n++] = Zone::Buttons; order[n++] = Zone::Tabs; order[n++] = Zone::ColLists;
    }
    int cur = 0;
    for (int i = 0; i < n; i++) if (order[i] == s_zone) { cur = i; break; }
    s_zone = order[(cur + 1) % n];
}

static void moveSel(int d) {
    if (s_zone == Zone::ColAll) {
        int size = (int)s_store->entries().size();
        if (size <= 0) return;
        s_selAll += d;
        clampCol(s_selAll, s_offAll, size);
    } else if (s_zone == Zone::ColFix) {
        int size = fixedCount();
        if (size <= 0) return;
        s_selFix += d;
        clampCol(s_selFix, s_offFix, size);
    } else if (s_zone == Zone::ColLists) {
        int size = (int)s_store->lists().size() + 1; // + [新建列表]
        s_selList += d;
        clampCol(s_selList, s_offList, size);
        s_listDeleteConfirm = -1;
    }
}

static void moveHoriz(int d) {
    if (s_zone == Zone::Buttons) s_btnSel = 1 - s_btnSel;
    else if (s_zone == Zone::Tabs) s_tabSel = 1 - s_tabSel;
    else if (s_zone == Zone::ColAll && d > 0 && fixedCount() > 0) s_zone = Zone::ColFix;
    else if (s_zone == Zone::ColFix && d < 0) s_zone = Zone::ColAll;
}

static void handleKeyMain(DWORD vk) {
    switch (vk) {
    case VK_TAB:  cycleZone(); break;
    case VK_UP: case VK_NUMPAD8:
        if (s_zone == Zone::ColFix && ctrlHeld()) moveFixedSel(-1); else moveSel(-1);
        break;
    case VK_DOWN: case VK_NUMPAD2:
        if (s_zone == Zone::ColFix && ctrlHeld()) moveFixedSel(1); else moveSel(1);
        break;
    case VK_LEFT: case VK_NUMPAD4:  moveHoriz(-1); break;
    case VK_RIGHT: case VK_NUMPAD6: moveHoriz(1); break;
    case VK_DELETE: {
        if (s_zone != Zone::ColFix) break;
        MainLayout L;
        computeMainLayout(L);
        if (s_selFix >= 0 && s_selFix < (int)L.fixed.size())
            unpinEntry(L.fixed[s_selFix].id);
        break;
    }
    case VK_RETURN: case VK_NUMPAD5: {
        MainLayout L;
        computeMainLayout(L);
        activateZone(L);
        break;
    }
    case VK_BACK: case VK_ESCAPE:
        setPage(Page::None);
        break;
    default:
        // 列表管理栏专用键
        if (s_tab == Tab::Lists && s_zone == Zone::ColLists) {
            auto& ls = s_store->lists();
            if (vk == 'R') {
                if (s_selList < (int)ls.size())
                    startKb(Kb::RenameList, ls[s_selList].name, ls[s_selList].id);
            } else if (vk == 'D') {
                if (s_selList < (int)ls.size()) {
                    if (s_listDeleteConfirm == s_selList) {
                        if (s_store->deleteList(ls[s_selList].id)) {
                            s_svc->clearIdentity();
                            toast("列表已删除", 1);
                        } else toast("至少保留一个列表", 2);
                        s_listDeleteConfirm = -1;
                    } else {
                        s_listDeleteConfirm = s_selList;
                        toast("再按一次 D 确认删除", 2);
                    }
                }
            }
        }
        break;
    }
}

static void handleKeyActions(DWORD vk) {
    switch (vk) {
    case VK_UP: case VK_NUMPAD8:   s_actionSel--; break;
    case VK_DOWN: case VK_NUMPAD2: s_actionSel++; break;
    case VK_RETURN: case VK_NUMPAD5: {
        ActionsLayout L;
        computeActionsLayout(L);
        activateAction(L.items[s_actionSel]);
        break;
    }
    case VK_BACK: case VK_ESCAPE:
        setPage(Page::Main);
        break;
    default: break;
    }
}

// ---------- 绘制 ----------
// 实测：font 7 + UTF-8 直传可正确渲染中文（Enhanced/中文语言环境）
static void drawText(float x, float y, const std::string& utf8, float scale, int r, int g, int b, bool center = false) {
    nat::SET_TEXT_FONT(7);
    nat::SET_TEXT_SCALE(scale, scale);
    nat::SET_TEXT_COLOUR(r, g, b, 255);
    nat::SET_TEXT_OUTLINE();
    nat::SET_TEXT_CENTRE(center ? TRUE : FALSE);
    nat::BEGIN_TEXT_COMMAND_DISPLAY_TEXT("STRING");
    nat::ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(utf8.c_str());
    nat::END_TEXT_COMMAND_DISPLAY_TEXT(x, y, 0);
}

// 格内垂直居中的文本：font 7 字形高 ≈ 0.067×scale（由标题栏 0.038/scale0.36/偏移-0.012 恰好居中标定）
// hCenter=true 时同时水平居中，否则左对齐（x = 格左 + 0.004 内边距）
static void drawTextIn(const Rect& r, const std::string& utf8, float scale, int cr, int cg, int cb, bool hCenter = false) {
    float y = r.y + (r.h - 0.067f * scale) / 2;
    drawText(hCenter ? r.x + r.w / 2 : r.x + 0.004f, y, utf8, scale, cr, cg, cb, hCenter);
}

// 圆角矩形近似：竖切 N 条细带，带宽按圆弧内缩（rad≈0.006 ≈ 9px@1440p，两端各 3 级阶梯）
// 纯 DRAW_RECT 实现，不引入贴图流式加载（sprite 方案依赖纹理字典，Enhanced 上不可靠）
static void drawRoundedStack(const Rect& r, int cr, int cg, int cb, int ca, float rad) {
    const int N = 20;
    float bh = r.h / N;
    float cy = r.y + r.h / 2;
    float edge = r.h / 2 - rad; // 圆角起始线
    for (int i = 0; i < N; i++) {
        float by = r.y + i * bh;
        float ady = fabs(by + bh / 2 - cy);
        float inset = 0;
        if (ady > edge) {
            float dz = ady - edge;
            if (dz >= rad) inset = rad;
            else inset = rad - sqrtf(rad * rad - dz * dz);
        }
        float x = r.x + inset;
        float w = r.w - 2 * inset;
        if (w <= 0.0005f) continue;
        nat::DRAW_RECT(x + w / 2, by + bh / 2, w, bh, cr, cg, cb, ca, FALSE);
    }
}
// 圆角 + 描边：外层描边色堆叠 + 内收描边厚度的填充堆叠
static void drawRoundedBox(const Rect& r, int br, int bg, int bb, int fr, int fg, int fb) {
    const float rad = 0.006f, t = 0.0014f;
    drawRoundedStack(r, br, bg, bb, 235, rad);
    Rect inner = { r.x + t, r.y + t, r.w - 2 * t, r.h - 2 * t };
    drawRoundedStack(inner, fr, fg, fb, 225, std::max(0.0015f, rad - t));
}

// 外框 + 内填（两个矩形拼出描边单元格）
static void drawBox(const Rect& r, int br, int bg, int bb, int ba,
    int fr, int fg, int fb, int fa, float inset = 0.0013f) {
    nat::DRAW_RECT(r.x + r.w / 2, r.y + r.h / 2, r.w, r.h, br, bg, bb, ba, FALSE);
    nat::DRAW_RECT(r.x + r.w / 2, r.y + r.h / 2, r.w - 2 * inset, r.h - 2 * inset, fr, fg, fb, fa, FALSE);
}

enum class CellState { Normal, SelFocused, SelDim, Ghost };

static void drawCell(const Rect& r, CellState st) {
    switch (st) {
    case CellState::SelFocused: drawBox(r, 90, 160, 255, 235, 45, 105, 225, 150); break;
    case CellState::SelDim:     drawBox(r, 70, 110, 190, 200, 30, 70, 150, 70);   break;
    case CellState::Ghost:      drawBox(r, 55, 55, 55, 110, 12, 12, 12, 120);    break;
    default:                    drawBox(r, 110, 110, 110, 210, 16, 16, 16, 200); break;
    }
}

static void drawMain(MainLayout& L) {
    float panelH = (L.foot.y + L.foot.h) - kY;

    // 面板底 + 标题栏
    nat::DRAW_RECT(kX + kPanelW / 2, kY + panelH / 2, kPanelW, panelH, 10, 10, 10, 215, FALSE);
    nat::DRAW_RECT(kX + kPanelW / 2, kY + kTitleH / 2, kPanelW, kTitleH, 40, 90, 200, 235, FALSE);
    drawTextIn(L.title, "车辆保存器", 0.36f, 255, 255, 255, true);

    // 按钮区（圆角、内容自适应宽度）
    for (int i = 0; i < 2; i++) {
        bool f = s_zone == Zone::Buttons && s_btnSel == i;
        if (f) drawRoundedBox(L.btn[i], 70, 140, 255, 38, 80, 160);
        else   drawRoundedBox(L.btn[i], 185, 185, 185, 12, 12, 12);
        drawTextIn(L.btn[i], L.btnLabel[i], 0.30f,
            f ? 255 : 225, f ? 255 : 225, f ? 255 : 225, true);
    }

    // Tab 区
    for (int i = 0; i < 2; i++) {
        bool active = (int)s_tab == i;
        bool f = s_zone == Zone::Tabs && s_tabSel == i;
        std::string label = i == 0 ? utf8Clip(s_store->activeListName(), 8) : "列表管理";
        if (active) {
            nat::DRAW_RECT(L.tab[i].x + L.tab[i].w / 2, L.tab[i].y + L.tab[i].h / 2,
                L.tab[i].w, L.tab[i].h, 40, 90, 200, 235, FALSE);
            drawTextIn(L.tab[i], label, 0.28f, 255, 255, 255, true);
        } else {
            drawBox(L.tab[i], f ? 70 : 110, f ? 140 : 110, f ? 255 : 110, 225, 20, 20, 20, 205);
            drawTextIn(L.tab[i], label, 0.28f, 170, 170, 170, true);
        }
    }

    if (s_tab == Tab::Vehicles) {
        // 栏头
        for (int i = 0; i < 2; i++) {
            bool f = (i == 0 && s_zone == Zone::ColAll) || (i == 1 && s_zone == Zone::ColFix);
            drawBox(L.head[i], f ? 70 : 110, f ? 140 : 110, f ? 255 : 110, 225, 30, 30, 30, 230);
            drawTextIn(L.head[i], i == 0 ? "所有车辆" : "固定车辆", 0.30f, 235, 235, 235, true);
        }
        // 左栏行（所有车辆）
        if (L.all.empty()) {
            for (int i = 0; i < kMaxRows; i++)
                drawCell({ L.colAll.x, L.colAll.y + i * kRowH, kColW, kRowH }, CellState::Ghost);
            Rect first = { L.colAll.x, L.colAll.y, kColW, kRowH };
            drawTextIn(first, "（空）F7 保存当前载具", 0.27f, 150, 150, 150, true);
        } else {
            for (int i = 0; i < kMaxRows; i++) {
                int idx = s_offAll + i;
                Rect r = { L.colAll.x, L.colAll.y + i * kRowH, kColW, kRowH };
                if (idx >= (int)L.all.size()) { drawCell(r, CellState::Ghost); continue; }
                bool sel = idx == s_selAll;
                drawCell(r, sel ? (s_zone == Zone::ColAll ? CellState::SelFocused : CellState::SelDim)
                                : CellState::Normal);
                Item& it = L.all[idx];
                drawTextIn(r, it.text + (it.sub.empty() ? "" : "  " + it.sub), 0.30f, 235, 235, 235);
            }
        }
        // 右栏行（固定车辆）
        if (L.fixed.empty()) {
            for (int i = 0; i < kMaxRows; i++)
                drawCell({ L.colFix.x, L.colFix.y + i * kRowH, kColW, kRowH }, CellState::Ghost);
            Rect first = { L.colFix.x, L.colFix.y, kColW, kRowH };
            drawTextIn(first, "（空）在左栏选中车辆后固定", 0.27f, 150, 150, 150, true);
        } else {
            for (int i = 0; i < kMaxRows; i++) {
                int idx = s_offFix + i;
                Rect r = { L.colFix.x, L.colFix.y + i * kRowH, kColW, kRowH };
                if (idx >= (int)L.fixed.size()) { drawCell(r, CellState::Ghost); continue; }
                bool sel = idx == s_selFix;
                drawCell(r, sel ? (s_zone == Zone::ColFix ? CellState::SelFocused : CellState::SelDim)
                                : CellState::Normal);
                Item& it = L.fixed[idx];
                // 文字区收窄给 × 按钮让位
                Rect textR = { r.x, r.y, r.w - kFixDelW - 0.008f, r.h };
                drawTextIn(textR, it.text + (it.sub.empty() ? "" : "  " + it.sub), 0.30f, 235, 235, 235);
                // × = 取消固定（悬停高亮红）
                Rect del = fixDelRect(r);
                bool hov = s_fixDelHover == idx;
                if (hov)
                    nat::DRAW_RECT(del.x + del.w / 2, del.y + del.h / 2, del.w, del.h,
                        170, 45, 45, 235, FALSE);
                drawTextIn(del, "×", 0.30f, hov ? 255 : 195, hov ? 90 : 195, hov ? 80 : 195, true);
            }
        }
    } else {
        // 列表管理：单栏
        bool f = s_zone == Zone::ColLists;
        Rect head = { kX + kPad, L.head[0].y, kPanelW - 2 * kPad, kHeadH };
        drawBox(head, f ? 70 : 110, f ? 140 : 110, f ? 255 : 110, 225, 30, 30, 30, 230);
        drawTextIn(head, "列表", 0.30f, 235, 235, 235, true);
        for (int i = 0; i < kMaxRows; i++) {
            int idx = s_offList + i;
            Rect r = { head.x, head.y + kHeadH + i * kRowH, head.w, kRowH };
            if (idx >= (int)L.lists.size()) { drawCell(r, CellState::Ghost); continue; }
            bool sel = idx == s_selList;
            drawCell(r, sel ? (s_zone == Zone::ColLists ? CellState::SelFocused : CellState::SelDim)
                            : CellState::Normal);
            Item& it = L.lists[idx];
            drawTextIn(r, it.text, 0.30f, 235, 235, 235);
        }
    }

    // 页脚提示
    nat::DRAW_RECT(L.foot.x + L.foot.w / 2, L.foot.y + L.foot.h / 2, L.foot.w, L.foot.h, 18, 18, 18, 225, FALSE);
    const char* hint = s_tab == Tab::Vehicles
        ? "Tab=切区域 ↑↓=选行 Ctrl+↑↓=固定栏排序 左键=召唤 ×=取消固定 右键=关闭"
        : "Tab=切区域 Enter=切换列表 R=重命名 D×2=删除 右键=关闭";
    drawTextIn(L.foot, hint, 0.24f, 180, 180, 180, true);

    // 鼠标支持：本帧显示原生光标（前端层，绘制在 HUD 菜单之上）
    nat::SET_MOUSE_CURSOR_THIS_FRAME();
}

static void drawActions(ActionsLayout& L) {
    float panelH = (L.foot.y + L.foot.h) - kY;
    nat::DRAW_RECT(kX + 0.10f, kY + panelH / 2, 0.20f, panelH, 10, 10, 10, 215, FALSE);
    const VehicleStore::Entry* e = s_store->findById(s_actionEntry);
    nat::DRAW_RECT(L.title.x + L.title.w / 2, L.title.y + L.title.h / 2, L.title.w, L.title.h,
        40, 90, 200, 235, FALSE);
    drawTextIn(L.title, e ? utf8Clip(e->name, 10) : "(已删除)", 0.30f, 255, 255, 255, true);
    for (int i = 0; i < L.count; i++) {
        bool sel = i == s_actionSel;
        drawCell(L.rows[i], sel ? CellState::SelFocused : CellState::Normal);
        drawTextIn(L.rows[i], L.items[i].text, 0.30f, 235, 235, 235);
    }
    nat::DRAW_RECT(L.foot.x + L.foot.w / 2, L.foot.y + L.foot.h / 2, L.foot.w, L.foot.h, 18, 18, 18, 225, FALSE);
    drawTextIn(L.foot, "Enter=选择 Esc=返回", 0.24f, 180, 180, 180, true);
    nat::SET_MOUSE_CURSOR_THIS_FRAME();
}

// ---------- 鼠标 ----------
static void wheelCol(int& sel, int& off, int size, bool up) {
    if (size <= 0) return;
    int maxOff = size > kMaxRows ? size - kMaxRows : 0;
    if (up && off > 0) off--;
    if (!up && off < maxOff) off++;
    if (sel < off) sel = off;
    if (sel > off + kMaxRows - 1) sel = off + kMaxRows - 1;
    if (sel > size - 1) sel = size - 1;
}

static void updateMouseMain(MainLayout& L) {
    float mx = nat::GET_CONTROL_NORMAL(0, 239);
    float my = nat::GET_CONTROL_NORMAL(0, 240);

    bool overElement = false;
    bool overAll = false, overFix = false, overList = false;
    s_fixDelHover = -1;

    for (int i = 0; i < 2; i++)
        if (inRect(L.btn[i], mx, my)) { s_zone = Zone::Buttons; s_btnSel = i; overElement = true; }
    for (int i = 0; i < 2; i++)
        if (inRect(L.tab[i], mx, my)) { s_zone = Zone::Tabs; s_tabSel = i; overElement = true; }

    if (s_tab == Tab::Vehicles && inRect(L.colAll, mx, my) && !L.all.empty()) {
        overElement = overAll = true;
        int idx = s_offAll + (int)((my - L.colAll.y) / kRowH);
        if (idx >= (int)L.all.size()) idx = (int)L.all.size() - 1;
        if (s_zone != Zone::ColAll || s_selAll != idx) { s_zone = Zone::ColAll; s_selAll = idx; }
    }
    if (s_tab == Tab::Vehicles && inRect(L.colFix, mx, my) && !L.fixed.empty()) {
        overElement = overFix = true;
        int idx = s_offFix + (int)((my - L.colFix.y) / kRowH);
        if (idx >= (int)L.fixed.size()) idx = (int)L.fixed.size() - 1;
        if (s_zone != Zone::ColFix || s_selFix != idx) { s_zone = Zone::ColFix; s_selFix = idx; }
        Rect row = { L.colFix.x, L.colFix.y + (idx - s_offFix) * kRowH, kColW, kRowH };
        if (inRect(fixDelRect(row), mx, my)) s_fixDelHover = idx;
    }
    if (s_tab == Tab::Lists && inRect(L.listRows, mx, my) && !L.lists.empty()) {
        overElement = overList = true;
        int idx = s_offList + (int)((my - L.listRows.y) / kRowH);
        if (idx >= (int)L.lists.size()) idx = (int)L.lists.size() - 1;
        if (s_zone != Zone::ColLists || s_selList != idx) {
            s_zone = Zone::ColLists;
            s_selList = idx;
            s_listDeleteConfirm = -1;
        }
    }

    // 滚轮：滚动光标所在的栏
    if (overAll) {
        if (nat::IS_DISABLED_CONTROL_JUST_PRESSED(0, 241)) wheelCol(s_selAll, s_offAll, (int)L.all.size(), true);
        else if (nat::IS_DISABLED_CONTROL_JUST_PRESSED(0, 242)) wheelCol(s_selAll, s_offAll, (int)L.all.size(), false);
    } else if (overFix) {
        if (nat::IS_DISABLED_CONTROL_JUST_PRESSED(0, 241)) wheelCol(s_selFix, s_offFix, (int)L.fixed.size(), true);
        else if (nat::IS_DISABLED_CONTROL_JUST_PRESSED(0, 242)) wheelCol(s_selFix, s_offFix, (int)L.fixed.size(), false);
    } else if (overList) {
        if (nat::IS_DISABLED_CONTROL_JUST_PRESSED(0, 241)) wheelCol(s_selList, s_offList, (int)L.lists.size(), true);
        else if (nat::IS_DISABLED_CONTROL_JUST_PRESSED(0, 242)) wheelCol(s_selList, s_offList, (int)L.lists.size(), false);
    }

    // 左键 = 激活悬停元素（面板外/无元素处忽略）
    // 固定栏分流：× 按钮 = 取消固定，行主体 = 直接召唤
    if (nat::IS_DISABLED_CONTROL_JUST_PRESSED(0, 237)) {
        if (s_fixDelHover >= 0) {
            int id = L.fixed[s_fixDelHover].id;
            s_fixDelHover = -1;
            unpinEntry(id);
            return;
        }
        if (overFix) {
            int id = L.fixed[s_selFix].id;
            s_fixDelHover = -1;
            summonEntry(id);
            setPage(Page::None); // 左键召唤后自动关闭界面（× 取消固定不关闭）
            return;
        }
        if (overElement) activateZone(L);
        return;
    }
    // 右键 = 关闭菜单
    if (nat::IS_DISABLED_CONTROL_JUST_PRESSED(0, 238)) setPage(Page::None);
}

static void updateMouseActions(ActionsLayout& L) {
    float mx = nat::GET_CONTROL_NORMAL(0, 239);
    float my = nat::GET_CONTROL_NORMAL(0, 240);
    bool overElement = false;
    for (int i = 0; i < L.count; i++)
        if (inRect(L.rows[i], mx, my)) { s_actionSel = i; overElement = true; }
    if (nat::IS_DISABLED_CONTROL_JUST_PRESSED(0, 237)) {
        if (overElement) activateAction(L.items[s_actionSel]);
        return;
    }
    if (nat::IS_DISABLED_CONTROL_JUST_PRESSED(0, 238)) setPage(Page::Main);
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
            if (s_page == Page::None) {
                setPage(Page::Main);
                // 打开界面时固定栏有数据 → 焦点直接落在固定栏第一项
                if (fixedCount() > 0) {
                    s_zone = Zone::ColFix;
                    s_selFix = 0;
                    clampCol(s_selFix, s_offFix, fixedCount());
                }
            } else {
                setPage(Page::None);
            }
            vlog::line("menu %s", s_page == Page::None ? "closed" : "open");
            continue;
        }
        if (vk == VK_F7) { startSaveFlow(); continue; }
        if (vk == VK_F8) { hotkeyAddMoney(50000); continue; }
        if (s_page == Page::Main) handleKeyMain(vk);
        else if (s_page == Page::Actions) handleKeyActions(vk);
    }

    if (s_page == Page::Main && s_kb == Kb::None && !s_busy) {
        MainLayout L;
        computeMainLayout(L);
        updateMouseMain(L);
        computeMainLayout(L); // 鼠标可能改了滚动/选中，重算可视数后再绘制
        drawMain(L);
    } else if (s_page == Page::Actions && s_kb == Kb::None && !s_busy) {
        ActionsLayout L;
        computeActionsLayout(L);
        updateMouseActions(L);
        computeActionsLayout(L);
        drawActions(L);
    }
}
