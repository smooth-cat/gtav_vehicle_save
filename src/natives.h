#pragma once
// native 封装
// 哈希全部来自 alloc8or GTA5 Native DB (legacy PC 哈希, SHV 会在运行时做版本翻译)
// Enhanced (DX12 版游戏) 上部分冷门 native 可能解析不到（SHV 返回空 handler，调用即崩），
// 所以捕获/应用类的封装统一走 requireNative() 做存在性检查：缺失 → 跳过 + 记日志。
#include "main.h"        // ScriptHookV SDK
#include "types.h"       // Vehicle/Ped/Hash/Vector3 等 SDK 类型
#include "nativeCaller.h"
#include "log.h"

namespace nat {

// ---------- SHV 导出探测 ----------
using SHVGetNativeHandlerFn = void* (*)(unsigned long long hash);

inline SHVGetNativeHandlerFn shvGetNativeHandler() {
    static SHVGetNativeHandlerFn fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE shv = GetModuleHandleA("ScriptHookV.dll");
        if (shv) fn = (SHVGetNativeHandlerFn)GetProcAddress(shv, "getNativeHandler");
        if (!fn) vlog::line("WARN: ScriptHookV.dll export 'getNativeHandler' not found");
        else vlog::line("SHV getNativeHandler export found");
    }
    return fn;
}

// native 是否存在（null handler 会崩，调用前必须检查）
inline bool nativeExists(UINT64 hash) {
    auto fn = shvGetNativeHandler();
    if (!fn) return true; // 无法验证时按存在处理（保持旧行为）
    return fn(hash) != nullptr;
}

// 存在性检查 + 首次缺失记日志
inline bool requireNative(UINT64 hash) {
    if (nativeExists(hash)) return true;
    static UINT64 lastMissing = 0;
    if (hash != lastMissing) {
        vlog::line("WARN: native missing, skipped: 0x%016llx", (unsigned long long)hash);
        lastMissing = hash;
    }
    return false;
}

// ---------- player / ped ----------
inline Player PLAYER_ID() { return invoke<Player>(0x4F8644AF03D0E0D6); }
inline Ped GET_PLAYER_PED(Player player) { return invoke<Ped>(0x43A66C31C68491C0, player); }
inline BOOL IS_PED_IN_ANY_VEHICLE(Ped ped, BOOL atGetIn) { return invoke<BOOL>(0x997ABD671D25CA0B, ped, atGetIn); }
inline Vehicle GET_VEHICLE_PED_IS_IN(Ped ped, BOOL includeEntering) { return invoke<Vehicle>(0x9A9112A0FE9A4713, ped, includeEntering); }

// ---------- entity ----------
inline Vector3 GET_ENTITY_COORDS(Entity entity, BOOL alive) { return invoke<Vector3>(0x3FEF770D40960D5A, entity, alive); }
inline Vector3 GET_ENTITY_FORWARD_VECTOR(Entity entity) { return invoke<Vector3>(0x0A794A5A57F8DF91, entity); }
inline float GET_ENTITY_HEADING(Entity entity) { return invoke<float>(0xE83D4F9BA2A38914, entity); }
inline Hash GET_ENTITY_MODEL(Entity entity) { return invoke<Hash>(0x9F47B058362C84B5, entity); }
inline BOOL DOES_ENTITY_EXIST(Entity entity) { return invoke<BOOL>(0x7239B21A38F536BA, entity); }
inline BOOL IS_ENTITY_A_MISSION_ENTITY(Entity entity) { return invoke<BOOL>(0x0A7B270912999B3C, entity); }
inline void SET_ENTITY_AS_MISSION_ENTITY(Entity entity, BOOL host, BOOL grab) { invoke<Void>(0xAD738C3085FE7E11, entity, host, grab); }
inline void SET_ENTITY_COORDS(Entity entity, float x, float y, float z, BOOL xAxis, BOOL yAxis, BOOL zAxis, BOOL clearArea) { invoke<Void>(0x06843DA7060A026B, entity, x, y, z, xAxis, yAxis, zAxis, clearArea); }
inline void SET_ENTITY_HEADING(Entity entity, float heading) { invoke<Void>(0x8E2530AA8ADA980E, entity, heading); }

