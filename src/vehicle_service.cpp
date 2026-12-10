#include "vehicle_service.h"
#include "vehicle_types.h"
#include "natives.h"
#include "globals.h"
#include "log.h"

#include <cmath>
#include <algorithm>

// SEH 保护的原生调用（无 C++ 对象，允许 __try）
// Enhanced 上个别实体 native 可能触发访问违规；捕获后跳过并记日志，避免整局崩溃
static BOOL sehIsMissionEntity(Entity e, BOOL* ok) {
    __try {
        *ok = TRUE;
        return nat::IS_ENTITY_A_MISSION_ENTITY(e);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *ok = FALSE;
        return FALSE;
    }
}
static BOOL sehSetMissionEntity(Entity e, BOOL* ok) {
    __try {
        nat::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
        *ok = TRUE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *ok = FALSE;
    }
    return FALSE;
}
static void sehDeleteVehicle(Vehicle* veh, BOOL* ok) {
    __try {
        nat::DELETE_VEHICLE(veh);
        *ok = TRUE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *ok = FALSE;
    }
}

static const char* kDecorName = "vsave_id";
static const int kDecorType = 2; // int

// ---------- helpers ----------

// verbose 模式下逐字段打印两份快照的差异（诊断 apply/capture 非幂等、同步异常）
static void logDiff(const char* tag, const VehicleSnapshot& a, const VehicleSnapshot& b) {
    if (!vlog::verbose()) return;
    if (a.modelHash != b.modelHash)
        vlog::line("diff[%s] modelHash %08llx -> %08llx", tag,
            (unsigned long long)a.modelHash, (unsigned long long)b.modelHash);
    if (a.plate != b.plate)
        vlog::line("diff[%s] plate '%s' -> '%s'", tag, a.plate.c_str(), b.plate.c_str());
    if (a.vehicleClass != b.vehicleClass)
        vlog::line("diff[%s] class %d -> %d", tag, a.vehicleClass, b.vehicleClass);
    if (a.colorPrimary != b.colorPrimary)
        vlog::line("diff[%s] colorPrimary %d -> %d", tag, a.colorPrimary, b.colorPrimary);
    if (a.colorSecondary != b.colorSecondary)
        vlog::line("diff[%s] colorSecondary %d -> %d", tag, a.colorSecondary, b.colorSecondary);
    if (a.pearlColor != b.pearlColor)
        vlog::line("diff[%s] pearl %d -> %d", tag, a.pearlColor, b.pearlColor);
    if (a.wheelColor != b.wheelColor)
        vlog::line("diff[%s] wheelColor %d -> %d", tag, a.wheelColor, b.wheelColor);
    if (a.interiorColor != b.interiorColor)
        vlog::line("diff[%s] interior %d -> %d", tag, a.interiorColor, b.interiorColor);
    if (a.dashboardColor != b.dashboardColor)
        vlog::line("diff[%s] dashboard %d -> %d", tag, a.dashboardColor, b.dashboardColor);
    if (a.enveffScale != b.enveffScale)
        vlog::line("diff[%s] enveff %.6f -> %.6f", tag, a.enveffScale, b.enveffScale);
    {
        std::map<int, int> au = a.mods, bu = b.mods;
        for (auto& kv : au) bu[kv.first];
        for (auto& kv : bu) au[kv.first];
        for (auto& kv : au)
            if (au[kv.first] != bu[kv.first])
                vlog::line("diff[%s] mods[%d] %d -> %d", tag, kv.first, au[kv.first], bu[kv.first]);
    }
    {
        std::map<int, int> au = a.modVariation, bu = b.modVariation;
        for (auto& kv : au) bu[kv.first];
        for (auto& kv : bu) au[kv.first];
        for (auto& kv : au)
            if (au[kv.first] != bu[kv.first])
                vlog::line("diff[%s] modVariation[%d] %d -> %d", tag, kv.first,
                    au[kv.first], bu[kv.first]);
    }
    {
        std::map<int, bool> au = a.extras, bu = b.extras;
        for (auto& kv : au) bu[kv.first];
        for (auto& kv : bu) au[kv.first];
        for (auto& kv : au)
            if (au[kv.first] != bu[kv.first])
                vlog::line("diff[%s] extras[%d] %d -> %d", tag, kv.first,
                    (int)au[kv.first], (int)bu[kv.first]);
    }
    if (a.wheelType != b.wheelType)
        vlog::line("diff[%s] wheelType %d -> %d", tag, a.wheelType, b.wheelType);
    if (a.customTires != b.customTires)
        vlog::line("diff[%s] customTires %d -> %d", tag, (int)a.customTires, (int)b.customTires);
    if (a.bulletproofTires != b.bulletproofTires)
        vlog::line("diff[%s] bulletproof %d -> %d", tag, (int)a.bulletproofTires, (int)b.bulletproofTires);
    if (a.driftTires != b.driftTires)
        vlog::line("diff[%s] driftTires %d -> %d", tag, (int)a.driftTires, (int)b.driftTires);
    if (a.smokeR != b.smokeR || a.smokeG != b.smokeG || a.smokeB != b.smokeB)
        vlog::line("diff[%s] smokeColor (%d,%d,%d) -> (%d,%d,%d)", tag,
            a.smokeR, a.smokeG, a.smokeB, b.smokeR, b.smokeG, b.smokeB);
    if (a.smokeEnabled != b.smokeEnabled)
        vlog::line("diff[%s] smokeEnabled %d -> %d", tag, (int)a.smokeEnabled, (int)b.smokeEnabled);
    for (int i = 0; i < 4; i++)
        if (a.neon[i] != b.neon[i])
            vlog::line("diff[%s] neon[%d] %d -> %d", tag, i, (int)a.neon[i], (int)b.neon[i]);
    if (a.neonR != b.neonR || a.neonG != b.neonG || a.neonB != b.neonB)
        vlog::line("diff[%s] neonColor (%d,%d,%d) -> (%d,%d,%d)", tag,
            a.neonR, a.neonG, a.neonB, b.neonR, b.neonG, b.neonB);
    if (a.xenon != b.xenon)
        vlog::line("diff[%s] xenon %d -> %d", tag, (int)a.xenon, (int)b.xenon);
    if (a.xenonColor != b.xenonColor)
        vlog::line("diff[%s] xenonColor %d -> %d", tag, a.xenonColor, b.xenonColor);
    if (a.turbo != b.turbo)
        vlog::line("diff[%s] turbo %d -> %d", tag, (int)a.turbo, (int)b.turbo);
    if (a.windowTint != b.windowTint)
        vlog::line("diff[%s] windowTint %d -> %d", tag, a.windowTint, b.windowTint);
    if (a.livery != b.livery)
        vlog::line("diff[%s] livery %d -> %d", tag, a.livery, b.livery);
    if (a.livery2 != b.livery2)
        vlog::line("diff[%s] livery2 %d -> %d", tag, a.livery2, b.livery2);
    if (a.plateIndex != b.plateIndex)
        vlog::line("diff[%s] plateIndex %d -> %d", tag, a.plateIndex, b.plateIndex);
    if (a.roofState != b.roofState)
        vlog::line("diff[%s] roofState %d -> %d", tag, a.roofState, b.roofState);
}

