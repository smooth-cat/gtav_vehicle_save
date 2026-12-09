#include "util.h"
#include "log.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h>
#include <fstream>
#include <sstream>
#include <chrono>
#include <ctime>
#include <codecvt>

#pragma comment(lib, "shlwapi.lib")

namespace util {

static std::wstring g_baseDir;

std::string baseDirUtf8() {
    static std::string cached;
    if (!cached.empty()) return cached;
    wchar_t path[MAX_PATH] = {};
    HMODULE mod = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        (LPCWSTR)&baseDirUtf8, &mod);
    GetModuleFileNameW(mod, path, MAX_PATH);
    std::wstring dir(path);
    size_t pos = dir.find_last_of(L'\\');
    if (pos != std::wstring::npos) dir = dir.substr(0, pos + 1);
    dir += L"VehicleSave";
    cached = wideToUtf8(dir);
    return cached;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::string utf8ToGame(const std::string& s) {
    // 游戏 HUD 文本用系统 ANSI 代码页（中文系统为 GBK/CP936）
    if (s.empty()) return {};
    std::wstring w = utf8ToWide(s);
    int n = WideCharToMultiByte(CP_ACP, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, 0);
    WideCharToMultiByte(CP_ACP, 0, w.data(), (int)w.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::string gameToUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), w.data(), n);
    return wideToUtf8(w);
}

std::string baseDir() { return baseDirUtf8(); }

std::string localAppDataDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n <= 0 || n >= MAX_PATH) return {};
    return wideToUtf8(buf);
}

bool readFile(const std::string& utf8Path, std::string& out) {
    std::ifstream f(utf8ToWide(utf8Path), std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool writeFileAtomic(const std::string& utf8Path, const std::string& data) {
    std::wstring wpath = utf8ToWide(utf8Path);
    std::wstring tmp = wpath + L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) {
            vlog::line("writeFileAtomic FAIL(step=tmp open) path=%s err=%lu",
                utf8Path.c_str(), (unsigned long)GetLastError());
            return false;
        }
        f.write(data.data(), (std::streamsize)data.size());
        f.flush();
        if (!f.good()) {
            vlog::line("writeFileAtomic FAIL(step=tmp write) path=%s", utf8Path.c_str());
            f.close();
            DeleteFileW(tmp.c_str());
            return false;
        }
    }
    if (!MoveFileExW(tmp.c_str(), wpath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        unsigned long err = GetLastError();
        // err=5(ACCESS_DENIED) 且 tmp 写入成功：多半是目标文件被其他程序占用（如编辑器正开着该文件）
        if (err == 5)
            vlog::line("writeFileAtomic FAIL(step=move) path=%s err=5 (目标可能被其他程序占用：请关闭正在查看此文件的编辑器/工具)",
                utf8Path.c_str());
        else
            vlog::line("writeFileAtomic FAIL(step=move) path=%s err=%lu", utf8Path.c_str(), err);
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

bool ensureDir(const std::string& utf8Path) {
    std::wstring w = utf8ToWide(utf8Path);
    DWORD attr = GetFileAttributesW(w.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return true;
    return CreateDirectoryW(w.c_str(), nullptr) != 0
        || GetLastError() == ERROR_ALREADY_EXISTS;
}

std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string nowTimestamp() {
    using namespace std::chrono;
    auto tp = system_clock::now();
    std::time_t t = system_clock::to_time_t(tp);
    std::tm tm{};
    localtime_s(&tm, &t);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
    return buf;
}

} // namespace util
