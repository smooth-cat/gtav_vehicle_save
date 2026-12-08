#pragma once
#include <atomic>
#include <string>
#include <deque>
#include <mutex>
#include <vector>

// 跨线程共享：UI（Present 线程，仅渲染）与脚本线程（所有 native 调用/存储变更）
// UI 通过命令队列发请求，脚本线程执行后回写镜像

struct Toast { std::string text; float until; int kind; }; // kind: 0 info 1 ok 2 warn

struct EntryView { int id; std::string name; std::string model; std::string plate; int vehicleClass; };
struct ListView { int id; std::string name; };

enum class CmdType {
    SaveCurrent,      // 请求保存当前载具（弹出保存对话框）
    ConfirmSave,      // 用户在对话框点保存（str = 名称）
    CancelSave,
    Summon,           // id = entry id
    RenameEntry,      // id, str = 新名
    DeleteEntry,      // id
    NewList,          // str = 名称
    SwitchList,       // id
    RenameList,       // id, str
    DeleteList,       // id
    ToggleNameDisplay,// str = "0"/"1"
};

struct Command { CmdType type; int id = 0; std::string str; };

// 供 UI 渲染的共享镜像（脚本线程写，UI 线程读，均持锁）
struct SharedState {
    std::mutex mtx;
    std::deque<Toast> toasts;
    std::vector<EntryView> entries;
    std::vector<ListView> lists;
    int activeListId = 0;
    std::string activeListName;
    bool saveDialogOpen = false;
    std::string saveDefaultName;
    bool nameDisplayEnabled = true;
    bool busy = false;          // 脚本线程正在执行召唤等耗时操作
    std::string overlayText;    // 小地图上方载具名（脚本线程计算，空=不显示）
};

// 主菜单开关（键盘 handler 在主线程写，Present/脚本线程读）
extern std::atomic<bool> g_menuOpen;
// ImGui（DX11/DX12 后端）是否已初始化成功；脚本线程据此决定是否用 HUD 通知兜底
extern std::atomic<bool> g_dxReady;

struct CommandQueue {
    std::mutex mtx;
    std::deque<Command> cmds;
    void push(Command c) { std::lock_guard<std::mutex> g(mtx); cmds.push_back(std::move(c)); }
    bool pop(Command& out) {
        std::lock_guard<std::mutex> g(mtx);
        if (cmds.empty()) return false;
        out = std::move(cmds.front()); cmds.pop_front(); return true;
    }
};

extern SharedState g_shared;
extern CommandQueue g_cmds;