Vehicle currentPlayerVehicle() {
    Ped ped = nat::GET_PLAYER_PED(nat::PLAYER_ID());
    if (!ped || !nat::DOES_ENTITY_EXIST(ped)) return 0;
    if (!nat::IS_PED_IN_ANY_VEHICLE(ped, false)) return 0;
    Vehicle v = nat::GET_VEHICLE_PED_IS_IN(ped, false);
    if (v && nat::DOES_ENTITY_EXIST(v)) return v;
    return 0;
}

Ped currentPlayerPed() {
    Ped ped = nat::GET_PLAYER_PED(nat::PLAYER_ID());
    if (ped && nat::DOES_ENTITY_EXIST(ped)) return ped;
    return 0;
}

std::string modelDisplayName(Hash modelHash) {
    const char* label = nat::GET_DISPLAY_NAME_FROM_VEHICLE_MODEL(modelHash);
    if (!label || !label[0]) return {};
    std::string l = label;
    if (l == "CARNOTFOUND") return {};
    const char* disp = nat::GET_FILENAME_FOR_AUDIO_CONVERSATION(l.c_str());
    return (disp && disp[0]) ? std::string(disp) : l;
}

// ---------- init ----------

void VehicleService::init() {
    if (!nat::DECOR_IS_REGISTERED_AS_TYPE(kDecorName, kDecorType))
        nat::DECOR_REGISTER(kDecorName, kDecorType);
}

// ---------- identity ----------

int VehicleService::identify(Vehicle veh) const {
    if (!veh || !nat::DOES_ENTITY_EXIST(veh)) return 0;
    auto it = m_entityToEntry.find((int)veh);
    if (it != m_entityToEntry.end()) return it->second;
    if (nat::DECOR_EXIST_ON(veh, kDecorName)) {
        int raw = nat::DECOR_GET_INT(veh, kDecorName);
        int id = 0;
        if (vtypes::decodeDecorId(raw, id)) return id;
    }
    return 0;
}

void VehicleService::bind(Vehicle veh, int entryId) {
    m_entityToEntry[(int)veh] = entryId;
    m_entryToEntity[entryId] = (int)veh;
    nat::DECOR_SET_INT(veh, kDecorName, vtypes::encodeDecorId(entryId));
}

void VehicleService::ensureBound(Vehicle veh, int entryId) {
    m_entityToEntry[(int)veh] = entryId;
    m_entryToEntity[entryId] = (int)veh; // Decor 已存在，无需重写
}

void VehicleService::clearIdentity() {
    m_entityToEntry.clear();
    m_entryToEntity.clear();
    m_pending.valid = false;
    m_deferred.clear();
}

void VehicleService::cleanupDead() {
    for (auto it = m_entityToEntry.begin(); it != m_entityToEntry.end();) {
        if (!nat::DOES_ENTITY_EXIST((Entity)it->first)) {
            m_entryToEntity.erase(it->second);
            it = m_entityToEntry.erase(it);
        } else {
            ++it;
        }
    }
}

// ---------- capture ----------

