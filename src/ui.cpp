#include "imgui.h"      // IMGUI_IMPL_API
#include <windows.h>
// 新版 imgui 的 win32 后端声明在 #if 0 块里，需要自行 extern（见 imgui_impl_win32.h 注释）
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

#include "ui.h"
#include "shared.h"
#include "util.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <cstring>
#include <deque>
#include <chrono>

static bool g_uiReady = false;
static char g_nameBuf[64] = {};        // 保存对话框 / 条目重命名共用
static char g_listNameBuf[64] = {};    // 列表重命名
static char g_newListBuf[64] = {};
static int g_pendingDeleteEntry = 0;   // 二次确认状态
static int g_pendingDeleteList = 0;

// 保存对话框本地状态（脚本侧通过 shared.saveDialogOpen 驱动）
static bool g_dlgOpen = false;
static std::string g_dlgDefault;

void uiInit(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context) {
    if (g_uiReady) return;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;

    // 中文字体（系统微软雅黑，缺失则回退默认字体）
    bool cjk = false;
    const char* candidates[] = {
        "C:\\Windows\\Fonts\\msyh.ttc",
        "C:\\Windows\\Fonts\\msyh.ttf",
        "C:\\Windows\\Fonts\\simhei.ttf",
    };
    for (const char* f : candidates) {
        if (GetFileAttributesA(f) != INVALID_FILE_ATTRIBUTES) {
            ImFontConfig cfg;
            cfg.OversampleH = 1;
            cfg.OversampleV = 1;
            if (io.Fonts->AddFontFromFileTTF(f, 17.0f, &cfg,
                io.Fonts->GetGlyphRangesChineseSimplifiedCommon())) { cjk = true; }
            break;
        }
    }
    if (!cjk) io.Fonts->AddFontDefault();

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(device, context);
    g_uiReady = true;
}

void uiShutdown() {
    if (!g_uiReady) return;
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    g_uiReady = false;
}

bool uiWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (!g_uiReady || !g_menuOpen.load(std::memory_order_relaxed)) return false;
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) return true;
    ImGuiIO& io = ImGui::GetIO();
    switch (msg) {
    case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
    case WM_CHAR: case WM_SYSCHAR:
        if (io.WantCaptureKeyboard || io.WantTextInput) return true;
        break;
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MOUSEWHEEL:
        if (io.WantCaptureMouse) return true;
        break;
    }
    return false;
}

static void pushCmd(CmdType t, int id = 0, const std::string& str = "") {
    Command c; c.type = t; c.id = id; c.str = str;
    g_cmds.push(std::move(c));
}

static void drawToasts() {
    std::deque<Toast> toasts;
    {
        std::lock_guard<std::mutex> lk(g_shared.mtx);
        toasts = g_shared.toasts;
    }
    if (toasts.empty()) return;
    ImGuiIO& io = ImGui::GetIO();
    float y = 20.0f;
    int i = 0;
    for (auto& t : toasts) {
        ImU32 bg = t.kind == 1 ? IM_COL32(20, 60, 20, 220)
            : t.kind == 2 ? IM_COL32(70, 55, 10, 220)
            : IM_COL32(30, 30, 30, 220);
        ImU32 fg = t.kind == 1 ? IM_COL32(140, 240, 140, 255)
            : t.kind == 2 ? IM_COL32(250, 210, 120, 255)
            : IM_COL32(230, 230, 230, 255);
        char title[32];
        snprintf(title, sizeof(title), "##toast%d", i++);
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 20.0f, y), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
        ImGui::Begin(title, nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoBackground);
        ImVec2 p0 = ImGui::GetWindowPos();
        ImVec2 sz = ImGui::GetWindowSize();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), bg, 4.0f);
        dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 4.0f), fg, t.text.c_str());
        ImGui::Dummy(ImVec2(0, 0)); // 保持窗口尺寸由文字决定
        ImGui::End();
        y += sz.y + 6.0f;
    }
}