// ---------- vehicle info (capture) ----------
inline int GET_VEHICLE_CLASS(Vehicle veh) { return invoke<int>(0x29439776AAA00A62, veh); }
inline const char* GET_VEHICLE_NUMBER_PLATE_TEXT(Vehicle veh) {
    if (!requireNative(0x7CE1CCB9B293020E)) return "";
    return invoke<const char*>(0x7CE1CCB9B293020E, veh);
}
inline void GET_VEHICLE_COLOURS(Vehicle veh, int* primary, int* secondary) {
    if (!requireNative(0xA19435F193E081AC)) { *primary = 0; *secondary = 0; return; }
    invoke<Void>(0xA19435F193E081AC, veh, primary, secondary);
}
inline void GET_VEHICLE_EXTRA_COLOURS(Vehicle veh, int* pearl, int* wheel) {
    if (!requireNative(0x3BC4245933A166F7)) { *pearl = 0; *wheel = 0; return; }
    invoke<Void>(0x3BC4245933A166F7, veh, pearl, wheel);
}
inline void GET_VEHICLE_EXTRA_COLOUR_5(Vehicle veh, int* color) { // 内饰色（输出指针参数）
    if (!requireNative(0x7D1464D472D32136)) { *color = 0; return; }
    invoke<Void>(0x7D1464D472D32136, veh, color);
}
inline void GET_VEHICLE_EXTRA_COLOUR_6(Vehicle veh, int* color) { // 仪表台色（输出指针参数）
    if (!requireNative(0xB7635E80A5C31BFF)) { *color = 0; return; }
    invoke<Void>(0xB7635E80A5C31BFF, veh, color);
}
inline int GET_VEHICLE_MOD_KIT(Vehicle veh) {
    if (!requireNative(0x6325D1A044AE510D)) return 0;
    return invoke<int>(0x6325D1A044AE510D, veh);
}
inline int GET_NUM_VEHICLE_MODS(Vehicle veh, int modType) {
    if (!requireNative(0xE38E9162A2500646)) return 0;
    return invoke<int>(0xE38E9162A2500646, veh, modType);
}
inline int GET_VEHICLE_MOD(Vehicle veh, int modType) {
    if (!requireNative(0x772960298DA26FDB)) return -1;
    return invoke<int>(0x772960298DA26FDB, veh, modType);
}
inline BOOL GET_VEHICLE_MOD_VARIATION(Vehicle veh, int modType) {
    if (!requireNative(0xB3924ECD70E095DC)) return FALSE;
    return invoke<BOOL>(0xB3924ECD70E095DC, veh, modType);
}
inline int GET_VEHICLE_LIVERY(Vehicle veh) {
    if (!requireNative(0x2BB9230590DA5E8A)) return -1;
    return invoke<int>(0x2BB9230590DA5E8A, veh);
}
inline int GET_VEHICLE_LIVERY2(Vehicle veh) {
    if (!requireNative(0x60190048C0764A26)) return -1;
    return invoke<int>(0x60190048C0764A26, veh);
}
inline int GET_VEHICLE_WINDOW_TINT(Vehicle veh) {
    if (!requireNative(0x0EE21293DAD47C95)) return -1;
    return invoke<int>(0x0EE21293DAD47C95, veh);
}
inline BOOL GET_VEHICLE_NEON_ENABLED(Vehicle veh, int index) {
    if (!requireNative(0x8C4B92553E4766A5)) return FALSE;
    return invoke<BOOL>(0x8C4B92553E4766A5, veh, index);
}
inline void GET_VEHICLE_NEON_COLOUR(Vehicle veh, int* r, int* g, int* b) {
    if (!requireNative(0x7619EEE8C886757F)) { *r = 255; *g = 255; *b = 255; return; }
    invoke<Void>(0x7619EEE8C886757F, veh, r, g, b);
}
inline void GET_VEHICLE_TYRE_SMOKE_COLOR(Vehicle veh, int* r, int* g, int* b) {
    if (!requireNative(0xB635392A4938B3C3)) { *r = 255; *g = 255; *b = 255; return; }
    invoke<Void>(0xB635392A4938B3C3, veh, r, g, b);
}
inline BOOL GET_VEHICLE_TYRES_CAN_BURST(Vehicle veh) {
    if (!requireNative(0x678B9BB8C3F58FEB)) return FALSE;
    return invoke<BOOL>(0x678B9BB8C3F58FEB, veh);
}
inline BOOL IS_TOGGLE_MOD_ON(Vehicle veh, int modType) {
    if (!requireNative(0x84B233A8C8FC8AE7)) return FALSE;
    return invoke<BOOL>(0x84B233A8C8FC8AE7, veh, modType);
}
inline BOOL IS_VEHICLE_EXTRA_TURNED_ON(Vehicle veh, int extraId) {
    if (!requireNative(0xD2E6822DBFD6C8BD)) return FALSE;
    return invoke<BOOL>(0xD2E6822DBFD6C8BD, veh, extraId);
}
inline BOOL DOES_EXTRA_EXIST(Vehicle veh, int extraId) {
    if (!requireNative(0x1262D55792428154)) return FALSE;
    return invoke<BOOL>(0x1262D55792428154, veh, extraId);
}
inline float GET_VEHICLE_ENVEFF_SCALE(Vehicle veh) {
    if (!requireNative(0xA82819CAC9C4C403)) return -1.0f;
    return invoke<float>(0xA82819CAC9C4C403, veh);
}
inline int GET_VEHICLE_WHEEL_TYPE(Vehicle veh) {
    if (!requireNative(0xB3ED1BFB4BE636DC)) return -1;
    return invoke<int>(0xB3ED1BFB4BE636DC, veh);
}
// 车牌样式（底色/边框 0-5；1 黄黑 2 黄蓝 0/3/4 白蓝 5 Yankton）
inline int GET_VEHICLE_NUMBER_PLATE_TEXT_INDEX(Vehicle veh) {
    if (!requireNative(0xF11BC2DD9A3E7195)) return -1;
    return invoke<int>(0xF11BC2DD9A3E7195, veh);
}
// 氙气灯颜色 0-12；255 = 未设置（需先开氙气）
inline int GET_VEHICLE_XENON_LIGHT_COLOR_INDEX(Vehicle veh) {
    if (!requireNative(0x3DFF319A831E0CDB)) return -1;
    return invoke<int>(0x3DFF319A831E0CDB, veh);
}
// 敞篷顶篷状态：0=关 1=降下中 2=开 3=升起中
inline int GET_CONVERTIBLE_ROOF_STATE(Vehicle veh) {
    if (!requireNative(0xF8C397922FC03F41)) return -1;
    return invoke<int>(0xF8C397922FC03F41, veh);
}
inline BOOL IS_VEHICLE_A_CONVERTIBLE(Vehicle veh, BOOL checkRoofExtras) {
    if (!requireNative(0x52F357A30698BCCE)) return FALSE;
    return invoke<BOOL>(0x52F357A30698BCCE, veh, checkRoofExtras);
}
inline BOOL GET_DRIFT_TYRES_SET(Vehicle veh) {
    if (!requireNative(0x2F5A72430E78C8D3)) return FALSE;
    return invoke<BOOL>(0x2F5A72430E78C8D3, veh);
}

