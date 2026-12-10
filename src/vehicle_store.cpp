#include "vehicle_store.h"
#include "snapshot_json.h"
#include "util.h"
#include "log.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <sstream>
#include <algorithm>

using nlohmann::json;

// 主目录连续写失败次数达到该值 → 切换 %LOCALAPPDATA% 兜底目录
static const int kFallbackAfterFails = 10;
// 兜底标记文件（写回主目录，下次启动直接用兜底目录）
static const char* kFallbackMarker = "\\use_fallback.txt";

std::string VehicleStore::basePath() const {
    if (m_fallbackActive && !m_fallbackDir.empty()) return m_fallbackDir;
    return util::baseDir();
}

// 兜底目录感知的列表文件路径（走 basePath()：主目录或 %LOCALAPPDATA% 兜底）
std::string VehicleStore::listFilePath(int id) const {
    return basePath() + "\\lists\\" + std::to_string(id) + ".json";
}

bool VehicleStore::readListFile(int listId, std::vector<Entry>& out) {
    std::string data;
    if (!util::readFile(listFilePath(listId), data)) return false;
    try {
        json j = json::parse(data);
        m_nextEntryId = std::max(m_nextEntryId, j.value("next_id", 1));
        for (auto& e : j["vehicles"]) {
            Entry entry;
            entry.id = e.value("id", 0);
            entry.name = e.value("name", std::string());
            if (e.contains("snapshot"))
                entry.snap = e["snapshot"].get<VehicleSnapshot>(); // 快照嵌套在 snapshot 字段下
            else
                entry.snap = e.get<VehicleSnapshot>(); // 兼容旧的扁平结构
            if (e.contains("last_pos") && e["last_pos"].is_array() && e["last_pos"].size() == 3) {
                entry.lastX = e["last_pos"][0]; entry.lastY = e["last_pos"][1]; entry.lastZ = e["last_pos"][2];
                entry.lastValid = true;
            }
            m_nextEntryId = std::max(m_nextEntryId, entry.id + 1);
            out.push_back(std::move(entry));
        }
        // 固定车辆槽位（缺字段 = 空，旧文件天然兼容）；只保留仍存在的条目 id（防手改/损坏）
        m_pinned.clear();
        if (j.contains("pinned") && j["pinned"].is_array()) {
            for (auto& p : j["pinned"]) {
                if (!p.is_number_integer()) continue;
                int pid = p.get<int>();
                for (auto& e2 : out) if (e2.id == pid) { m_pinned.push_back(pid); break; }
            }
        }
        return true;
    } catch (...) {
        // 备份损坏文件，从空列表启动
        std::string bak = listFilePath(listId) + ".bak";
        MoveFileW(util::utf8ToWide(listFilePath(listId)).c_str(), util::utf8ToWide(bak).c_str());
        return false;
    }
}

bool VehicleStore::writeListFile(int listId, const std::vector<Entry>& entries) {
    json j;
    j["version"] = 1;
    j["next_id"] = m_nextEntryId;
    json arr = json::array();
    for (auto& e : entries) {
        json je;
        je["id"] = e.id;
        je["name"] = e.name;
        je["snapshot"] = e.snap;
        if (e.lastValid)
            je["last_pos"] = { e.lastX, e.lastY, e.lastZ };
        arr.push_back(je);
    }
    j["vehicles"] = arr;
    j["pinned"] = m_pinned; // 固定槽位（数组顺序=槽位顺序）；writeListFile 仅对激活列表调用
    return util::writeFileAtomic(listFilePath(listId), j.dump(2));
}

bool VehicleStore::writeIndex() {
    json j;
    j["version"] = 1;
    j["next_list"] = m_nextListId;
    json arr = json::array();
    for (auto& l : m_lists) {
        arr.push_back({ {"id", l.id}, {"name", l.name}, {"created", l.created} });
    }
    j["lists"] = arr;
    return util::writeFileAtomic(basePath() + "\\lists.json", j.dump(2));
}

bool VehicleStore::writeConfig() {
    json j;
    j["version"] = 1;
    j["active_list"] = m_activeListId;
    j["show_vehicle_name"] = m_nameDisplay;
    return util::writeFileAtomic(basePath() + "\\config.json", j.dump(2));
}

