#pragma once

// 脚本线程全局对象（定义在 script_main.cpp）
struct VehicleStore;
struct VehicleService;

extern VehicleStore g_store;
extern VehicleService g_service;

void showToast(const std::string& text, int kind); // 日志 + HUD 通知
