#include "snapshot_json.h"
#include "snapshot.h"

using nlohmann::json;

// 注意：std::map<int, T> 不直接交给 nlohmann（int 键会被当数组下标），手动转字符串键

void to_json(json& j, const VehicleSnapshot& s) {
    j = json{
        { "model", s.modelName },
        { "model_hash", s.modelHash },
        { "plate", s.plate },
        { "category", s.vehicleClass },
        { "colors", {
            { "primary", s.colorPrimary },
            { "secondary", s.colorSecondary },
            { "pearl", s.pearlColor },
            { "wheel_color", s.wheelColor },
            { "interior", s.interiorColor },
            { "dashboard", s.dashboardColor },
            { "enveff", s.enveffScale },
        } },
        { "wheels", {
            { "type", s.wheelType },
            { "bulletproof", s.bulletproofTires },
            { "drift_tires", s.driftTires },
            { "smoke_color", { s.smokeR, s.smokeG, s.smokeB } },
            { "smoke_enabled", s.smokeEnabled },
        } },
        { "toggles", {
            { "neon", s.neon },
            { "neon_color", { s.neonR, s.neonG, s.neonB } },
            { "xenon", s.xenon },
            { "xenon_color", s.xenonColor },
            { "turbo", s.turbo },
            { "window_tint", s.windowTint },
            { "livery", s.livery },
            { "livery2", s.livery2 },
        } },
        // 车牌样式与敞篷顶篷：不在 mod 槽位体系内，由独立 native 存取
        { "plate_index", s.plateIndex },
        { "roof_state", s.roofState },
    };

    json mods = json::object();
    // modkit 不再持久化：GET_VEHICLE_MOD_KIT 返回全局 kit id（如 95），SET 只接受
    // 每车序号 0，回传会导致 SET_VEHICLE_MOD 全部静默失效。键保留以兼容旧格式。
    mods["kit"] = 0;
    mods["custom_tires"] = s.customTires;
    json items = json::object();
    for (auto& [t, idx] : s.mods) items[std::to_string(t)] = idx;
    mods["items"] = items;
    json vars = json::object();
    for (auto& [t, v] : s.modVariation) vars[std::to_string(t)] = v;
    mods["variations"] = vars;
    json extras = json::object();
    for (auto& [id, on] : s.extras) extras[std::to_string(id)] = on;
    mods["extras"] = extras;
    j["mods"] = mods;
}

static int getInt(const json& j, const char* k, int def) {
    auto it = j.find(k);
    if (it == j.end() || it->is_null()) return def;
    if (it->is_number_integer() || it->is_number_unsigned()) return it->get<int>();
    return def;
}
static float getFloat(const json& j, const char* k, float def) {
    auto it = j.find(k);
    return (it != j.end() && it->is_number()) ? it->get<float>() : def;
}

void from_json(const json& j, VehicleSnapshot& s) {
    s.modelName = j.value("model", std::string());
    s.modelHash = j.value("model_hash", 0u);
    s.plate = j.value("plate", std::string());
    s.vehicleClass = getInt(j, "category", -1);
    s.plateIndex = getInt(j, "plate_index", -1); // 缺省=旧档，跳过
    s.roofState = getInt(j, "roof_state", -1);

    const json colors = j.value("colors", json::object());
    s.colorPrimary = getInt(colors, "primary", 0);
    s.colorSecondary = getInt(colors, "secondary", 0);
    s.pearlColor = getInt(colors, "pearl", 0);
    s.wheelColor = getInt(colors, "wheel_color", 0);
    s.interiorColor = getInt(colors, "interior", 0);
    s.dashboardColor = getInt(colors, "dashboard", 0);
    s.enveffScale = getFloat(colors, "enveff", -1.0f);

    const json mods = j.value("mods", json::object());
    // "kit" 键不再读取（旧档里的全局 kit id 已无意义，见 to_json 注释）
    s.customTires = mods.value("custom_tires", false);
    s.mods.clear();
    if (mods.contains("items") && mods["items"].is_object())
        for (auto& [k, v] : mods["items"].items())
            s.mods[std::stoi(k)] = v.is_number_integer() ? v.get<int>() : 0;
    s.modVariation.clear();
    if (mods.contains("variations") && mods["variations"].is_object())
        for (auto& [k, v] : mods["variations"].items())
            s.modVariation[std::stoi(k)] = (v.is_boolean() && v.get<bool>()) ? 1 : 0;
    s.extras.clear();
    if (mods.contains("extras") && mods["extras"].is_object())
        for (auto& [k, v] : mods["extras"].items())
            s.extras[std::stoi(k)] = v.is_boolean() && v.get<bool>();

    const json wheels = j.value("wheels", json::object());
    s.wheelType = getInt(wheels, "type", -1);
    s.bulletproofTires = wheels.value("bulletproof", false);
    s.driftTires = wheels.value("drift_tires", false);
    s.smokeEnabled = wheels.value("smoke_enabled", false);
    if (wheels.contains("smoke_color") && wheels["smoke_color"].is_array() && wheels["smoke_color"].size() == 3) {
        s.smokeR = wheels["smoke_color"][0].get<int>();
        s.smokeG = wheels["smoke_color"][1].get<int>();
        s.smokeB = wheels["smoke_color"][2].get<int>();
    }

    const json toggles = j.value("toggles", json::object());
    for (int i = 0; i < 4; i++) s.neon[i] = false;
    if (toggles.contains("neon") && toggles["neon"].is_array() && toggles["neon"].size() == 4) {
        for (int i = 0; i < 4; i++) s.neon[i] = toggles["neon"][i].is_boolean() && toggles["neon"][i].get<bool>();
    }
    if (toggles.contains("neon_color") && toggles["neon_color"].is_array() && toggles["neon_color"].size() == 3) {
        s.neonR = toggles["neon_color"][0].get<int>();
        s.neonG = toggles["neon_color"][1].get<int>();
        s.neonB = toggles["neon_color"][2].get<int>();
    }
    s.xenon = toggles.value("xenon", false);
    s.xenonColor = getInt(toggles, "xenon_color", -1);
    s.turbo = toggles.value("turbo", false);
    s.windowTint = getInt(toggles, "window_tint", -1);
    s.livery = getInt(toggles, "livery", -1);
    s.livery2 = getInt(toggles, "livery2", -1);
}