bool VehicleStore::load() {
    // 上次会话若已切到兜底目录，则本次直接沿用（主目录读得到标记就跟随）
    {
        std::string marker;
        if (util::readFile(util::baseDir() + kFallbackMarker, marker)) {
            std::string fb = util::trim(marker);
            if (!fb.empty()) {
                m_fallbackActive = true;
                m_fallbackDir = fb;
                vlog::line("store: fallback marker found, using %s", fb.c_str());
            }
        }
    }
    vlog::line("store base dir: %s", basePath().c_str());

    util::ensureDir(basePath());
    util::ensureDir(basePath() + "\\lists");

    // 列表索引
    std::string data;
    if (util::readFile(basePath() + "\\lists.json", data)) {
        try {
            json j = json::parse(data);
            m_nextListId = std::max(m_nextListId, j.value("next_list", 1));
            for (auto& l : j["lists"]) {
                ListMeta m;
                m.id = l.value("id", 0);
                m.name = l.value("name", std::string());
                m.created = l.value("created", std::string());
                m_nextListId = std::max(m_nextListId, m.id + 1);
                m_lists.push_back(std::move(m));
            }
        } catch (...) {}
    }

    // 设置
    if (util::readFile(basePath() + "\\config.json", data)) {
        try {
            json j = json::parse(data);
            m_activeListId = j.value("active_list", 0);
            m_nameDisplay = j.value("show_vehicle_name", true);
        } catch (...) {}
    }

    // 没有任何列表 → 建"默认列表"
    if (m_lists.empty()) {
        ListMeta m;
        m.id = m_nextListId++;
        m.name = "默认列表";
        m.created = util::nowTimestamp();
        m_lists.push_back(m);
        m_activeListId = m.id;
        writeIndex();
    }

    // 激活列表不存在则回退第一个
    bool found = false;
    for (auto& l : m_lists) if (l.id == m_activeListId) { found = true; break; }
    if (!found) m_activeListId = m_lists.front().id;

    m_entries.clear();
    readListFile(m_activeListId, m_entries);
    return true;
}

bool VehicleStore::flushActive() {
    bool ok = false;
    try {
        ok = writeListFile(m_activeListId, m_entries);
    } catch (const std::exception& e) {
        vlog::line("flushActive exception: %s", e.what());
    } catch (...) {
        vlog::line("flushActive exception (unknown)");
    }
    if (ok) {
        m_dirty = false;
        m_consecWriteFail = 0;
        return true;
    }
    m_dirty = true;
    if (++m_consecWriteFail >= kFallbackAfterFails && !m_fallbackActive)
        trySwitchToFallback();
    return false;
}

void VehicleStore::trySwitchToFallback() {
    std::string lad = util::localAppDataDir();
    if (lad.empty()) {
        vlog::line("store: %d consecutive write fails, but LOCALAPPDATA unavailable, keep retrying primary",
            m_consecWriteFail);
        return;
    }
    std::string fb = lad + "\\VehicleSave";
    vlog::line("store: %d consecutive write fails on primary, switching to fallback: %s",
        m_consecWriteFail, fb.c_str());
    util::ensureDir(fb);
    util::ensureDir(fb + "\\lists");

    // 复制现有数据（主目录读取通常仍可用）
    auto copyOne = [&](const std::string& rel) {
        std::string data;
        if (!util::readFile(util::baseDir() + rel, data)) return;
        if (!util::writeFileAtomic(fb + rel, data))
            vlog::line("store: fallback copy failed: %s", rel.c_str());
    };
    copyOne("\\lists.json");
    copyOne("\\config.json");
    {
        WIN32_FIND_DATAW fd{};
        std::wstring pattern = util::utf8ToWide(util::baseDir() + "\\lists\\*.json");
        HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::string name = util::wideToUtf8(fd.cFileName);
                std::string data;
                if (util::readFile(util::baseDir() + "\\lists\\" + name, data))
                    if (!util::writeFileAtomic(fb + "\\lists\\" + name, data))
                        vlog::line("store: fallback copy failed: lists\\%s", name.c_str());
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }

    m_fallbackActive = true;
    m_fallbackDir = fb;
    m_consecWriteFail = 0;
    m_fallbackNotice = true;
    // 在主目录留标记，下次启动直接沿用兜底目录
    util::writeFileAtomic(util::baseDir() + kFallbackMarker, fb);
    vlog::line("store: fallback active. 本次会话数据将写入该目录，请留意 toast 提示");
}

const VehicleStore::Entry* VehicleStore::findById(int id) const {
    for (auto& e : m_entries) if (e.id == id) return &e;
    return nullptr;
}