bool VehicleService::capture(Vehicle veh, VehicleSnapshot& out) {
    if (!veh || !nat::DOES_ENTITY_EXIST(veh)) return false;
    bool vb = vlog::verbose();
    if (vb) vlog::line("capture [1/7] entity ok veh=%d", (int)veh);

    Hash model = nat::GET_ENTITY_MODEL(veh);
    out.modelHash = model;
    out.vehicleClass = nat::GET_VEHICLE_CLASS(veh);
    {
        const char* p = nat::GET_VEHICLE_NUMBER_PLATE_TEXT(veh);
        out.plate = p ? p : "";
    }
    out.modelName = modelDisplayName(model);
    if (vb) vlog::line("capture [2/7] model=%08llx class=%d plate=%s name=%s",
        (unsigned long long)model, out.vehicleClass, out.plate.c_str(), out.modelName.c_str());

    int a = 0, b = 0;
    nat::GET_VEHICLE_COLOURS(veh, &a, &b);
    out.colorPrimary = a; out.colorSecondary = b;
    nat::GET_VEHICLE_EXTRA_COLOURS(veh, &a, &b);
    out.pearlColor = a; out.wheelColor = b;
    nat::GET_VEHICLE_EXTRA_COLOUR_5(veh, &out.interiorColor);
    nat::GET_VEHICLE_EXTRA_COLOUR_6(veh, &out.dashboardColor);
    out.enveffScale = nat::GET_VEHICLE_ENVEFF_SCALE(veh);
    if (vb) vlog::line("capture [3/7] colors prim=%d sec=%d pearl=%d wheel=%d int=%d dash=%d enveff=%.2f",
        out.colorPrimary, out.colorSecondary, out.pearlColor, out.wheelColor,
        out.interiorColor, out.dashboardColor, out.enveffScale);

    // modkit 不再采集：GET_VEHICLE_MOD_KIT 返回全局 kit id（如 95/104），
    // SET_VEHICLE_MOD_KIT 只接受每车序号 0，该值无法持久化复现（见 apply 注释）
    for (int t = 0; t <= 49; t++) {
        int count = nat::GET_NUM_VEHICLE_MODS(veh, t);
        if (count <= 0) continue;
        int idx = nat::GET_VEHICLE_MOD(veh, t);
        if (idx >= 0) out.mods[t] = idx;
        if (t == 23 || t == 24) { // 轮毂/后轮 variation
            if (nat::GET_VEHICLE_MOD_VARIATION(veh, t)) out.modVariation[t] = 1;
        }
        if (t == 23) out.customTires = nat::GET_VEHICLE_MOD_VARIATION(veh, t) != 0; // 轮胎 variation 标志即"自定义胎纹"
    }
    if (vb) vlog::line("capture [4/7] mods=%d", (int)out.mods.size());

    for (int i = 0; i <= 15; i++) {
        if (nat::DOES_EXTRA_EXIST(veh, i))
            out.extras[i] = nat::IS_VEHICLE_EXTRA_TURNED_ON(veh, i) != 0;
    }
    if (vb) vlog::line("capture [5/7] extras=%d", (int)out.extras.size());

    out.wheelType = nat::GET_VEHICLE_WHEEL_TYPE(veh);
    out.bulletproofTires = !nat::GET_VEHICLE_TYRES_CAN_BURST(veh);
    out.driftTires = nat::GET_DRIFT_TYRES_SET(veh) != 0;
    {
        int r = 0, g = 0, b2 = 0;
        nat::GET_VEHICLE_TYRE_SMOKE_COLOR(veh, &r, &g, &b2);
        out.smokeR = r; out.smokeG = g; out.smokeB = b2;
    }
    out.smokeEnabled = nat::IS_TOGGLE_MOD_ON(veh, 20) != 0;
    out.turbo = nat::IS_TOGGLE_MOD_ON(veh, 18) != 0;
    out.xenon = nat::IS_TOGGLE_MOD_ON(veh, 22) != 0;
    out.xenonColor = -1;
    if (out.xenon) {
        int xc = nat::GET_VEHICLE_XENON_LIGHT_COLOR_INDEX(veh);
        out.xenonColor = (xc >= 0 && xc <= 12) ? xc : -1; // 255 = 未设置
    }
    if (vb) vlog::line("capture [6/7] wheelType=%d bulletproof=%d drift=%d smoke=%d turbo=%d xenon=%d/%d",
        out.wheelType, (int)out.bulletproofTires, (int)out.driftTires, (int)out.smokeEnabled,
        (int)out.turbo, (int)out.xenon, out.xenonColor);

    for (int i = 0; i < 4; i++) out.neon[i] = nat::GET_VEHICLE_NEON_ENABLED(veh, i) != 0;
    {
        int r = 0, g2 = 0, b2 = 0;
        nat::GET_VEHICLE_NEON_COLOUR(veh, &r, &g2, &b2);
        out.neonR = r; out.neonG = g2; out.neonB = b2;
    }

    out.windowTint = nat::GET_VEHICLE_WINDOW_TINT(veh);
    out.livery = nat::GET_VEHICLE_LIVERY(veh);
    out.livery2 = nat::GET_VEHICLE_LIVERY2(veh);
    {
        int pi = nat::GET_VEHICLE_NUMBER_PLATE_TEXT_INDEX(veh);
        out.plateIndex = (pi >= 0 && pi <= 5) ? pi : -1;
    }
    out.roofState = -1;
    if (nat::IS_VEHICLE_A_CONVERTIBLE(veh, FALSE)) {
        int st = nat::GET_CONVERTIBLE_ROOF_STATE(veh);
        out.roofState = (st == 0 || st == 2) ? st : -1; // 过渡态 1/3 跳过，等稳定后再由同步采到
    }
    if (vb) vlog::line("capture [7/7] neon=%d%d%d%d tint=%d livery=%d/%d plateIdx=%d roof=%d done",
        (int)out.neon[0], (int)out.neon[1], (int)out.neon[2], (int)out.neon[3],
        out.windowTint, out.livery, out.livery2, out.plateIndex, out.roofState);
    return true;
}

