#pragma once
#include <string>
#include <vector>

namespace util {
// mod 数据目录：<asi 所在目录>/VehicleSave
std::string baseDir();
std::string localAppDataDir();     // %LOCALAPPDATA%（写盘兜底目录用）
std::wstring utf8ToWide(const std::string& s);
std::string wideToUtf8(const std::wstring& w);
std::string utf8ToGame(const std::string& s); // UTF-8 → 系统 ANSI 代码页（游戏文本用）
std::string gameToUtf8(const std::string& s); // 系统 ANSI 代码页 → UTF-8（屏幕键盘结果用）
bool readFile(const std::string& utf8Path, std::string& out);
bool writeFileAtomic(const std::string& utf8Path, const std::string& data); // .tmp + MoveFileEx
bool ensureDir(const std::string& utf8Path);
std::string trim(const std::string& s);
std::string nowTimestamp();
}
