#pragma once
#include "natives.h"  // ScriptHookV SDK 类型（Vehicle/Ped/Hash）
#include "snapshot.h"
#include "vehicle_store.h"
#include <unordered_map>
#include <string>

// 核心业务：快照采集/应用、会话内唯一性识别、召唤、改车同步
// 所有方法只能在 ScriptHookV 脚本线程调用（内部走 natives）
class VehicleService {
public:
    void init();                      // DECOR 注册（脚本启动时一次性）

    // 快照
    static bool capture(Vehicle veh, VehicleSnapshot& out);
    static void apply(Vehicle veh, const VehicleSnapshot& snap);

    // 会话内识别：entityMap → Decorator → store 查证
    int identify(Vehicle veh) const;
    void bind(Vehicle veh, int entryId);
    void ensureBound(Vehicle veh, int entryId); // Decor 已在，仅补映射（不重写 Decor）
    void clearIdentity();             // 切换列表时清空映射（保留 Decor）
    void cleanupDead();               // 清理已销毁实体的映射

    // 召唤。成功返回 true，失败填充 err
    bool summon(VehicleStore& store, int entryId, std::string& err);

    // 记录车辆最后已知位置（内存；flush=true 时落盘）
    void updateLastSeen(VehicleStore& store, Vehicle veh, int entryId, bool flush);

    // 定向查找并移除旧载具（Decor 匹配或车牌匹配才删）：
    // 围绕"最后已知位置"和玩家位置、逐级扩大半径用 GET_CLOSEST_VEHICLE 搜索
    // 返回 true = 找到并已删除；false = 没找到
    bool findAndRemoveOld(VehicleStore& store, int entryId);

    // 改车王同步轮询：在驾驶已识别载具时调用，有差异则更新存储并写盘
    // 返回 true 表示发生了同步写盘
    bool syncIfChanged(VehicleStore& store, Vehicle veh, int entryId);

private:
    std::unordered_map<int, int> m_entityToEntry; // vehicle handle -> entryId
    std::unordered_map<int, int> m_entryToEntity; // entryId -> vehicle handle
};

extern VehicleService g_service;

// 便捷查询（其他模块复用）
Vehicle currentPlayerVehicle();
Ped currentPlayerPed();
std::string modelDisplayName(Hash modelHash);