// ---------- apply ----------

void VehicleService::apply(Vehicle veh, const VehicleSnapshot& s) {
    if (!veh || !nat::DOES_ENTITY_EXIST(veh)) return;

    // kit 固定挂 0：SET_VEHICLE_MOD_KIT 只接受每车 kit 序号（0 起），
    // 快照里的 GET 值是全局 kit id（如 95），回传会静默失效并连带
    // 所有 SET_VEHICLE_MOD 失效（实测：远途 R 尾翼等改装全丢）。
    // 新建载具自带正确 kit，显式挂 0 与 trainer/FiveM 的通用做法一致。
    nat::SET_VEHICLE_MOD_KIT(veh, 0);
    if (!s.plate.empty()) nat::SET_VEHICLE_NUMBER_PLATE_TEXT(veh, s.plate.c_str());
    if (s.plateIndex >= 0) nat::SET_VEHICLE_NUMBER_PLATE_TEXT_INDEX(veh, s.plateIndex);

    if (s.wheelType >= 0) nat::SET_VEHICLE_WHEEL_TYPE(veh, s.wheelType);
    nat::SET_VEHICLE_TYRES_CAN_BURST(veh, !s.bulletproofTires);
    nat::SET_DRIFT_TYRES(veh, s.driftTires ? TRUE : FALSE);

    // 改装件（在轮子类型之后写，避免覆盖）。
    // customTires 参数只对 23/24 车轮有意义：23 = customTires（胎纹），
    // 24（摩托后轮）用各自的 variation，缺省回退 customTires（旧档兼容）。
    for (auto& [t, idx] : s.mods) {
        BOOL ct = FALSE;
        if (t == 23) ct = s.customTires ? TRUE : FALSE;
        else if (t == 24) {
            auto it = s.modVariation.find(24);
            ct = (it != s.modVariation.end()) ? (it->second ? TRUE : FALSE)
                                              : (s.customTires ? TRUE : FALSE);
        }
        nat::SET_VEHICLE_MOD(veh, t, idx, ct);
    }

    nat::TOGGLE_VEHICLE_MOD(veh, 18, s.turbo ? TRUE : FALSE);
    nat::TOGGLE_VEHICLE_MOD(veh, 22, s.xenon ? TRUE : FALSE);
    if (s.xenon && s.xenonColor >= 0) nat::SET_VEHICLE_XENON_LIGHT_COLOR_INDEX(veh, s.xenonColor);
    nat::TOGGLE_VEHICLE_MOD(veh, 20, s.smokeEnabled ? TRUE : FALSE);
    nat::SET_VEHICLE_TYRE_SMOKE_COLOR(veh, s.smokeR, s.smokeG, s.smokeB);

    for (int i = 0; i < 4; i++) nat::SET_VEHICLE_NEON_ENABLED(veh, i, s.neon[i] ? TRUE : FALSE);
    nat::SET_VEHICLE_NEON_COLOUR(veh, s.neonR, s.neonG, s.neonB);

    nat::SET_VEHICLE_COLOURS(veh, s.colorPrimary, s.colorSecondary);
    nat::SET_VEHICLE_EXTRA_COLOURS(veh, s.pearlColor, s.wheelColor);
    nat::SET_VEHICLE_EXTRA_COLOUR_5(veh, s.interiorColor);
    nat::SET_VEHICLE_EXTRA_COLOUR_6(veh, s.dashboardColor);

    if (s.windowTint >= 0) nat::SET_VEHICLE_WINDOW_TINT(veh, s.windowTint);
    if (s.livery >= 0) nat::SET_VEHICLE_LIVERY(veh, s.livery);
    if (s.livery2 >= 0) nat::SET_VEHICLE_LIVERY2(veh, s.livery2);

    for (auto& [id, on] : s.extras) nat::SET_VEHICLE_EXTRA(veh, id, on ? FALSE : TRUE);

    if (s.enveffScale >= 0.0f) nat::SET_VEHICLE_ENVEFF_SCALE(veh, s.enveffScale);

    // 敞篷顶篷（最后做，避免触发开合动画时被后续设置打断；instant 立即到位）
    if (s.roofState >= 0 && nat::IS_VEHICLE_A_CONVERTIBLE(veh, FALSE)) {
        if (s.roofState == 2) nat::LOWER_CONVERTIBLE_ROOF(veh, TRUE);
        else nat::RAISE_CONVERTIBLE_ROOF(veh, TRUE);
    }

    // 收尾
    nat::SET_VEHICLE_DIRT_LEVEL(veh, 0.0f);
    nat::SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER(veh, TRUE);
}