static void drawSaveDialog() {
    bool wantOpen = false;
    {
        std::lock_guard<std::mutex> lk(g_shared.mtx);
        wantOpen = g_shared.saveDialogOpen;
        if (wantOpen) g_dlgDefault = g_shared.saveDefaultName;
    }

    if (wantOpen && !g_dlgOpen) {
        g_dlgOpen = true;
        strncpy_s(g_nameBuf, g_dlgDefault.c_str(), _TRUNCATE);
        ImGui::OpenPopup("保存载具");
    }

    if (!g_dlgOpen) return;

    if (!ImGui::IsPopupOpen("保存载具")) {
        // 用户用 Esc/导航键关掉了弹窗
        g_dlgOpen = false;
        pushCmd(CmdType::CancelSave);
        return;
    }

    if (ImGui::BeginPopupModal("保存载具", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("为当前载具命名：");
        bool enter = ImGui::InputText("##name", g_nameBuf, sizeof(g_nameBuf),
            ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Separator();
        ImGui::TextDisabled("已有条目（同名自动加序号）：");
        {
            std::lock_guard<std::mutex> lk(g_shared.mtx);
            ImGui::BeginChild("##exist", ImVec2(340, 150), true);
            for (auto& e : g_shared.entries)
                ImGui::BulletText("%s  %s", e.name.c_str(), e.plate.c_str());
            ImGui::EndChild();
        }
        bool save = false, cancel = false;
        if (ImGui::Button("保存")) save = true;
        ImGui::SameLine();
        if (ImGui::Button("取消")) cancel = true;
        if (enter) { save = true; cancel = false; }
        if (save) {
            std::string name = util::trim(g_nameBuf);
            if (!name.empty()) {
                pushCmd(CmdType::ConfirmSave, 0, name);
                g_dlgOpen = false;
                ImGui::CloseCurrentPopup();
            }
        } else if (cancel) {
            pushCmd(CmdType::CancelSave);
            g_dlgOpen = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    } else {
        g_dlgOpen = false;
    }
}

static void drawOverlayName() {
    std::string text;
    bool enabled;
    {
        std::lock_guard<std::mutex> lk(g_shared.mtx);
        enabled = g_shared.nameDisplayEnabled;
        text = g_shared.overlayText;
    }
    if (!enabled || text.empty()) return;

    // 小地图上方（左下区域），带阴影
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 pos(20.0f, io.DisplaySize.y * 0.74f);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddText(ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, 220), text.c_str());
    dl->AddText(pos, IM_COL32(255, 255, 255, 255), text.c_str());
}

void uiDraw() {
    if (!g_uiReady) return;

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    drawToasts();
    drawOverlayName();

    if (g_menuOpen.load(std::memory_order_relaxed)) {
        ImGui::SetNextWindowPos(ImVec2(40, 40), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(440, 500), ImGuiCond_FirstUseEver);
        ImGui::Begin("载具收藏", nullptr);
        ImGui::TextDisabled("F6 开关菜单 / F7 保存当前载具");
        ImGui::Separator();

        // 当前列表选择
        bool busy = false;
        {
            std::lock_guard<std::mutex> lk(g_shared.mtx);
            busy = g_shared.busy;
            int current = g_shared.activeListId;
            const char* preview = g_shared.activeListName.c_str();
            if (ImGui::BeginCombo("列表", preview)) {
                for (auto& l : g_shared.lists) {
                    bool sel = (l.id == current);
                    if (ImGui::Selectable(l.name.c_str(), sel) && !sel && !busy)
                        pushCmd(CmdType::SwitchList, l.id);
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
        }
        ImGui::Separator();

        // 条目列表
        {
            std::lock_guard<std::mutex> lk(g_shared.mtx);
            busy = busy || g_shared.busy;
            if (g_shared.entries.empty())
                ImGui::TextDisabled("当前列表为空。驾驶载具时按 F7 保存");
            ImGui::BeginChild("##entries", ImVec2(0, 0), true);
            for (auto& e : g_shared.entries) {
                ImGui::PushID(e.id);
                ImGui::Text("%s", e.name.c_str());
                ImGui::SameLine(190);
                ImGui::TextDisabled("%s", e.plate.c_str());
                if (ImGui::Button("召唤")) { if (!busy) pushCmd(CmdType::Summon, e.id); }
                ImGui::SameLine();
                if (ImGui::Button("改名")) {
                    strncpy_s(g_nameBuf, e.name.c_str(), _TRUNCATE);
                    ImGui::OpenPopup("改名");
                }
                if (ImGui::BeginPopup("改名")) {
                    ImGui::InputText("##rename", g_nameBuf, sizeof(g_nameBuf));
                    if (ImGui::Button("确定")) {
                        pushCmd(CmdType::RenameEntry, e.id, util::trim(g_nameBuf));
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("取消")) ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("删除")) g_pendingDeleteEntry = e.id;
                if (g_pendingDeleteEntry == e.id) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "确认删除?");
                    ImGui::SameLine();
                    if (ImGui::SmallButton("是")) { pushCmd(CmdType::DeleteEntry, e.id); g_pendingDeleteEntry = 0; }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("否")) g_pendingDeleteEntry = 0;
                }
                ImGui::PopID();
                ImGui::Separator();
            }
            ImGui::EndChild();
        }
        ImGui::End();

        // 设置/列表管理窗口
        ImGui::SetNextWindowPos(ImVec2(480, 40), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(360, 320), ImGuiCond_FirstUseEver);
        ImGui::Begin("设置");
        {
            std::lock_guard<std::mutex> lk(g_shared.mtx);
            if (ImGui::Checkbox("小地图显示载具名", &g_shared.nameDisplayEnabled))
                pushCmd(CmdType::ToggleNameDisplay, 0, g_shared.nameDisplayEnabled ? "1" : "0");
        }
        ImGui::Separator();
        ImGui::Text("列表管理");
        {
            std::lock_guard<std::mutex> lk(g_shared.mtx);
            for (auto& l : g_shared.lists) {
                ImGui::PushID(l.id);
                bool active = (l.id == g_shared.activeListId);
                ImGui::BulletText("%s%s", l.name.c_str(), active ? "  [当前]" : "");
                ImGui::SameLine();
                if (ImGui::SmallButton("当前") && !active) pushCmd(CmdType::SwitchList, l.id);
                ImGui::SameLine();
                if (ImGui::SmallButton("重命名")) {
                    strncpy_s(g_listNameBuf, l.name.c_str(), _TRUNCATE);
                    ImGui::OpenPopup("列表重命名");
                }
                if (ImGui::BeginPopup("列表重命名")) {
                    ImGui::InputText("##lrename", g_listNameBuf, sizeof(g_listNameBuf));
                    if (ImGui::Button("确定")) {
                        pushCmd(CmdType::RenameList, l.id, util::trim(g_listNameBuf));
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("取消")) ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("删除")) g_pendingDeleteList = l.id;
                if (g_pendingDeleteList == l.id) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "确认删除整个列表?");
                    ImGui::SameLine();
                    if (ImGui::SmallButton("是")) { pushCmd(CmdType::DeleteList, l.id); g_pendingDeleteList = 0; }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("否")) g_pendingDeleteList = 0;
                }
                ImGui::PopID();
            }
        }
        ImGui::InputText("新列表名称", g_newListBuf, sizeof(g_newListBuf));
        ImGui::SameLine();
        if (ImGui::SmallButton("新建列表")) {
            pushCmd(CmdType::NewList, 0, util::trim(g_newListBuf));
            g_newListBuf[0] = 0;
        }
        ImGui::End();
    }

    drawSaveDialog();

    ImGui::Render();
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}
