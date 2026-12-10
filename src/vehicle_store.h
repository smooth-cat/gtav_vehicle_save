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
    bool flushActive();             // 写回当前列表文件；失败时置脏标记（isDirty）
    bool isDirty() const { return m_dirty; }
    // 刚切换到兜底目录时置位一次（UI 层消费后弹提示）
    bool consumeFallbackNotice() { bool v = m_fallbackNotice; m_fallbackNotice = false; return v; }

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

    // 固定车辆（"装备栏"，与"所有车辆"=仓库相对）：每列表独立，数组顺序即槽位顺序
    const std::vector<int>& pinnedIds() const { return m_pinned; }
    bool isPinned(int id) const;
    bool pin(int id);    // 追加到固定栏末尾（不存在或已固定返回 false）
    bool unpin(int id);  // 移出固定栏（只移出，不删条目；未固定返回 false）
    bool movePinned(int id, int delta); // 在固定栏内上移/下移（delta=-1 上移、+1 下移；与相邻槽位交换）

    // 列表管理
    const std::vector<ListMeta>& lists() const { return m_lists; }
    int activeListId() const { return m_activeListId; }
    std::string activeListName() const;
    bool switchList(int id);
    int createList(const std::string& name);
    bool deleteList(int id);
    bool renameList(int id, const std::string& name);

    // 兜底目录感知（%LOCALAPPDATA%）
    std::string listFilePath(int id) const;

private:
    std::string basePath() const;   // 当前数据目录（主目录或兜底目录）
    bool writeListFile(int listId, const std::vector<Entry>& entries);
    bool readListFile(int listId, std::vector<Entry>& out);
    bool writeIndex();
    bool writeConfig();
    void trySwitchToFallback();     // 主目录连续写失败 → 切到 %LOCALAPPDATA% 并复制数据

    std::vector<Entry> m_entries;
    std::vector<int> m_pinned;      // 固定车辆槽位（条目 id，顺序=槽位顺序；仅激活列表）
    std::vector<ListMeta> m_lists;
    int m_activeListId = 0;
    int m_nextEntryId = 1;
    int m_nextListId = 1;
    bool m_nameDisplay = true;

    bool m_dirty = false;           // 上次 flush 失败，待重试
    int m_consecWriteFail = 0;      // 连续写失败次数（触发兜底切换）
    bool m_fallbackActive = false;  // 是否已切换到 %LOCALAPPDATA% 兜底目录
    std::string m_fallbackDir;      // 兜底目录完整路径
    bool m_fallbackNotice = false;  // 待 UI 提示"已切换兜底目录"
};