// ---------- apply 校验 ----------

// 召唤后的改装落盘校验：Enhanced 上在 CREATE_VEHICLE 同帧做 SET 可能被静默丢弃，
// 这里逐项回读比对（不含颜色等必然幂等的项）
static bool appliedWheelVariation(const VehicleSnapshot& s, int slot) {
    if (slot == 23) return s.customTires;
    auto it = s.modVariation.find(24);
    if (it != s.modVariation.end()) return it->second != 0;
    return s.customTires; // 旧档缺 variation 时回退（与 apply 一致）
}

bool VehicleService::modsAppliedOk(Vehicle veh, const VehicleSnapshot& s) {
    if (!veh || !nat::DOES_ENTITY_EXIST(veh)) return false;
    for (auto& [t, idx] : s.mods) {
        if (nat::GET_VEHICLE_MOD(veh, t) != idx) return false;
        if ((t == 23 || t == 24)
            && ((nat::GET_VEHICLE_MOD_VARIATION(veh, t) != 0) != appliedWheelVariation(s, t)))
            return false; // 轮组 variation（含自定义胎纹）
    }
    if (s.wheelType >= 0 && nat::GET_VEHICLE_WHEEL_TYPE(veh) != s.wheelType) return false;
    if (nat::IS_TOGGLE_MOD_ON(veh, 18) != (s.turbo ? TRUE : FALSE)) return false;
    if (nat::IS_TOGGLE_MOD_ON(veh, 22) != (s.xenon ? TRUE : FALSE)) return false;
    if (nat::IS_TOGGLE_MOD_ON(veh, 20) != (s.smokeEnabled ? TRUE : FALSE)) return false;
    if (s.plateIndex >= 0) {
        int pi = nat::GET_VEHICLE_NUMBER_PLATE_TEXT_INDEX(veh);
        if (pi != s.plateIndex) return false;
    }
    return true;
}

// ---------- summon ----------

