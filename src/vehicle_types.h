#pragma once
#include "snapshot.h"
#include <cmath>
#include <cstdint>
#include <algorithm>

// 载具类别（GET_VEHICLE_CLASS 值）
// 0 Compact, 1 Sedan, 2 SUV, 3 Coupe, 4 Muscle, 5 SportsClassic, 6 Sport, 7 Super,
// 8 Motorcycle, 9 Offroad, 10 Industrial, 11 Utility, 12 Van, 13 Cycle, 14 Boat,
// 15 Heli, 16 Plane, 17 Service, 18 Emergency, 19 Military, 20 Commercial, 21 Train, 22 OpenWheel

inline const char* vehicleClassName(int c) {
    switch (c) {
    case 0: return "紧凑型";
    case 1: return "轿车";
    case 2: return "SUV";
    case 3: return "轿跑";
    case 4: return "肌肉车";
    case 5: return "经典跑车";
    case 6: return "跑车";
    case 7: return "超跑";
    case 8: return "摩托";
    case 9: return "越野";
    case 10: return "工业";
    case 11: return "公用";
    case 12: return "面包车";
    case 13: return "自行车";
    case 14: return "船";
    case 15: return "直升机";
    case 16: return "飞机";
    case 17: return "服务";
    case 18: return "紧急";
    case 19: return "军用";
    case 20: return "商用";
    case 21: return "火车";
    case 22: return "方程式";
    default: return "未知";
    }
}

inline bool isClassBoat(int c) { return c == 14; }
inline bool isClassHeli(int c) { return c == 15; }
inline bool isClassPlane(int c) { return c == 16; }
inline bool isClassBike(int c) { return c == 8; }
inline bool isClassCycle(int c) { return c == 13; }
inline bool isClassTrain(int c) { return c == 21; }

// 召唤朝向：a = 玩家→落点的方位角（度，GTA 航向系：0=北，顺时针为正）
// 目标：驾驶位一侧朝向玩家，方便上车
inline float spawnHeadingForClass(int cls, float a) {
    float h = a;
    if (isClassBike(cls) || isClassCycle(cls) || isClassPlane(cls))
        h = a + 180.0f;          // 车头朝向玩家
    else
        h = a - 90.0f;           // 车辆左侧（驾驶位）朝向玩家
    float r = std::fmod(h, 360.0f);
    if (r < 0) r += 360.0f;
    return r;
}

// 落点半径：按类别放大的最小间距（米）
inline float spawnRadiusForClass(int cls, float sizeX, float sizeY) {
    float base = std::max(sizeX, sizeY);
    if (isClassHeli(cls)) return base * 0.6f + 4.0f;   // 主旋翼
    if (isClassPlane(cls)) return base * 0.6f + 6.0f;  // 翼展
    return base * 0.6f + 2.0f;
}

namespace vtypes {
constexpr uint32_t kDecoMagic = 0x5653;    // "VS"
inline int encodeDecorId(int entryId) {
    return (int)((kDecoMagic << 16) | (uint32_t)(entryId & 0xFFFF));
}
inline bool decodeDecorId(int v, int& entryId) {
    if ((uint32_t)v >> 16 != kDecoMagic) return false;
    entryId = (int)((uint32_t)v & 0xFFFF);
    return true;
}
} // namespace vtypes
