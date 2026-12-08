#include "vehicle_store.h"
#include "snapshot_json.h"
#include "util.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <sstream>
#include <algorithm>

using nlohmann::json;

std::string VehicleStore::basePath() const { return util::baseDir(); }

static std::string listFilePath(int id) {
    return util::baseDir() + "\\lists\\" + std::to_string(id) + ".json";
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

void VehicleStore::flushActive() {
    writeListFile(m_activeListId, m_entries);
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
            flushActive();
            return true;
        }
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