bool VehicleService::summon(VehicleStore& store, int entryId, std::string& err) {
    vlog::setVerbose(true);
    vlog::line("summon [1/8] entry=%d", entryId);
    const VehicleStore::Entry* entry = store.findById(entryId);
    if (!entry) { err = "条目不存在"; vlog::setVerbose(false); return false; }

    Vehicle playerVeh = currentPlayerVehicle();
    int drivenId = identify(playerVeh);
    if (drivenId == entryId) { err = "正在驾驶目标载具"; vlog::setVerbose(false); return false; }

    // 唯一性：移除世界里已存在的该载具
    auto it = m_entryToEntity.find(entryId);
    if (it != m_entryToEntity.end() && it->second && nat::DOES_ENTITY_EXIST((Entity)it->second)) {
        Vehicle old = (Vehicle)it->second;
        vlog::line("summon [2/8] removing old veh=%d playerVeh=%d", (int)old, (int)playerVeh);
        if (old == playerVeh) { err = "正在驾驶目标载具"; vlog::setVerbose(false); return false; }
        BOOL ok = FALSE;
        BOOL isMission = sehIsMissionEntity(old, &ok);
        vlog::line("summon [2a] isMission=%d sehOk=%d", (int)isMission, (int)ok);
        if (!ok) vlog::line("summon: IS_ENTITY_A_MISSION_ENTITY crashed (skipped)");
        if (!isMission) {
            sehSetMissionEntity(old, &ok);
            vlog::line("summon [2b] set as mission, sehOk=%d", (int)ok);
            if (!ok) vlog::line("summon: SET_ENTITY_AS_MISSION_ENTITY crashed (skipped)");
        }
        Vehicle del = old;
        sehDeleteVehicle(&del, &ok);
        vlog::line("summon [2c] delete done, sehOk=%d handleAfter=%d", (int)ok, (int)del);
        if (!ok) vlog::line("summon: DELETE_VEHICLE crashed (skipped) — 本次召唤未保证唯一性");
        m_entityToEntry.erase((int)old);
        m_entryToEntity.erase(entryId);
    } else {
        // 会话映射里没有（跨会话遗留/存档带出）：按"最后已知位置"定向查找
        vlog::line("summon [2/8] no session map, try findAndRemoveOld");
        if (findAndRemoveOld(store, entryId))
            vlog::line("summon [2/8] old vehicle found and removed");
        else
            vlog::line("summon [2/8] old vehicle not found (可能不存在或太远)");
    }

    Hash model = entry->snap.modelHash;
    vlog::line("summon [3/8] request model=%08llx", (unsigned long long)model);
    nat::REQUEST_MODEL(model);
    int tries = 0;
    while (!nat::HAS_MODEL_LOADED(model)) {
        WAIT(0);
        if (++tries > 200) { err = "载具模型加载失败"; vlog::line("summon: model load timeout"); nat::SET_MODEL_AS_NO_LONGER_NEEDED(model); vlog::setVerbose(false); return false; }
    }

    // 落点：8 方向 × 5 距离搜索 + 合理性校验 + 兜底链
    // 背景（2026-12-11 Vespucci 海滩码头/摩天轮停车场实测）：原"正前方 4 点"在该区域
    // 与朝向无关地全部失败 → 根因候选为 GET_INTERIOR_AT_COORDS 室内误判 /
    // GET_GROUND_Z 碰撞未加载或水面探测失败；改为多方向搜索，候选点逐点打点便于定位，
    // 并新增兜底链保证陆载基本不报"没有合适空地"
    Ped ped = currentPlayerPed();
    if (!ped) { err = "玩家不可用"; vlog::setVerbose(false); return false; }
    Vector3 pp = nat::GET_ENTITY_COORDS(ped, FALSE);
    Vector3 fwd = nat::GET_ENTITY_FORWARD_VECTOR(ped);
    vlog::line("summon [4/8] player=(%.1f,%.1f,%.1f)", pp.x, pp.y, pp.z);

    Vector3 dmin{}, dmax{};
    nat::GET_MODEL_DIMENSIONS(model, &dmin, &dmax);
    float sizeX = dmax.x - dmin.x, sizeY = dmax.y - dmin.y;
    int cls = entry->snap.vehicleClass;
    float base = spawnRadiusForClass(cls, sizeX, sizeY);

    // 相对玩家朝向的搜索方向（度）：正前 → ±45 → ±90 → ±135 → 正后
    static const float kDirDeg[8] = { 0.0f, 45.0f, -45.0f, 90.0f, -90.0f, 135.0f, -135.0f, 180.0f };
    static const float kDistExtra[5] = { 0.0f, 2.0f, 5.0f, 9.0f, 15.0f };

    Vector3 spot{}; bool found = false;
    for (float dirDeg : kDirDeg) {
        float rad = dirDeg * 0.017453292519943295f; // deg→rad
        float dx = fwd.x * cosf(rad) - fwd.y * sinf(rad); // 前向绕 z 轴旋转
        float dy = fwd.x * sinf(rad) + fwd.y * cosf(rad);
        for (float extra : kDistExtra) {
            float d = base + extra;
            float x = pp.x + dx * d;
            float y = pp.y + dy * d;
            if (isClassBoat(cls)) {
                float wh = 0.0f;
                if (nat::GET_WATER_HEIGHT(x, y, pp.z, &wh)) {
                    spot.x = x; spot.y = y; spot.z = wh + 0.5f;
                    found = true;
                    break;
                }
            } else {
                float gz = 0.0f;
                bool ok = nat::GET_GROUND_Z_FOR_3D_COORD(x, y, pp.z + 2.0f, &gz, FALSE);
                if (!ok) { // 坡地/结构时从更高处再探一次
                    ok = nat::GET_GROUND_Z_FOR_3D_COORD(x, y, pp.z + 6.0f, &gz, FALSE);
                }
                if (!ok) {
                    vlog::line("summon [5/8] ground probe failed (%.1f,%.1f) dir=%.0f d=%.1f",
                        x, y, dirDeg, d);
                    continue;
                }
                // 合理性校验：拒悬崖/海底（远低于玩家）等异常落差
                if (gz < pp.z - 5.0f || gz > pp.z + 3.0f) {
                    vlog::line("summon [5/8] gz %.2f out of range (player %.2f) skip (%.1f,%.1f)",
                        gz, pp.z, x, y);
                    continue;
                }
                // 非船：水面高于地面 = 会淹车，拒绝
                float wh = 0.0f;
                if (nat::GET_WATER_HEIGHT(x, y, gz, &wh) && wh > gz) {
                    vlog::line("summon [5/8] water %.2f above ground %.2f skip (%.1f,%.1f)",
                        wh, gz, x, y);
                    continue;
                }
                // 室内过滤已移除（2026-12-12 实测：Vespucci 海滩/码头整片室外区域被
                // interior 代理覆盖（返回 113410/104194），导致停车场所有落点被误毙、
                // 只能走兜底链且落点不在面前）。探地成功 + 落差合理 + 水面检查
                // 已足够保证落点 sane；玩家在室内时车就近生成属合理行为。
                spot.x = x; spot.y = y; spot.z = gz;
                found = true;
                break;
            }
        }
        if (found) break;
    }

    // 兜底链（仅陆载；候选全失败时仍尽量召得回）
    if (!found && !isClassBoat(cls)) {
        Vector3 safe{};
        if (nat::GET_SAFE_COORD_FOR_PED(pp.x, pp.y, pp.z + 1.0f, FALSE, &safe, 0)) {
            spot = safe; found = true;
            vlog::line("summon [5/8] fallback safe_coord=(%.1f,%.1f,%.1f)", spot.x, spot.y, spot.z);
        }
    }
    if (!found && !isClassBoat(cls)) {
        Vector3 node{}; float nodeHeading = 0.0f;
        if (nat::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(pp.x, pp.y, pp.z, &node, &nodeHeading, 1, 3.0f, 0.0f)) {
            spot = node; found = true;
            vlog::line("summon [5/8] fallback road node=(%.1f,%.1f,%.1f)", spot.x, spot.y, spot.z);
        }
    }
    if (!found && !isClassBoat(cls)) {
        // 最终兜底：玩家前方 4m、玩家脚下高度（玩家站位必是有效地面）
        spot.x = pp.x + fwd.x * 4.0f;
        spot.y = pp.y + fwd.y * 4.0f;
        spot.z = pp.z;
        found = true;
        vlog::line("summon [5/8] last resort spot=(%.1f,%.1f,%.1f)", spot.x, spot.y, spot.z);
    }
    if (!found) {
        err = "召唤失败：附近没有水面";
        vlog::line("summon: no spot found");
        nat::SET_MODEL_AS_NO_LONGER_NEEDED(model);
        vlog::setVerbose(false);
        return false;
    }
    vlog::line("summon [5/8] spot=(%.1f,%.1f,%.1f)", spot.x, spot.y, spot.z);

    float dx = spot.x - pp.x, dy = spot.y - pp.y;
    float a = atan2f(dx, dy) * 57.29577951f; // 弧度→度，GTA 航向系（0=北）
    float heading = spawnHeadingForClass(cls, a);

    Vehicle veh = nat::CREATE_VEHICLE(model, spot.x, spot.y, spot.z, heading, FALSE, FALSE, FALSE);
    if (!veh || !nat::DOES_ENTITY_EXIST(veh)) {
        err = "召唤失败：生成失败";
        vlog::line("summon: CREATE_VEHICLE failed");
        nat::SET_MODEL_AS_NO_LONGER_NEEDED(model);
        vlog::setVerbose(false);
        return false;
    }
    nat::SET_ENTITY_AS_MISSION_ENTITY(veh, TRUE, TRUE);
    if (!isClassBoat(cls)) nat::SET_VEHICLE_ON_GROUND_PROPERLY(veh, FALSE);
    vlog::line("summon [6/8] created veh=%d heading=%.1f", (int)veh, heading);

    vlog::line("summon [7/8] applying snapshot (verbose)");
    apply(veh, entry->snap);
    // 校验改装是否真正落上：Enhanced 上 CREATE_VEHICLE 同帧的 SET 可能被静默丢弃
    // （实测：远途 R 尾翼/轮毂/侧裙全丢）。失败则隔帧重试（最多 5 次），
    // 仍失败弹警告——绝不静默吞掉，也绝不让归一化把残缺状态写回存档。
    bool appliedOk = modsAppliedOk(veh, entry->snap);
    for (int retry = 0; !appliedOk && retry < 5; retry++) {
        WAIT(0);
        apply(veh, entry->snap);
        appliedOk = modsAppliedOk(veh, entry->snap);
    }
    if (!appliedOk) {
        vlog::line("summon: mod apply verification FAILED after retries (keep stored snapshot)");
        showToast("警告：改装未能确认应用，请开去改车行核对", 2);
    }
    nat::SET_VEHICLE_ENGINE_ON(veh, FALSE, TRUE, FALSE);
    nat::SET_VEHICLE_DOORS_LOCKED(veh, 1); // 1 = 解锁
    bind(veh, entryId);

    // 归一化：立即回读消除 apply/capture 非幂等差异，
    // 避免上车即弹"已同步"伪 toast，也防止把假差异反复写盘。
    // 防破坏保护：仅当回读快照的改装项完整覆盖存储项时才采信；
    // 应用失败时的新车必然缺改装（实测曾把尾翼等数据永久清空），此时保留原快照。
    {
        VehicleSnapshot norm;
        if (capture(veh, norm) && !(norm == entry->snap)) {
            logDiff("summon", entry->snap, norm);
            bool modsCovered = true;
            for (auto& [t, idx] : entry->snap.mods) {
                auto it2 = norm.mods.find(t);
                if (it2 == norm.mods.end() || it2->second != idx) { modsCovered = false; break; }
            }
            if (modsCovered) {
                for (auto& e : store.entries())
                    if (e.id == entryId) { e.snap = norm; break; }
                if (!store.flushActive())
                    vlog::line("summon: normalized snapshot flush FAILED (dirty, will retry)");
            } else {
                vlog::line("summon: normalization SKIPPED — read-back missing mods, keep stored snapshot");
            }
        }
    }

    nat::SET_MODEL_AS_NO_LONGER_NEEDED(model);
    vlog::line("summon [8/8] done");
    vlog::setVerbose(false);
    return true;
}