// ---------- vehicle apply (spawn / sync) ----------
inline void SET_VEHICLE_COLOURS(Vehicle veh, int primary, int secondary) { if (requireNative(0x4F1D4BE3A7F24601)) invoke<Void>(0x4F1D4BE3A7F24601, veh, primary, secondary); }
inline void SET_VEHICLE_EXTRA_COLOURS(Vehicle veh, int pearl, int wheel) { if (requireNative(0x2036F561ADD12E33)) invoke<Void>(0x2036F561ADD12E33, veh, pearl, wheel); }
inline void SET_VEHICLE_EXTRA_COLOUR_5(Vehicle veh, int color) { if (requireNative(0xF40DD601A65F7F19)) invoke<Void>(0xF40DD601A65F7F19, veh, color); }
inline void SET_VEHICLE_EXTRA_COLOUR_6(Vehicle veh, int color) { if (requireNative(0x6089CDF6A57F326C)) invoke<Void>(0x6089CDF6A57F326C, veh, color); }
inline void SET_VEHICLE_MOD_KIT(Vehicle veh, int modKit) { if (requireNative(0x1F2AA07F00B3217A)) invoke<Void>(0x1F2AA07F00B3217A, veh, modKit); }
inline void SET_VEHICLE_MOD(Vehicle veh, int modType, int modIndex, BOOL customTires) { if (requireNative(0x6AF0636DDEDCB6DD)) invoke<Void>(0x6AF0636DDEDCB6DD, veh, modType, modIndex, customTires); }
inline void SET_VEHICLE_LIVERY(Vehicle veh, int livery) { if (requireNative(0x60BF608F1B8CD1B6)) invoke<Void>(0x60BF608F1B8CD1B6, veh, livery); }
inline void SET_VEHICLE_LIVERY2(Vehicle veh, int livery) { if (requireNative(0xA6D3A8750DC73270)) invoke<Void>(0xA6D3A8750DC73270, veh, livery); }
inline void SET_VEHICLE_WINDOW_TINT(Vehicle veh, int tint) { if (requireNative(0x57C51E6BAD752696)) invoke<Void>(0x57C51E6BAD752696, veh, tint); }
inline void SET_VEHICLE_NEON_ENABLED(Vehicle veh, int index, BOOL toggle) { if (requireNative(0x2AA720E4287BF269)) invoke<Void>(0x2AA720E4287BF269, veh, index, toggle); }
inline void SET_VEHICLE_NEON_COLOUR(Vehicle veh, int r, int g, int b) { if (requireNative(0x8E0A582209A62695)) invoke<Void>(0x8E0A582209A62695, veh, r, g, b); }
inline void SET_VEHICLE_TYRE_SMOKE_COLOR(Vehicle veh, int r, int g, int b) { if (requireNative(0xB5BA80F839791C0F)) invoke<Void>(0xB5BA80F839791C0F, veh, r, g, b); }
inline void SET_VEHICLE_TYRES_CAN_BURST(Vehicle veh, BOOL toggle) { if (requireNative(0xEB9DC3C7D8596C46)) invoke<Void>(0xEB9DC3C7D8596C46, veh, toggle); }
inline void TOGGLE_VEHICLE_MOD(Vehicle veh, int modType, BOOL toggle) { if (requireNative(0x2A1F4F37F95BAD08)) invoke<Void>(0x2A1F4F37F95BAD08, veh, modType, toggle); }
inline void SET_VEHICLE_EXTRA(Vehicle veh, int extraId, BOOL disabled) { if (requireNative(0x7EE3A3C5E4A40CC9)) invoke<Void>(0x7EE3A3C5E4A40CC9, veh, extraId, disabled); }
inline void SET_VEHICLE_ENVEFF_SCALE(Vehicle veh, float fade) { if (requireNative(0x3AFDC536C3D01674)) invoke<Void>(0x3AFDC536C3D01674, veh, fade); }
inline void SET_VEHICLE_WHEEL_TYPE(Vehicle veh, int wheelType) { if (requireNative(0x487EB21CC7295BA1)) invoke<Void>(0x487EB21CC7295BA1, veh, wheelType); }
inline void SET_VEHICLE_NUMBER_PLATE_TEXT(Vehicle veh, const char* text) { if (requireNative(0x95A88F0B409CDA47)) invoke<Void>(0x95A88F0B409CDA47, veh, text); }
inline void SET_VEHICLE_NUMBER_PLATE_TEXT_INDEX(Vehicle veh, int plateIndex) { if (requireNative(0x9088EB5A43FFB0A1)) invoke<Void>(0x9088EB5A43FFB0A1, veh, plateIndex); }
inline void SET_VEHICLE_XENON_LIGHT_COLOR_INDEX(Vehicle veh, int colorIndex) { if (requireNative(0xE41033B25D003A07)) invoke<Void>(0xE41033B25D003A07, veh, colorIndex); }
inline void RAISE_CONVERTIBLE_ROOF(Vehicle veh, BOOL instantly) { if (requireNative(0x8F5FB35D7E88FC70)) invoke<Void>(0x8F5FB35D7E88FC70, veh, instantly); }
inline void LOWER_CONVERTIBLE_ROOF(Vehicle veh, BOOL instantly) { if (requireNative(0xDED51F703D0FA83D)) invoke<Void>(0xDED51F703D0FA83D, veh, instantly); }
inline void SET_DRIFT_TYRES(Vehicle veh, BOOL toggle) { if (requireNative(0x5AC79C98C5C17F05)) invoke<Void>(0x5AC79C98C5C17F05, veh, toggle); }

