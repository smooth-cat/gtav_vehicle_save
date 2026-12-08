#pragma once
#include "snapshot.h"
#include <vector>
#include <string>
#include <optional>

// 列表存储：lists.json（索引）+ lists/<id>.json（每个列表一份）+ config.json（设置）
// 所有变更立即原子写盘
class VehicleStore {
public:
    struct Entry {
        int id = 0;
        std::string name;
        VehicleSnapshot snap;
        float lastX = 0, lastY = 0, lastZ = 0; // 最后已知位置（尽力而为，用于跨会话找回旧车）
        bool lastValid = false;
    };
    struct ListMeta { int id = 0; std::string name; std::string created; };

    bool load();                    // 全量加载（lists.json + config.json + 激活列表）
    void flushActive();             // 写回当前列表文件

    // 条目（针对当前激活列表）
    std::vector<Entry>& entries() { return m_entries; }
    const std::vector<Entry>& entries() const { return m_entries; }
    const Entry* findById(int id) const;
    int addEntry(const std::string& name, const VehicleSnapshot& snap); // 分配 id，自动处理同名序号
    bool removeById(int id);
    bool renameById(int id, const std::string& name);
    void setLastPos(int id, float x, float y, float z, bool flush); // 内存更新；flush=true 时写盘
    void setNameDisplay(bool v) { m_nameDisplay = v; writeConfig(); }
    bool nameDisplay() const { return m_nameDisplay; }

    // 列表管理
    const std::vector<ListMeta>& lists() const { return m_lists; }
    int activeListId() const { return m_activeListId; }
    std::string activeListName() const;
    bool switchList(int id);
    int createList(const std::string& name);
    bool deleteList(int id);
    bool renameList(int id, const std::string& name);

private:
    std::string basePath() const;   // <游戏目录>/VehicleSave
    bool writeListFile(int listId, const std::vector<Entry>& entries);
    bool readListFile(int listId, std::vector<Entry>& out);
    bool writeIndex();
    bool writeConfig();

    std::vector<Entry> m_entries;
    std::vector<ListMeta> m_lists;
    int m_activeListId = 0;
    int m_nextEntryId = 1;
    int m_nextListId = 1;
    bool m_nameDisplay = true;
};