// ---------- sync ----------

// 去抖核心：采集当前载具快照，与存储比对；变化须连续稳定 kStableMs 才提交落盘。
// 目的：不保存改车王出场过渡态/预览色等瞬态数据，只落最终稳定状态。
static const DWORD kStableMs = 2500;

bool VehicleService::syncDebounced(VehicleStore& store, Vehicle veh, int entryId) {
    VehicleStore::Entry* entry = nullptr;
    for (auto& e : store.entries()) if (e.id == entryId) { entry = &e; break; }
    if (!entry) { m_pending.valid = false; return false; }

    VehicleSnapshot cur;
    if (!capture(veh, cur)) return false;
    if (cur == entry->snap) { m_pending.valid = false; return false; } // 与存储一致，清除候选

    DWORD now = GetTickCount();
    if (!m_pending.valid || m_pending.entryId != entryId || !(cur == m_pending.snap)) {
        m_pending.valid = true;
        m_pending.entryId = entryId;
        m_pending.snap = cur;
        m_pending.since = now;
        return false;
    }
    if (now - m_pending.since < kStableMs) return false; // 候选尚未稳定

    // 提交
    entry->snap = cur;
    m_pending.valid = false;
    if (store.flushActive()) return true;
    // 写盘失败：store 已置脏标记，主循环每秒重试；此处不报"已同步"
    vlog::line("sync: snapshot committed but flush FAILED (dirty, will retry)");
    return false;
}