// ---------- vehicle state ----------
inline void SET_VEHICLE_ENGINE_ON(Vehicle veh, BOOL value, BOOL instantly, BOOL disableAutoStart) { invoke<Void>(0x2497C4717C8B881E, veh, value, instantly, disableAutoStart); }
inline BOOL GET_IS_VEHICLE_ENGINE_RUNNING(Vehicle veh) { return invoke<BOOL>(0xAE31E7DF9B5B132E, veh); }
inline void SET_VEHICLE_DOORS_LOCKED(Vehicle veh, int lockStatus) { invoke<Void>(0xB664292EAECF7FA6, veh, lockStatus); }
inline void SET_VEHICLE_ON_GROUND_PROPERLY(Vehicle veh, BOOL p1) { invoke<Void>(0x49733E92263139D1, veh, p1); }
inline void SET_VEHICLE_DIRT_LEVEL(Vehicle veh, float dirt) { invoke<Void>(0x79D3B596FE44EE8B, veh, dirt); }
inline void SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER(Vehicle veh, BOOL owned) { invoke<Void>(0x2B5F9D2AF1F1722D, veh, owned); }
inline void SET_VEHICLE_FIXED(Vehicle veh) { invoke<Void>(0x115722B1B9C14C1C, veh); }
inline void DELETE_VEHICLE(Vehicle* vehicle) { invoke<Void>(0xEA386986E786A54F, vehicle); } // 传指针！native 会清零句柄
inline Vehicle GET_CLOSEST_VEHICLE(float x, float y, float z, float radius, Hash modelHash, int flags) { return invoke<Vehicle>(0xF73EB622C4F1689B, x, y, z, radius, modelHash, flags); }

