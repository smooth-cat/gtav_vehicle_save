#include "log.h"
#include "util.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <string>

namespace vlog {

static FILE* g_file = nullptr;
static bool g_verbose = false;

static void ensureOpen() {
    if (g_file) return;
    std::string dir = util::baseDir();
    util::ensureDir(dir);
    std::string path = dir + "\\vsave.log";
    g_file = _wfopen(util::utf8ToWide(path).c_str(), L"ab");
    if (!g_file) return;
    if (ftell(g_file) == 0) fwrite("\xEF\xBB\xBF", 1, 3, g_file); // UTF-8 BOM
}

void init() {
    ensureOpen();
    line("---------- VehicleSave log start ----------");
}

void line(const char* fmt, ...) {
    ensureOpen();
    if (!g_file) return;

    char msg[1024];
    va_list args;
    va_start(args, fmt);
    _vsnprintf_s(msg, sizeof(msg), _TRUNCATE, fmt, args);
    va_end(args);

    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(g_file, "[%02d:%02d:%02d.%03d] %s\n",
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, msg);
    fflush(g_file);
}

void setVerbose(bool v) { g_verbose = v; }
bool verbose() { return g_verbose; }

} // namespace vlog