bool VehicleService::syncIfChanged(VehicleStore& store, Vehicle veh, int entryId) {
    // 最后已知位置：随 1Hz 同步更新（内存），落盘交给 flush 时机
    for (auto& e : store.entries())
        if (e.id == entryId) {
            Vector3 p = nat::GET_ENTITY_COORDS(veh, FALSE);
            e.lastX = p.x; e.lastY = p.y; e.lastZ = p.z;
            e.lastValid = true;
            break;
        }
    return syncDebounced(store, veh, entryId);
}

// ---------- 下车后补采 ----------

void VehicleService::scheduleExitChecks(Vehicle veh, int entryId) {
    // 同一载具重复下车时重置
    for (auto it = m_deferred.begin(); it != m_deferred.end(); ++it)
        if (it->veh == (int)veh) { m_deferred.erase(it); break; }
    DeferredCheck d;
    d.veh = (int)veh;
    d.entryId = entryId;
    d.nextStage = 0;
    DWORD now = GetTickCount();
    d.due[0] = now + 2000;
    d.due[1] = now + 6000;
    d.due[2] = now + 12000;
    m_deferred.push_back(d);
}

void VehicleService::tickDeferred(VehicleStore& store) {
    DWORD now = GetTickCount();
    for (auto it = m_deferred.begin(); it != m_deferred.end();) {
        if (!nat::DOES_ENTITY_EXIST((Entity)it->veh)) { it = m_deferred.erase(it); continue; }
        if (now < it->due[it->nextStage]) { ++it; continue; }
        syncDebounced(store, (Vehicle)it->veh, it->entryId);
        if (++it->nextStage >= 3) it = m_deferred.erase(it);
        else ++it;
    }
}

void VehicleService::updateLastSeen(VehicleStore& store, Vehicle veh, int entryId, bool flush) {
    if (!veh || !nat::DOES_ENTITY_EXIST(veh)) return;
    Vector3 p = nat::GET_ENTITY_COORDS(veh, FALSE);
    store.setLastPos(entryId, p.x, p.y, p.z, flush);
}

// 定向查找并移除旧载具（Decor 或车牌匹配才删）
bool VehicleService::findAndRemoveOld(VehicleStore& store, int entryId) {
    const VehicleStore::Entry* entry = store.findById(entryId);
    if (!entry) return false;

    Ped ped = currentPlayerPed();
    Vector3 playerPos{};
    if (ped) playerPos = nat::GET_ENTITY_COORDS(ped, FALSE);

    // 搜索锚点：最后已知位置 + 玩家当前位置；半径逐级扩大
    float ax[2] = { entry->lastX, playerPos.x };
    float ay[2] = { entry->lastY, playerPos.y };
    float az[2] = { entry->lastZ, playerPos.z };
    bool anchorValid[2] = { entry->lastValid, ped != 0 };
    const float radii[3] = { 80.0f, 300.0f, 1000.0f };

    for (int a = 0; a < 2; a++) {
        if (!anchorValid[a]) continue;
        for (float radius : radii) {
            Vehicle v = nat::GET_CLOSEST_VEHICLE(ax[a], ay[a], az[a], radius,
                (Hash)entry->snap.modelHash, 127);
            if (!v || !nat::DOES_ENTITY_EXIST(v)) continue;
            vlog::line("findOld: anchor=%d radius=%.0f candidate=%d", a, radius, (int)v);

            // 匹配判定：Decor 或车牌（绝不误删无辜车）
            bool match = false;
            if (identify(v) == entryId) {
                match = true;
                vlog::line("findOld: decor match");
            } else {
                const char* plate = nat::GET_VEHICLE_NUMBER_PLATE_TEXT(v);
                if (plate && entry->snap.plate == plate) {
                    match = true;
                    vlog::line("findOld: plate match");
                }
            }
            if (!match) {
                vlog::line("findOld: closest model-match is not ours, skip anchor=%d", a);
                break; // 同锚点下最近的都不匹配，换锚点
            }

            if (v == currentPlayerVehicle()) {
                vlog::line("findOld: candidate is player's vehicle, skip delete");
                return false;
            }
            BOOL ok = FALSE;
            BOOL isMission = sehIsMissionEntity(v, &ok);
            if (!ok) vlog::line("findOld: IS_ENTITY_A_MISSION_ENTITY crashed (skipped)");
            if (!isMission) {
                sehSetMissionEntity(v, &ok);
                if (!ok) vlog::line("findOld: SET_ENTITY_AS_MISSION_ENTITY crashed (skipped)");
            }
            Vehicle del = v;
            sehDeleteVehicle(&del, &ok);
            if (!ok) vlog::line("findOld: DELETE_VEHICLE crashed (skipped)");
            m_entityToEntry.erase((int)v);
            m_entryToEntity.erase(entryId);
            vlog::line("findOld: removed old veh=%d handleAfter=%d", (int)v, (int)del);
            return true;
        }
    }
    return false;
}