// ---------- streaming ----------
inline void REQUEST_MODEL(Hash model) { invoke<Void>(0x963D27A58DF860AC, model); }
inline BOOL HAS_MODEL_LOADED(Hash model) { return invoke<BOOL>(0x98A4EB5D89A0C952, model); }
inline void SET_MODEL_AS_NO_LONGER_NEEDED(Hash model) { invoke<Void>(0xE532F5D78798DAAB, model); }
inline Vehicle CREATE_VEHICLE(Hash model, float x, float y, float z, float heading, BOOL isNetwork, BOOL bScriptHostVeh, BOOL p7) {
    return invoke<Vehicle>(0xAF35D0D2583051B0, model, x, y, z, heading, isNetwork, bScriptHostVeh, p7);
}

// ---------- world ----------
inline BOOL GET_GROUND_Z_FOR_3D_COORD(float x, float y, float z, float* groundZ, BOOL ignoreWater) { return invoke<BOOL>(0xC906A7DAB05C8D2B, x, y, z, groundZ, ignoreWater, FALSE); }
inline BOOL GET_WATER_HEIGHT(float x, float y, float z, float* height) { return invoke<BOOL>(0xF6829842C06AE524, x, y, z, height); }
inline Interior GET_INTERIOR_AT_COORDS(float x, float y, float z) { return invoke<Interior>(0xB0F7F8663821D9C3, x, y, z); }
inline void GET_MODEL_DIMENSIONS(Hash model, Vector3* minimum, Vector3* maximum) { invoke<Void>(0x03E8D3D5F549087A, model, minimum, maximum); }
// 兜底落点：玩家附近"安全可站立点"（PATH 域，onlyOnPavement=只找人行道）
inline BOOL GET_SAFE_COORD_FOR_PED(float x, float y, float z, BOOL onlyOnPavement, Vector3* outPosition, int flags) {
    if (!requireNative(0xB61C8E878A4199CA)) return FALSE;
    return invoke<BOOL>(0xB61C8E878A4199CA, x, y, z, onlyOnPavement, outPosition, flags);
}
// 兜底落点：最近路节点（nodeType=1 车行道；常用参数 (1, 3.0, 0)）
inline BOOL GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(float x, float y, float z, Vector3* outPosition, float* outHeading, int nodeType, float p6, float p7) {
    if (!requireNative(0xFF071FB798B803B0)) return FALSE;
    return invoke<BOOL>(0xFF071FB798B803B0, x, y, z, outPosition, outHeading, nodeType, p6, p7);
}

