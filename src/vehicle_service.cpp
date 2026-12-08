#include "vehicle_service.h"
#include "vehicle_types.h"
#include "natives.h"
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
static BOOL sehDeleteVehicle(Entity e, BOOL* ok) {
    __try {
        nat::DELETE_VEHICLE(e);
        *ok = TRUE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *ok = FALSE;
    }
    return FALSE;
}

static const char* kDecorName = "vsave_id";
static const int kDecorType = 2; // int

// ---------- helpers ----------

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

    int mk = nat::GET_VEHICLE_MOD_KIT(veh);
    out.modKit = (mk == 0xFFFF || mk < 0) ? 0 : mk; // 无 kit 的车返回 65535，存默认 0
    for (int t = 0; t <= 49; t++) {
        int count = nat::GET_NUM_VEHICLE_MODS(veh, t);
        if (count <= 0) continue;
        int idx = nat::GET_VEHICLE_MOD(veh, t);
        if (idx >= 0) out.mods[t] = idx;
        if (t == 23 || t == 24) { // 轮毂/后轮 variation
            if (nat::GET_VEHICLE_MOD_VARIATION(veh, t)) out.modVariation[t] = 1;
        }
    }
    if (vb) vlog::line("capture [4/7] modkit=%d mods=%d", out.modKit, (int)out.mods.size());

    for (int i = 0; i <= 15; i++) {
        if (nat::DOES_EXTRA_EXIST(veh, i))
            out.extras[i] = nat::IS_VEHICLE_EXTRA_TURNED_ON(veh, i) != 0;
    }
    if (vb) vlog::line("capture [5/7] extras=%d", (int)out.extras.size());

    out.wheelType = nat::GET_VEHICLE_WHEEL_TYPE(veh);
    out.bulletproofTires = !nat::GET_VEHICLE_TYRES_CAN_BURST(veh);
    {
        int r = 0, g = 0, b2 = 0;
        nat::GET_VEHICLE_TYRE_SMOKE_COLOR(veh, &r, &g, &b2);
        out.smokeR = r; out.smokeG = g; out.smokeB = b2;
    }
    out.smokeEnabled = nat::IS_TOGGLE_MOD_ON(veh, 20) != 0;
    out.turbo = nat::IS_TOGGLE_MOD_ON(veh, 18) != 0;
    out.xenon = nat::IS_TOGGLE_MOD_ON(veh, 22) != 0;
    if (vb) vlog::line("capture [6/7] wheelType=%d bulletproof=%d smoke=%d turbo=%d xenon=%d",
        out.wheelType, (int)out.bulletproofTires, (int)out.smokeEnabled, (int)out.turbo, (int)out.xenon);

    for (int i = 0; i < 4; i++) out.neon[i] = nat::GET_VEHICLE_NEON_ENABLED(veh, i) != 0;
    {
        int r = 0, g2 = 0, b2 = 0;
        nat::GET_VEHICLE_NEON_COLOUR(veh, &r, &g2, &b2);
        out.neonR = r; out.neonG = g2; out.neonB = b2;
    }

    out.windowTint = nat::GET_VEHICLE_WINDOW_TINT(veh);
    out.livery = nat::GET_VEHICLE_LIVERY(veh);
    out.livery2 = nat::GET_VEHICLE_LIVERY2(veh);
    if (vb) vlog::line("capture [7/7] neon=%d%d%d%d tint=%d livery=%d/%d done",
        (int)out.neon[0], (int)out.neon[1], (int)out.neon[2], (int)out.neon[3],
        out.windowTint, out.livery, out.livery2);
    return true;
}

// ---------- apply ----------

