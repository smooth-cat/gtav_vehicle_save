#pragma once

// 简单日志：<游戏目录>/VehicleSave/vsave.log（追加模式，行缓冲即写）
// verbose 细粒度开关：保存/召唤等关键流程临时打开，避免 1Hz 同步刷屏
namespace vlog {

void init();                       // 确保目录存在并打开日志
void line(const char* fmt, ...);   // 带时间戳写一行（自动换行、flush）
void setVerbose(bool v);
bool verbose();

} // namespace vlog