// ---------- decorator ----------
inline void DECOR_REGISTER(const char* name, int type) { invoke<Void>(0x9FD90732F56403CE, name, type); }
inline BOOL DECOR_IS_REGISTERED_AS_TYPE(const char* name, int type) { return invoke<BOOL>(0x4F14F9F870D6FBC8, name, type); }
inline BOOL DECOR_SET_INT(Entity entity, const char* name, int value) { return invoke<BOOL>(0x0CE3AA5E1CA19E10, entity, name, value); }
inline int DECOR_GET_INT(Entity entity, const char* name) { return invoke<int>(0xA06C969B02A97298, entity, name); }
inline BOOL DECOR_EXIST_ON(Entity entity, const char* name) { return invoke<BOOL>(0x05661B80A8C9165F, entity, name); }
inline void DECOR_REMOVE(Entity entity, const char* name) { invoke<Void>(0x00EE9F297C738720, entity, name); }

// ---------- HUD / text ----------
inline void BEGIN_TEXT_COMMAND_DISPLAY_TEXT(const char* gxtLabel) { invoke<Void>(0x25FBB336DF1804CB, gxtLabel); }
inline void ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(const char* text) { invoke<Void>(0x6C188BE134E074AA, text); }
inline void END_TEXT_COMMAND_DISPLAY_TEXT(float x, float y, int p2) { invoke<Void>(0xCD015E5BB0D96A57, x, y, p2); }
inline void SET_TEXT_FONT(int fontType) { invoke<Void>(0x66E0276CC5F6B9DA, fontType); }
inline void SET_TEXT_SCALE(float scale, float size) { invoke<Void>(0x07C837F9A01C34C9, scale, size); }
inline void SET_TEXT_COLOUR(int r, int g, int b, int a) { invoke<Void>(0xBE6B23FFA53FB442, r, g, b, a); }
inline void SET_TEXT_OUTLINE() { invoke<Void>(0x2513DFB0FB8400FE); }
inline const char* GET_DISPLAY_NAME_FROM_VEHICLE_MODEL(Hash modelHash) {
    if (!requireNative(0xB215AAC32D25D019)) return "";
    return invoke<const char*>(0xB215AAC32D25D019, modelHash);
}
inline const char* GET_FILENAME_FOR_AUDIO_CONVERSATION(const char* labelName) {
    if (!requireNative(0x7B5280EBA9840C72)) return labelName;
    return invoke<const char*>(0x7B5280EBA9840C72, labelName);
}

// ---------- HUD feed（游戏右上角通知，toast 走这里） ----------
inline void BEGIN_TEXT_COMMAND_THEFEED_POST(const char* gxtLabel) { invoke<Void>(0x202709F4C58A0424, gxtLabel); }
inline void END_TEXT_COMMAND_THEFEED_POST_TICKER(BOOL blink, BOOL p1) { invoke<Void>(0x2ED7843F8F801023, blink, p1); }

// ---------- 原生绘制菜单（DX11/DX12 通吃） ----------
inline void DRAW_RECT(float x, float y, float width, float height, int r, int g, int b, int a, BOOL p8) { invoke<Void>(0x3A618A217E5154F0, x, y, width, height, r, g, b, a, p8); }
inline void SET_TEXT_CENTRE(BOOL align) { invoke<Void>(0xC02F4DBFB51D988B, align); }