void VehicleService::apply(Vehicle veh, const VehicleSnapshot& s) {
    if (!veh || !nat::DOES_ENTITY_EXIST(veh)) return;

    // 无 mod kit 的车 capture 到 0xFFFF(65535)，写回前钳到默认 0
    int modKit = (s.modKit == 0xFFFF || s.modKit < 0) ? 0 : s.modKit;
    nat::SET_VEHICLE_MOD_KIT(veh, modKit);
    if (!s.plate.empty()) nat::SET_VEHICLE_NUMBER_PLATE_TEXT(veh, s.plate.c_str());

    if (s.wheelType >= 0) nat::SET_VEHICLE_WHEEL_TYPE(veh, s.wheelType);
    nat::SET_VEHICLE_TYRES_CAN_BURST(veh, !s.bulletproofTires);

    // 改装件（在轮子类型之后写，避免覆盖）
    for (auto& [t, idx] : s.mods) nat::SET_VEHICLE_MOD(veh, t, idx, s.customTires ? TRUE : FALSE);

    nat::TOGGLE_VEHICLE_MOD(veh, 18, s.turbo ? TRUE : FALSE);
    nat::TOGGLE_VEHICLE_MOD(veh, 22, s.xenon ? TRUE : FALSE);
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

    // 收尾
    nat::SET_VEHICLE_DIRT_LEVEL(veh, 0.0f);
    nat::SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER(veh, TRUE);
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
        sehDeleteVehicle(old, &ok);
        vlog::line("summon [2c] delete done, sehOk=%d", (int)ok);
        if (!ok) vlog::line("summon: DELETE_VEHICLE crashed (skipped) — 本次召唤未保证唯一性");
        m_entityToEntry.erase((int)old);
        m_entryToEntity.erase(entryId);
    }

    Hash model = entry->snap.modelHash;
    vlog::line("summon [3/8] request model=%08llx", (unsigned long long)model);
    nat::REQUEST_MODEL(model);
    int tries = 0;
    while (!nat::HAS_MODEL_LOADED(model)) {
        WAIT(0);
        if (++tries > 200) { err = "载具模型加载失败"; vlog::line("summon: model load timeout"); nat::SET_MODEL_AS_NO_LONGER_NEEDED(model); vlog::setVerbose(false); return false; }
    }

    // 落点：玩家面前，逐级退让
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

    const float dists[4] = { base, base + 2.0f, base + 5.0f, base + 9.0f };
    Vector3 spot{}; bool found = false;
    for (float d : dists) {
        float x = pp.x + fwd.x * d;
        float y = pp.y + fwd.y * d;
        if (isClassBoat(cls)) {
            float wh = 0.0f;
            if (nat::GET_WATER_HEIGHT(x, y, pp.z, &wh)) {
                spot.x = x; spot.y = y; spot.z = wh + 0.5f;
                found = true;
                break;
            }
        } else {
            float gz = 0.0f;
            if (nat::GET_GROUND_Z_FOR_3D_COORD(x, y, pp.z + 2.0f, &gz, FALSE)) {
                if (nat::GET_INTERIOR_AT_COORDS(x, y, gz) == 0) { // 拒绝室内
                    spot.x = x; spot.y = y; spot.z = gz;
                    found = true;
                    break;
                }
            }
        }
    }
    if (!found) {
        err = isClassBoat(cls) ? "召唤失败：附近没有水面" : "召唤失败：附近没有合适空地";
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
    nat::SET_VEHICLE_ENGINE_ON(veh, FALSE, TRUE, FALSE);
    nat::SET_VEHICLE_DOORS_LOCKED(veh, 1); // 1 = 解锁
    bind(veh, entryId);

    nat::SET_MODEL_AS_NO_LONGER_NEEDED(model);
    vlog::line("summon [8/8] done");
    vlog::setVerbose(false);
    return true;
}

// ---------- sync ----------

bool VehicleService::syncIfChanged(VehicleStore& store, Vehicle veh, int entryId) {
    VehicleStore::Entry* entry = nullptr;
    for (auto& e : store.entries()) if (e.id == entryId) { entry = &e; break; }
    if (!entry) return false;

    VehicleSnapshot cur;
    if (!capture(veh, cur)) return false;
    if (cur == entry->snap) return false;

    entry->snap = cur;
    store.flushActive();
    return true;
}
