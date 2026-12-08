#pragma once
#include <string>
#include <array>
#include <map>
#include <cstdint>

// 载具快照：需要持久化/复现的全部配置（不含车况损伤）
// 字段与 plans/tech-design.md §3 的 json schema 对应
struct VehicleSnapshot {
    std::string modelName;          // 车型标签（显示兜底用）
    uint32_t modelHash = 0;
    std::string plate;              // 车牌文字
    int vehicleClass = -1;          // GET_VEHICLE_CLASS（汽车/摩托/船/飞机…）

    // 颜色
    int colorPrimary = 0, colorSecondary = 0;
    int pearlColor = 0, wheelColor = 0;
    int interiorColor = 0, dashboardColor = 0;
    float enveffScale = -1.0f;      // 涂装褪色强度，<0 表示跳过

    // 改装件
    int modKit = 0;
    std::map<int, int> mods;        // modType -> modIndex（含引擎/刹车等 Stat 级）
    std::map<int, int> modVariation;// modType -> variation
    std::map<int, bool> extras;     // extraId -> 是否开启

    // 轮子
    int wheelType = -1;
    bool customTires = false;
    bool bulletproofTires = false;  // 防爆胎
    int smokeR = 255, smokeG = 255, smokeB = 255;
    bool smokeEnabled = false;

    // 开关类
    std::array<bool, 4> neon = { false, false, false, false }; // 左/右/前/后
    int neonR = 255, neonG = 255, neonB = 255;
    bool xenon = false, turbo = false;
    int windowTint = -1;
    int livery = -1, livery2 = -1;

    bool operator==(const VehicleSnapshot& o) const {
        return modelHash == o.modelHash && plate == o.plate && vehicleClass == o.vehicleClass
            && colorPrimary == o.colorPrimary && colorSecondary == o.colorSecondary
            && pearlColor == o.pearlColor && wheelColor == o.wheelColor
            && interiorColor == o.interiorColor && dashboardColor == o.dashboardColor
            && enveffScale == o.enveffScale
            && modKit == o.modKit && mods == o.mods && modVariation == o.modVariation && extras == o.extras
            && wheelType == o.wheelType && customTires == o.customTires && bulletproofTires == o.bulletproofTires
            && smokeR == o.smokeR && smokeG == o.smokeG && smokeB == o.smokeB && smokeEnabled == o.smokeEnabled
            && neon == o.neon && neonR == o.neonR && neonG == o.neonG && neonB == o.neonB
            && xenon == o.xenon && turbo == o.turbo
            && windowTint == o.windowTint && livery == o.livery && livery2 == o.livery2;
    }
    bool operator!=(const VehicleSnapshot& o) const { return !(*this == o); }
};

// 载具类别显示名
const char* vehicleClassName(int vehicleClass);
// 召唤时的"驾驶位朝向玩家"目标航向（度）。a = 玩家指向落点的方位角
float spawnHeadingForClass(int vehicleClass, float anglePlayerToSpotDeg);