// ---------- 原生屏幕键盘（名称输入） ----------
inline void DISPLAY_ONSCREEN_KEYBOARD(int keyboardType, const char* windowTitle, const char* p2, const char* defaultText,
    const char* defaultConcat1, const char* defaultConcat2, const char* defaultConcat3, int maxInputLength) {
    invoke<Void>(0x00DC833F2568DBF6, keyboardType, windowTitle, p2, defaultText, defaultConcat1, defaultConcat2, defaultConcat3, maxInputLength);
}
inline int UPDATE_ONSCREEN_KEYBOARD() { return invoke<int>(0x0CF2B696BBF945AE); } // 0=进行中 1=完成 2/3=取消
inline const char* GET_ONSCREEN_KEYBOARD_RESULT() { return invoke<const char*>(0x8362B09B91893647); }
inline void CANCEL_ONSCREEN_KEYBOARD() { invoke<Void>(0x58A39BE597CE99CD); }

// ---------- money（单机加钱：现金是 stat，SP0/1/2_TOTAL_CASH = Michael/Franklin/Trevor） ----------
inline Hash GET_HASH_KEY(const char* name) { return invoke<Hash>(0xD24D37CC275948CC, name); }
inline BOOL STAT_GET_INT(Hash statHash, int* outValue, int p2) {
    if (!requireNative(0x767FBC2AC802EF3D)) { *outValue = 0; return FALSE; }
    return invoke<BOOL>(0x767FBC2AC802EF3D, statHash, outValue, p2);
}
inline BOOL STAT_SET_INT(Hash statHash, int value, BOOL save) {
    if (!requireNative(0xB3271D7AB655B441)) return FALSE;
    return invoke<BOOL>(0xB3271D7AB655B441, statHash, value, save);
}

// ---------- misc guards ----------
inline BOOL GET_IS_LOADING_SCREEN_ACTIVE() { return invoke<BOOL>(0x10D0A8F259E93EC9); }
inline BOOL NETWORK_IS_SESSION_STARTED() { return invoke<BOOL>(0x9DE624D2FC4B603F); }
inline void SET_PLAYER_CONTROL(Player player, BOOL hasControl, int flags) { invoke<Void>(0x8D32347D6D4C40A2, player, hasControl, flags); }

// ---------- 输入屏蔽（菜单打开期间防误触，均只维持一帧，需每帧调用） ----------
// index: 0=玩家控制 2=前端控制；control 27 = INPUT_PHONE（默认键 ↑ 方向键 / 滚轮按下 → 打开手机）
inline void DISABLE_CONTROL_ACTION(int index, int control, BOOL disable) {
    invoke<Void>(0xFE99B66D079CF6BC, index, control, disable);
}
// 屏蔽本帧前端响应（防 Esc 打开暂停菜单）
inline void DISABLE_FRONTEND_THIS_FRAME() { invoke<Void>(0x6D3465A73092F0E6); }

// ---------- 鼠标输入（菜单鼠标支持，组 0 = 玩家控制组） ----------
// control 237=INPUT_CURSOR_ACCEPT(左键) 238=INPUT_CURSOR_CANCEL(右键)
//         239/240=INPUT_CURSOR_X/Y(0..1 绝对位置, (0,0)=左上) 241/242=滚轮上/下
// 光标位置读普通变体即可（LemonUI 同方案）；点击/滚轮读 DISABLED 变体——
// 控件被禁用时也有效，严格优于普通变体（两种状态下都返回真实输入）
inline float GET_CONTROL_NORMAL(int index, int control) { return invoke<float>(0xEC3C9B8D5327B563, index, control); }
inline BOOL IS_DISABLED_CONTROL_JUST_PRESSED(int index, int control) { return invoke<BOOL>(0x91AEF906BCA88877, index, control); }
// 本帧显示原生前端光标（HUD 组；前端层绘制在 HUD 之上，不叠加我们的菜单画面）。
// 不在 SDK natives.h 中，哈希来自 alloc8or Native DB；冷门 native 按 requireNative 兜底
inline void SET_MOUSE_CURSOR_THIS_FRAME() { if (requireNative(0xAAE7CE1D63167423)) invoke<Void>(0xAAE7CE1D63167423); }

} // namespace nat