int VehicleStore::addEntry(const std::string& name, const VehicleSnapshot& snap) {
    // 同名自动加序号
    std::string finalName = name;
    for (int n = 2;; n++) {
        bool clash = false;
        for (auto& e : m_entries) if (e.name == finalName) { clash = true; break; }
        if (!clash) break;
        finalName = name + " " + std::to_string(n);
    }
    Entry e;
    e.id = m_nextEntryId++;
    e.name = finalName;
    e.snap = snap;
    m_entries.push_back(std::move(e));
    flushActive();
    return m_entries.back().id;
}

bool VehicleStore::removeById(int id) {
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        if (it->id == id) {
            m_entries.erase(it);
            // 条目删除 → 同步移出固定栏
            m_pinned.erase(std::remove(m_pinned.begin(), m_pinned.end(), id), m_pinned.end());
            flushActive();
            return true;
        }
    }
    return false;
}

// ---------- 固定车辆（装备栏） ----------

bool VehicleStore::isPinned(int id) const {
    for (int p : m_pinned) if (p == id) return true;
    return false;
}

bool VehicleStore::pin(int id) {
    if (!findById(id) || isPinned(id)) return false;
    m_pinned.push_back(id);
    flushActive();
    return true;
}

bool VehicleStore::unpin(int id) {
    for (auto it = m_pinned.begin(); it != m_pinned.end(); ++it) {
        if (*it == id) {
            m_pinned.erase(it);
            flushActive();
            return true;
        }
    }
    return false;
}

bool VehicleStore::movePinned(int id, int delta) {
    if (delta == 0) return false;
    for (auto it = m_pinned.begin(); it != m_pinned.end(); ++it) {
        if (*it != id) continue;
        int idx = (int)(it - m_pinned.begin());
        int dst = idx + delta;
        if (dst < 0 || dst >= (int)m_pinned.size()) return false; // 已在顶/底
        std::swap(m_pinned[idx], m_pinned[dst]);
        flushActive();
        return true;
    }
    return false;
}

bool VehicleStore::renameById(int id, const std::string& name) {
    for (auto& e : m_entries) if (e.id == id) {
        // 保留原条目做序号判定（自己除外）
        std::string finalName = name;
        for (int n = 2;; n++) {
            bool clash = false;
            for (auto& o : m_entries) if (o.id != id && o.name == finalName) { clash = true; break; }
            if (!clash) break;
            finalName = name + " " + std::to_string(n);
        }
        e.name = finalName;
        flushActive();
        return true;
    }
    return false;
}

void VehicleStore::setLastPos(int id, float x, float y, float z, bool flush) {
    for (auto& e : m_entries) if (e.id == id) {
        e.lastX = x; e.lastY = y; e.lastZ = z; e.lastValid = true;
        if (flush) flushActive();
        return;
    }
}

std::string VehicleStore::activeListName() const {
    for (auto& l : m_lists) if (l.id == m_activeListId) return l.name;
    return {};
}

bool VehicleStore::switchList(int id) {
    if (id == m_activeListId) return true;
    bool found = false;
    for (auto& l : m_lists) if (l.id == id) { found = true; break; }
    if (!found) return false;
    flushActive();
    m_activeListId = id;
    m_entries.clear();
    readListFile(id, m_entries);
    writeConfig();
    return true;
}

int VehicleStore::createList(const std::string& name) {
    ListMeta m;
    m.id = m_nextListId++;
    m.name = name.empty() ? ("列表 " + std::to_string(m.id)) : name;
    m.created = util::nowTimestamp();
    m_lists.push_back(m);
    writeIndex();
    return m.id;
}

bool VehicleStore::deleteList(int id) {
    if (m_lists.size() <= 1) return false; // 至少保留一个列表
    for (auto it = m_lists.begin(); it != m_lists.end(); ++it) {
        if (it->id == id) {
            m_lists.erase(it);
            if (id == m_activeListId) {
                m_activeListId = m_lists.front().id;
                m_entries.clear();
                readListFile(m_activeListId, m_entries);
            }
            writeIndex();
            writeConfig();
            DeleteFileW(util::utf8ToWide(listFilePath(id)).c_str());
            return true;
        }
    }
    return false;
}

bool VehicleStore::renameList(int id, const std::string& name) {
    for (auto& l : m_lists) if (l.id == id) {
        l.name = name.empty() ? l.name : name;
        writeIndex();
        return true;
    }
    return false;
}
