/*
 * Copyright (C) 2016-2026 AzerothCore <http://www.azerothcore.org/>
 * Licensed under the AGPL v3 license.
 */

#include "GlobalScalingLoot.hpp"
#include "DatabaseEnv.h"
#include "DBCStores.h"
#include "ObjectMgr.h"
#include "World.h"
#include "Map.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Cell.h"
#include "CellImpl.h"
#include "Mail.h"
#include "Log.h"
#include "Random.h"
#include "WorldSession.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <functional>
#include <list>
#include <map>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace Acore::ChatCommands;

namespace
{
    class GlobalScalingLootBasicEvent : public BasicEvent
    {
    public:
        GlobalScalingLootBasicEvent(std::function<void()> callback, std::function<void()> abortCallback = nullptr)
            : _callback(std::move(callback)), _abortCallback(std::move(abortCallback)) {}

        bool Execute(uint64, uint32) override
        {
            if (_callback)
                _callback();
            return true;
        }

        void Abort(uint64) override
        {
            if (_abortCallback)
                _abortCallback();
        }

        bool IsDeletable() const override { return true; }

    private:
        std::function<void()> _callback;
        std::function<void()> _abortCallback;
    };

    std::string ToLowerCopy(std::string str)
    {
        std::transform(str.begin(), str.end(), str.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return str;
    }

    std::set<uint32> ParseUInt32Set(std::string const& str)
    {
        std::set<uint32> result;
        std::stringstream ss(str);
        std::string item;
        while (std::getline(ss, item, ','))
        {
            std::stringstream ss2(item);
            std::string tok;
            while (ss2 >> tok)
            {
                try { result.insert(static_cast<uint32>(std::stoul(tok))); }
                catch (...) {}
            }
        }
        return result;
    }

    uint32 NormalizeInventoryType(uint32 invType)
    {
        if (invType == INVTYPE_ROBE)
            return INVTYPE_CHEST;
        return invType;
    }

    uint32 ComputeWorldDropIlvlCap(uint32 level)
    {
        if (level <= 60)
            return level + 5;
        if (level <= 70)
            return 65u + (level - 60u) * 5u; // Lv 70 -> ilvl 115
        return std::min<uint32>(200u, 115u + static_cast<uint32>(std::round(static_cast<double>(level - 70u) * 8.5)));
    }

    bool IsPvPEquipment(ItemTemplate const* proto)
    {
        if (!proto)
            return false;
        if (proto->RequiredHonorRank > 0 || proto->RequiredCityRank > 0)
            return true;
        for (uint32 i = 0; i < MAX_ITEM_PROTO_STATS; ++i)
        {
            if (proto->ItemStat[i].ItemStatType == ITEM_MOD_RESILIENCE_RATING && proto->ItemStat[i].ItemStatValue > 0)
                return true;
        }
        return false;
    }

    bool IsUsableByPlayerFactionAndClass(ItemTemplate const* proto, Player const* player)
    {
        if (!proto || !player)
            return true;

        if ((proto->Flags2 & ITEM_FLAG2_FACTION_HORDE) && player->GetTeamId() != TEAM_HORDE)
            return false;
        if ((proto->Flags2 & ITEM_FLAG2_FACTION_ALLIANCE) && player->GetTeamId() != TEAM_ALLIANCE)
            return false;

        if (proto->AllowableClass != -1 && (static_cast<uint32>(proto->AllowableClass) & player->getClassMask()) == 0)
            return false;
        if (proto->AllowableRace != -1 && (static_cast<uint32>(proto->AllowableRace) & player->getRaceMask()) == 0)
            return false;

        return true;
    }

    char const* GetQualityLabel(uint32 quality)
    {
        switch (quality)
        {
            case ITEM_QUALITY_POOR:      return "Poor";
            case ITEM_QUALITY_NORMAL:    return "Common";
            case ITEM_QUALITY_UNCOMMON:  return "Uncommon";
            case ITEM_QUALITY_RARE:      return "Rare";
            case ITEM_QUALITY_EPIC:      return "Epic";
            case ITEM_QUALITY_LEGENDARY: return "Legendary";
            default:                     return "Unknown";
        }
    }
}

namespace GlobalScalingLoot
{
    enum PoolMode : uint8
    {
        POOL_DISABLED        = 0,
        POOL_OVERWORLD_BOE   = 1,
        POOL_DUNGEON         = 2,
        POOL_RAID            = 3,
        POOL_DUNGEON_RAID    = 4,
        POOL_ALL             = 5
    };

    enum PoolIndex : uint8
    {
        IDX_OVERWORLD = 0,
        IDX_DUNGEON   = 1,
        IDX_RAID      = 2,
        IDX_COUNT     = 3
    };

    struct PoolItemEntry
    {
        uint32 ItemId = 0;
        uint32 ItemLevel = 0;
        uint32 RequiredLevel = 0;
        uint32 Class = 0;
        uint32 SubClass = 0;
        uint32 NormInvType = 0;
        uint8  Quality = 0;
        bool   HasRandomEnchant = false;
    };

    struct RankQualityChances
    {
        float Uncommon = 0.0f;
        float Rare     = 0.0f;
        float Epic     = 0.0f;
    };

    struct InstanceDiffConfig
    {
        bool   Enable = true;
        uint8  TrashPoolMode = POOL_OVERWORLD_BOE;
        uint8  BossPoolMode  = POOL_DUNGEON;
        uint32 MinLevel = 1;
        uint32 MaxLevel = 80;
        uint32 MinLevelDelta = 5;
        uint32 LevelRange = 4;
        uint32 MinIlvl = 0;
        uint32 MaxIlvl = 187;
        bool   AllowEpic = false;
        RankQualityChances TrashChances;
        float  BossRareChance = 85.0f;
        float  BossEpicChance = 0.0f;
        uint32 BossMaxItems = 1;
    };

    struct MapOverrideRule
    {
        uint32 MapId = 0;
        int32  Difficulty = -1; // -1 = any
        uint32 MinIlvl = 0;
        uint32 MaxIlvl = 264;
        uint8  BossPoolMode = POOL_RAID;
        uint32 BossMaxItems = 2;
    };

    struct CreatureOverrideRule
    {
        uint32 DonorEntry = 0;
        float  ChancePct = 100.0f;
    };

    struct ChestOverrideRule
    {
        uint32 DonorEntry = 0;
        uint32 MinLevel = 1;
        float  ChancePct = 100.0f;
    };

    struct LootRefRow
    {
        uint32 Item = 0;
        uint32 Reference = 0;
    };

    // Locks (never nest ConfigRWLock, PoolRWLock, and RuntimeMutex)
    std::shared_mutex ConfigRWLock;
    std::shared_mutex PoolRWLock;
    std::mutex RuntimeMutex;

    std::atomic<bool> IsConfigInit(false);
    std::atomic<bool> ArePoolsBuilt(false);

    // Master & Global Filters
    bool Enable = true;
    bool DebugLog = false;
    bool AllowLegendaries = false;
    bool AllowPvPItems = false;
    bool AllowReputationItems = false;
    bool AllowProfessionItems = false;

    std::set<uint32> ExcludedMaps;
    std::set<uint32> ExcludedCreatures;
    std::set<uint32> ExcludedItems;

    // 1. Overworld Config
    bool   OWEnable = true;
    uint8  OWPoolMode = POOL_OVERWORLD_BOE;
    uint32 OWMinLevel = 1;
    uint32 OWMaxLevel = 80;
    uint32 OWMinLevelDelta = 5;
    uint32 OWLevelRange = 4;
    uint32 OWMinIlvl = 0;
    uint32 OWMaxIlvl = 200;
    bool   OWOnlyRandomEnchantGreens = false;
    uint32 OWMaxItemsPerCorpse = 1;
    // Indexed by rank: 0=Normal, 1=Elite, 2=RareElite, 3=Boss, 4=Rare
    RankQualityChances OWRankChances[5];

    // 2. Instance Configs
    InstanceDiffConfig DungeonNormal;
    InstanceDiffConfig DungeonHeroic;
    InstanceDiffConfig RaidNormal;
    InstanceDiffConfig RaidHeroic;
    std::vector<MapOverrideRule> MapOverrides;

    // 3. Quest Config
    bool   QuestEnable = true;
    uint8  QuestPoolMode = POOL_OVERWORLD_BOE;
    uint32 QuestMinPlayerLevel = 1;
    uint32 QuestMaxPlayerLevel = 79;
    uint32 QuestMinLevelDelta = 3;
    bool   QuestMatchChoiceReward = true;
    bool   QuestMatchFixedRewards = true;
    bool   QuestAllowQuality[5] = { true, true, true, true, false };
    uint32 QuestMaxIlvl = 200;
    bool   QuestAllowQualityFallback = false;
    bool   QuestRespectFactionAndClass = true;
    bool   QuestSendMailIfBagFull = true;
    uint32 QuestExcludeRepeatable = 1;
    std::set<uint32> QuestExcludedQuests;

    // 4. Creature Overrides
    bool CreatureOverridesEnable = true;
    bool CreatureOverridesRequireDonorLevel = true;
    bool CreatureOverridesEquipmentOnly = true;
    std::unordered_map<uint32, std::vector<CreatureOverrideRule>> CreatureOverrides;

    // 5. Chest Overrides
    bool  ChestOverridesEnable = true;
    bool  ChestCheckGlobalScalingConfig = true;
    bool  ChestRequireNoHostiles = true;
    float ChestHostileCheckRadius = 25.0f;
    bool  ChestRequireOutOfCombat = true;
    bool  ChestEquipmentOnly = false;
    std::unordered_map<uint32, std::vector<ChestOverrideRule>> ChestOverrides;

    // In-memory item pools: Pools[IDX_OVERWORLD/DUNGEON/RAID][Quality 0..4]
    std::vector<PoolItemEntry> Pools[IDX_COUNT][5];

    // Runtime anti-duplication & quest reward tracking (protected strictly by RuntimeMutex)
    std::unordered_set<uint64> ProcessedCreatures;
    std::unordered_set<uint64> ProcessedChests;
    std::unordered_map<uint64, std::vector<uint32>> PendingQuestRewardItems;

    void GetMapEnv(Map const* map, bool& isDungeon, bool& isRaid, bool& isBattleground)
    {
        isDungeon = false;
        isRaid = false;
        isBattleground = false;
        if (!map)
            return;

        if (map->IsBattlegroundOrArena())
        {
            isBattleground = true;
            return;
        }

        uint32 mapId = map->GetId();
        isRaid = map->IsRaid() && (mapId != 229);
        isDungeon = !isRaid && (map->IsDungeon() || mapId == 229);
    }

    std::vector<MapOverrideRule> ParseMapOverrides(std::string const& str)
    {
        std::vector<MapOverrideRule> res;
        std::stringstream ss(str);
        std::string entry;
        while (std::getline(ss, entry, ','))
        {
            std::stringstream ss2(entry);
            MapOverrideRule rule;
            uint32 poolMode = 3;
            if (ss2 >> rule.MapId >> rule.Difficulty >> rule.MinIlvl >> rule.MaxIlvl >> poolMode >> rule.BossMaxItems)
            {
                rule.BossPoolMode = static_cast<uint8>(std::min<uint32>(poolMode, POOL_ALL));
                res.push_back(rule);
            }
        }
        return res;
    }

    std::unordered_map<uint32, std::vector<CreatureOverrideRule>> ParseCreatureOverrides(std::string const& str)
    {
        std::unordered_map<uint32, std::vector<CreatureOverrideRule>> res;
        std::stringstream ss(str);
        std::string entry;
        while (std::getline(ss, entry, ','))
        {
            std::stringstream ss2(entry);
            uint32 targetEntry = 0, donorEntry = 0;
            float chance = 0.0f;
            if (ss2 >> targetEntry >> donorEntry >> chance)
            {
                if (targetEntry > 0 && donorEntry > 0 && chance > 0.0f)
                    res[targetEntry].push_back({ donorEntry, std::clamp(chance, 0.0f, 100.0f) });
            }
        }
        return res;
    }

    std::unordered_map<uint32, std::vector<ChestOverrideRule>> ParseChestOverrides(std::string const& str)
    {
        std::unordered_map<uint32, std::vector<ChestOverrideRule>> res;
        std::stringstream ss(str);
        std::string entry;
        while (std::getline(ss, entry, ','))
        {
            std::stringstream ss2(entry);
            uint32 targetEntry = 0, donorEntry = 0, minLevel = 1;
            float chance = 0.0f;
            if (ss2 >> targetEntry >> donorEntry >> minLevel >> chance)
            {
                if (targetEntry > 0 && donorEntry > 0 && chance > 0.0f)
                    res[targetEntry].push_back({ donorEntry, minLevel, std::clamp(chance, 0.0f, 100.0f) });
            }
        }

        // Sort rules descending by MinLevel so the highest satisfied tier is evaluated first
        for (auto& kv : res)
        {
            std::sort(kv.second.begin(), kv.second.end(),
                [](ChestOverrideRule const& a, ChestOverrideRule const& b) { return a.MinLevel > b.MinLevel; });
        }
        return res;
    }

    void LoadConfig(bool reload)
    {
        std::unique_lock<std::shared_mutex> lock(ConfigRWLock);
        if (!reload && IsConfigInit.load(std::memory_order_acquire))
            return;

        Enable               = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Enable", true);
        DebugLog             = sConfigMgr->GetOption<bool>("GlobalScalingLoot.DebugLog", false);
        AllowLegendaries     = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Filter.AllowLegendaries", false);
        AllowPvPItems        = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Filter.AllowPvPItems", false);
        AllowReputationItems = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Filter.AllowReputationItems", false);
        AllowProfessionItems = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Filter.AllowProfessionItems", false);

        ExcludedMaps      = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.ExcludedMaps", ""));
        ExcludedCreatures = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.ExcludedCreatures", ""));
        ExcludedItems     = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.ExcludedItems", ""));

        // 1. Overworld
        OWEnable                  = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Overworld.Enable", true);
        OWPoolMode                = static_cast<uint8>(std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Overworld.PoolMode", 1), POOL_ALL));
        OWMinLevel                = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Overworld.MinLevel", 1);
        OWMaxLevel                = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Overworld.MaxLevel", 80);
        OWMinLevelDelta           = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Overworld.MinLevelDelta", 5);
        OWLevelRange              = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Overworld.LevelRange", 4);
        OWMinIlvl                 = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Overworld.MinIlvl", 0);
        OWMaxIlvl                 = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Overworld.MaxIlvl", 200);
        OWOnlyRandomEnchantGreens = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Overworld.OnlyRandomEnchantGreens", false);
        OWMaxItemsPerCorpse       = std::clamp<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Overworld.MaxItemsPerCorpse", 1), 0u, 8u);

        auto loadOWRank = [](std::string const& name, RankQualityChances& dst, float defU, float defR, float defE)
        {
            dst.Uncommon = sConfigMgr->GetOption<float>("GlobalScalingLoot.Overworld.Chance." + name + ".Uncommon", defU);
            dst.Rare     = sConfigMgr->GetOption<float>("GlobalScalingLoot.Overworld.Chance." + name + ".Rare",     defR);
            dst.Epic     = sConfigMgr->GetOption<float>("GlobalScalingLoot.Overworld.Chance." + name + ".Epic",     defE);
        };

        loadOWRank("Normal",    OWRankChances[0],  6.0f,  0.5f, 0.0f);
        loadOWRank("Elite",     OWRankChances[1], 15.0f,  3.0f, 0.1f);
        loadOWRank("RareElite", OWRankChances[2], 40.0f, 25.0f, 1.5f);
        loadOWRank("Boss",      OWRankChances[3],  0.0f, 50.0f, 5.0f);
        loadOWRank("Rare",      OWRankChances[4], 35.0f, 15.0f, 0.5f);

        // 2. Dungeons & Raids
        auto loadInstanceDiff = [](std::string const& prefix, InstanceDiffConfig& cfg, InstanceDiffConfig const& def)
        {
            cfg.Enable        = sConfigMgr->GetOption<bool>(prefix + ".Enable", def.Enable);
            cfg.TrashPoolMode = static_cast<uint8>(std::min<uint32>(sConfigMgr->GetOption<uint32>(prefix + ".Trash.PoolMode", def.TrashPoolMode), POOL_ALL));
            cfg.BossPoolMode  = static_cast<uint8>(std::min<uint32>(sConfigMgr->GetOption<uint32>(prefix + ".Boss.PoolMode",  def.BossPoolMode),  POOL_ALL));
            cfg.MinLevel      = sConfigMgr->GetOption<uint32>(prefix + ".MinLevel",      def.MinLevel);
            cfg.MaxLevel      = sConfigMgr->GetOption<uint32>(prefix + ".MaxLevel",      def.MaxLevel);
            cfg.MinLevelDelta = sConfigMgr->GetOption<uint32>(prefix + ".MinLevelDelta", def.MinLevelDelta);
            cfg.LevelRange    = sConfigMgr->GetOption<uint32>(prefix + ".LevelRange",    def.LevelRange);
            cfg.MinIlvl       = sConfigMgr->GetOption<uint32>(prefix + ".MinIlvl",       def.MinIlvl);
            cfg.MaxIlvl       = sConfigMgr->GetOption<uint32>(prefix + ".MaxIlvl",       def.MaxIlvl);
            cfg.AllowEpic     = sConfigMgr->GetOption<bool>(prefix + ".AllowEpic",       def.AllowEpic);

            cfg.TrashChances.Uncommon = sConfigMgr->GetOption<float>(prefix + ".Trash.Chance.Uncommon", def.TrashChances.Uncommon);
            cfg.TrashChances.Rare     = sConfigMgr->GetOption<float>(prefix + ".Trash.Chance.Rare",     def.TrashChances.Rare);
            cfg.TrashChances.Epic     = sConfigMgr->GetOption<float>(prefix + ".Trash.Chance.Epic",     def.TrashChances.Epic);
            cfg.BossRareChance        = sConfigMgr->GetOption<float>(prefix + ".Boss.Chance.Rare",      def.BossRareChance);
            cfg.BossEpicChance        = sConfigMgr->GetOption<float>(prefix + ".Boss.Chance.Epic",      def.BossEpicChance);
            cfg.BossMaxItems          = std::clamp<uint32>(sConfigMgr->GetOption<uint32>(prefix + ".Boss.MaxItems", def.BossMaxItems), 0u, 8u);
        };

        loadInstanceDiff("GlobalScalingLoot.Dungeon.Normal", DungeonNormal,
            { true, POOL_OVERWORLD_BOE, POOL_DUNGEON, 1, 80, 5, 4, 0, 187, false, { 8.0f, 1.0f, 0.0f }, 85.0f, 0.0f, 1 });
        loadInstanceDiff("GlobalScalingLoot.Dungeon.Heroic", DungeonHeroic,
            { true, POOL_OVERWORLD_BOE, POOL_DUNGEON, 70, 80, 5, 4, 187, 200, true, { 10.0f, 2.0f, 0.1f }, 75.0f, 25.0f, 1 });
        loadInstanceDiff("GlobalScalingLoot.Raid.Normal", RaidNormal,
            { true, POOL_RAID, POOL_RAID, 60, 80, 5, 4, 200, 226, true, { 5.0f, 2.0f, 0.5f }, 0.0f, 100.0f, 2 });
        loadInstanceDiff("GlobalScalingLoot.Raid.Heroic", RaidHeroic,
            { true, POOL_RAID, POOL_RAID, 70, 80, 5, 4, 213, 245, true, { 5.0f, 2.0f, 1.0f }, 0.0f, 100.0f, 2 });

        MapOverrides = ParseMapOverrides(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.Instance.MapOverrides", ""));

        // 3. Quests
        QuestEnable                 = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.Enable", true);
        QuestPoolMode               = static_cast<uint8>(std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Quest.PoolMode", 1), POOL_ALL));
        QuestMinPlayerLevel         = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Quest.MinPlayerLevel", 1);
        QuestMaxPlayerLevel         = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Quest.MaxPlayerLevel", 79);
        QuestMinLevelDelta          = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Quest.MinLevelDelta", 3);
        QuestMatchChoiceReward      = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.MatchChoiceReward", true);
        QuestMatchFixedRewards      = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.MatchFixedRewards", true);
        QuestAllowQuality[0]        = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.AllowPoor", true);
        QuestAllowQuality[1]        = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.AllowCommon", true);
        QuestAllowQuality[2]        = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.AllowUncommon", true);
        QuestAllowQuality[3]        = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.AllowRare", true);
        QuestAllowQuality[4]        = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.AllowEpic", false);
        QuestMaxIlvl                = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Quest.MaxIlvl", 200);
        QuestAllowQualityFallback   = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.AllowQualityFallback", false);
        QuestRespectFactionAndClass = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.RespectFactionAndClass", true);
        QuestSendMailIfBagFull      = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.SendMailIfBagFull", true);
        QuestExcludeRepeatable      = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Quest.ExcludeRepeatable", 1);
        QuestExcludedQuests         = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.Quest.ExcludedQuests", ""));

        // 4. Creature Overrides
        CreatureOverridesEnable            = sConfigMgr->GetOption<bool>("GlobalScalingLoot.CreatureOverrides.Enable", true);
        CreatureOverridesRequireDonorLevel = sConfigMgr->GetOption<bool>("GlobalScalingLoot.CreatureOverrides.RequireDonorLevel", true);
        CreatureOverridesEquipmentOnly     = sConfigMgr->GetOption<bool>("GlobalScalingLoot.CreatureOverrides.EquipmentOnly", true);
        CreatureOverrides                  = ParseCreatureOverrides(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.CreatureOverrides.List", ""));

        // 5. Chest Overrides
        ChestOverridesEnable          = sConfigMgr->GetOption<bool>("GlobalScalingLoot.ChestOverrides.Enable", true);
        ChestCheckGlobalScalingConfig = sConfigMgr->GetOption<bool>("GlobalScalingLoot.ChestOverrides.CheckGlobalScalingConfig", true);
        ChestRequireNoHostiles        = sConfigMgr->GetOption<bool>("GlobalScalingLoot.ChestOverrides.RequireNoHostiles", true);
        ChestHostileCheckRadius       = std::clamp(sConfigMgr->GetOption<float>("GlobalScalingLoot.ChestOverrides.HostileCheckRadius", 25.0f), 5.0f, 150.0f);
        ChestRequireOutOfCombat       = sConfigMgr->GetOption<bool>("GlobalScalingLoot.ChestOverrides.RequireOutOfCombat", true);
        ChestEquipmentOnly            = sConfigMgr->GetOption<bool>("GlobalScalingLoot.ChestOverrides.EquipmentOnly", false);
        ChestOverrides                = ParseChestOverrides(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.ChestOverrides.List", ""));

        IsConfigInit.store(true, std::memory_order_release);
    }

    void EnsureConfigLoaded()
    {
        if (!IsConfigInit.load(std::memory_order_acquire))
            LoadConfig(false);
    }

    void ExpandLootRows(
        std::vector<LootRefRow> const& rows,
        std::unordered_map<uint32, std::vector<LootRefRow>> const& refTable,
        std::unordered_set<uint32>& outItems,
        std::unordered_set<uint32>& visitedRefs,
        uint32 depth)
    {
        if (depth > 8)
            return;

        for (LootRefRow const& row : rows)
        {
            if (row.Reference > 0)
            {
                if (visitedRefs.insert(row.Reference).second)
                {
                    auto itRef = refTable.find(row.Reference);
                    if (itRef != refTable.end())
                        ExpandLootRows(itRef->second, refTable, outItems, visitedRefs, depth + 1);
                }
            }
            else if (row.Item > 0)
            {
                outItems.insert(row.Item);
            }
        }
    }

    // Builds Overworld BoE, Dungeon, and Raid equipment pools strictly in RAM from read-only DB queries.
    void BuildItemPools()
    {
        EnsureConfigLoaded();

        bool allowLeg = false, allowPvP = false, allowRep = false, allowProf = false;
        std::set<uint32> excludedItemsCopy;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            allowLeg          = AllowLegendaries;
            allowPvP          = AllowPvPItems;
            allowRep          = AllowReputationItems;
            allowProf         = AllowProfessionItems;
            excludedItemsCopy = ExcludedItems;
        }

        auto readSignedAbs = [](Field const& field) -> uint32
        {
            int64 val = static_cast<int64>(field.Get<int32>());
            return val != 0 ? static_cast<uint32>(val < 0 ? -val : val) : 0u;
        };

        // 1. Load reference_loot_template
        std::unordered_map<uint32, std::vector<LootRefRow>> refTable;
        if (QueryResult res = WorldDatabase.Query("SELECT Entry, Item, Reference FROM reference_loot_template"))
        {
            do
            {
                Field* f = res->Fetch();
                refTable[f[0].Get<uint32>()].push_back({ f[1].Get<uint32>(), readSignedAbs(f[2]) });
            } while (res->NextRow());
        }

        // 2. Load creature_loot_template
        std::unordered_map<uint32, std::vector<LootRefRow>> creatureLootTable;
        if (QueryResult res = WorldDatabase.Query("SELECT Entry, Item, Reference FROM creature_loot_template"))
        {
            do
            {
                Field* f = res->Fetch();
                creatureLootTable[f[0].Get<uint32>()].push_back({ f[1].Get<uint32>(), readSignedAbs(f[2]) });
            } while (res->NextRow());
        }

        // 3. Load gameobject_loot_template (for dungeon/raid boss chests)
        std::unordered_map<uint32, std::vector<LootRefRow>> goLootTable;
        if (QueryResult res = WorldDatabase.Query("SELECT Entry, Item, Reference FROM gameobject_loot_template"))
        {
            do
            {
                Field* f = res->Fetch();
                goLootTable[f[0].Get<uint32>()].push_back({ f[1].Get<uint32>(), readSignedAbs(f[2]) });
            } while (res->NextRow());
        }

        // 4. Map creature entries to the maps they spawn on
        std::unordered_map<uint32, std::unordered_set<uint32>> creatureSpawnMaps;
        if (QueryResult res = WorldDatabase.Query("SELECT DISTINCT id, map FROM creature"))
        {
            do
            {
                Field* f = res->Fetch();
                creatureSpawnMaps[f[0].Get<uint32>()].insert(f[1].Get<uint32>());
            } while (res->NextRow());
        }

        // Propagate parent maps to difficulty entries (Heroic / 25-man templates)
        if (CreatureTemplateContainer const* templates = sObjectMgr->GetCreatureTemplates())
        {
            for (auto const& pair : *templates)
            {
                CreatureTemplate const& cInfo = pair.second;
                auto itMaps = creatureSpawnMaps.find(cInfo.Entry);
                if (itMaps == creatureSpawnMaps.end())
                    continue;

                for (uint32 diffIdx = 0; diffIdx < MAX_DIFFICULTY - 1; ++diffIdx)
                {
                    uint32 diffEntry = cInfo.DifficultyEntry[diffIdx];
                    if (diffEntry > 0)
                        creatureSpawnMaps[diffEntry].insert(itMaps->second.begin(), itMaps->second.end());
                }
            }
        }

        std::unordered_set<uint32> rawItemSets[IDX_COUNT];

        // 5. Classify creature loot items by map type (Overworld non-WorldBoss / Dungeon / Raid)
        if (CreatureTemplateContainer const* templates = sObjectMgr->GetCreatureTemplates())
        {
            for (auto const& pair : *templates)
            {
                CreatureTemplate const& cInfo = pair.second;
                if (cInfo.lootid == 0)
                    continue;

                auto itLoot = creatureLootTable.find(cInfo.lootid);
                if (itLoot == creatureLootTable.end())
                    continue;

                auto itMaps = creatureSpawnMaps.find(cInfo.Entry);
                if (itMaps == creatureSpawnMaps.end())
                    continue;

                bool inOverworld = false;
                bool inDungeon   = false;
                bool inRaid      = false;

                for (uint32 mapId : itMaps->second)
                {
                    if (mapId == 0 || mapId == 1 || mapId == 530 || mapId == 571)
                    {
                        if (cInfo.rank != 3) // Strictly exclude World Bosses (Kazzak, Doomwalker, Azuregos, etc.)
                            inOverworld = true;
                    }
                    else if (MapEntry const* mapEntry = sMapStore.LookupEntry(mapId))
                    {
                        if (mapEntry->IsRaid() && mapId != 229)
                            inRaid = true;
                        else if (mapEntry->IsDungeon() || mapId == 229)
                            inDungeon = true;
                    }
                }

                if (!inOverworld && !inDungeon && !inRaid)
                    continue;

                std::unordered_set<uint32> expanded;
                std::unordered_set<uint32> visitedRefs;
                ExpandLootRows(itLoot->second, refTable, expanded, visitedRefs, 0);

                if (inOverworld) rawItemSets[IDX_OVERWORLD].insert(expanded.begin(), expanded.end());
                if (inDungeon)   rawItemSets[IDX_DUNGEON].insert(expanded.begin(), expanded.end());
                if (inRaid)      rawItemSets[IDX_RAID].insert(expanded.begin(), expanded.end());
            }
        }

        // 6. Include Dungeon/Raid boss chests (e.g. Ulduar/Naxx/ICC caches) in Dungeon & Raid pools
        if (QueryResult res = WorldDatabase.Query(
            "SELECT DISTINCT gt.Data1, g.map "
            "FROM gameobject g "
            "INNER JOIN gameobject_template gt ON gt.entry = g.id "
            "WHERE gt.type = 3 AND gt.Data1 > 0 AND g.map NOT IN (0, 1, 530, 571)"))
        {
            do
            {
                Field* f = res->Fetch();
                int32 rawLootId = f[0].Get<int32>();
                if (rawLootId <= 0)
                    continue;

                uint32 lootId = static_cast<uint32>(rawLootId);
                uint32 mapId  = f[1].Get<uint32>();

                auto itLoot = goLootTable.find(lootId);
                if (itLoot == goLootTable.end())
                    continue;

                MapEntry const* mapEntry = sMapStore.LookupEntry(mapId);
                if (!mapEntry)
                    continue;

                bool isRaid    = mapEntry->IsRaid() && (mapId != 229);
                bool isDungeon = !isRaid && (mapEntry->IsDungeon() || mapId == 229);
                if (!isRaid && !isDungeon)
                    continue;

                std::unordered_set<uint32> expanded;
                std::unordered_set<uint32> visitedRefs;
                ExpandLootRows(itLoot->second, refTable, expanded, visitedRefs, 0);

                if (isDungeon) rawItemSets[IDX_DUNGEON].insert(expanded.begin(), expanded.end());
                if (isRaid)    rawItemSets[IDX_RAID].insert(expanded.begin(), expanded.end());
            } while (res->NextRow());
        }

        // 7. Filter raw item IDs into clean, indexed in-memory pools
        std::vector<PoolItemEntry> newPools[IDX_COUNT][5];

        for (uint8 pIdx = 0; pIdx < IDX_COUNT; ++pIdx)
        {
            for (uint32 itemId : rawItemSets[pIdx])
            {
                if (excludedItemsCopy.count(itemId) > 0)
                    continue;

                ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
                if (!proto)
                    continue;

                if (proto->Class != ITEM_CLASS_WEAPON && proto->Class != ITEM_CLASS_ARMOR)
                    continue;

                if (proto->InventoryType == INVTYPE_NON_EQUIP || proto->InventoryType == INVTYPE_BAG ||
                    proto->InventoryType == INVTYPE_TABARD || proto->InventoryType == INVTYPE_BODY ||
                    proto->InventoryType == INVTYPE_AMMO || proto->InventoryType == INVTYPE_QUIVER)
                    continue;

                if (proto->Quality > ITEM_QUALITY_LEGENDARY)
                    continue;
                if (proto->Quality == ITEM_QUALITY_LEGENDARY && !allowLeg)
                    continue;

                if (!allowPvP && IsPvPEquipment(proto))
                    continue;
                if (!allowRep && proto->RequiredReputationFaction > 0)
                    continue;
                if (!allowProf && proto->RequiredSkill > 0)
                    continue;
                if (proto->SellPrice == 0 && proto->Quality >= ITEM_QUALITY_UNCOMMON)
                    continue;

                if (pIdx == IDX_OVERWORLD)
                {
                    // Overworld pool: strictly BoE (or unbound Poor/Common for low-level quest matching)
                    if (proto->Quality >= ITEM_QUALITY_UNCOMMON)
                    {
                        if (proto->Bonding != BIND_WHEN_EQUIPPED)
                            continue;
                    }
                    else
                    {
                        if (proto->Bonding != NO_BIND && proto->Bonding != BIND_WHEN_EQUIPPED)
                            continue;
                    }
                }
                else if (pIdx == IDX_DUNGEON)
                {
                    if (proto->Quality < ITEM_QUALITY_UNCOMMON)
                        continue;
                    if (proto->Bonding != BIND_WHEN_PICKED_UP && proto->Bonding != BIND_WHEN_EQUIPPED)
                        continue;
                }
                else if (pIdx == IDX_RAID)
                {
                    if (proto->Quality < ITEM_QUALITY_RARE)
                        continue;
                    if (proto->Bonding != BIND_WHEN_PICKED_UP && proto->Bonding != BIND_WHEN_EQUIPPED)
                        continue;
                }

                uint8 qualityBucket = (proto->Quality == ITEM_QUALITY_LEGENDARY)
                    ? static_cast<uint8>(ITEM_QUALITY_EPIC)
                    : static_cast<uint8>(proto->Quality);

                PoolItemEntry entry;
                entry.ItemId           = proto->ItemId;
                entry.ItemLevel        = proto->ItemLevel;
                entry.RequiredLevel    = proto->RequiredLevel > 0 ? proto->RequiredLevel : std::min<uint32>(80u, proto->ItemLevel);
                entry.Class            = proto->Class;
                entry.SubClass         = proto->SubClass;
                entry.NormInvType      = NormalizeInventoryType(proto->InventoryType);
                entry.Quality          = qualityBucket;
                entry.HasRandomEnchant = (proto->RandomProperty != 0 || proto->RandomSuffix != 0);

                newPools[pIdx][qualityBucket].push_back(entry);
            }

            for (uint8 q = 0; q < 5; ++q)
            {
                std::sort(newPools[pIdx][q].begin(), newPools[pIdx][q].end(),
                    [](PoolItemEntry const& a, PoolItemEntry const& b)
                    {
                        if (a.ItemLevel != b.ItemLevel)
                            return a.ItemLevel < b.ItemLevel;
                        return a.RequiredLevel < b.RequiredLevel;
                    });
            }
        }

        size_t owSizes[5] = {}, dunSizes[5] = {}, raidSizes[5] = {};
        {
            std::unique_lock<std::shared_mutex> poolLock(PoolRWLock);
            for (uint8 pIdx = 0; pIdx < IDX_COUNT; ++pIdx)
                for (uint8 q = 0; q < 5; ++q)
                    Pools[pIdx][q] = std::move(newPools[pIdx][q]);

            for (uint8 q = 0; q < 5; ++q)
            {
                owSizes[q]   = Pools[IDX_OVERWORLD][q].size();
                dunSizes[q]  = Pools[IDX_DUNGEON][q].size();
                raidSizes[q] = Pools[IDX_RAID][q].size();
            }
            ArePoolsBuilt.store(true, std::memory_order_release);
        }

        LOG_INFO("module",
            "mod-global-scaling-loot: Built RAM pools -> Overworld BoE (Grey:{} White:{} Green:{} Blue:{} Epic:{}) | Dungeon (Green:{} Blue:{} Epic:{}) | Raid (Blue:{} Epic:{})",
            owSizes[0], owSizes[1], owSizes[2], owSizes[3], owSizes[4],
            dunSizes[2], dunSizes[3], dunSizes[4],
            raidSizes[3], raidSizes[4]);
    }

    void CollectActivePoolIndices(uint8 poolMode, std::vector<uint8>& outIndices)
    {
        outIndices.clear();
        switch (poolMode)
        {
            case POOL_OVERWORLD_BOE: outIndices = { IDX_OVERWORLD }; break;
            case POOL_DUNGEON:       outIndices = { IDX_DUNGEON }; break;
            case POOL_RAID:          outIndices = { IDX_RAID }; break;
            case POOL_DUNGEON_RAID:  outIndices = { IDX_DUNGEON, IDX_RAID }; break;
            case POOL_ALL:           outIndices = { IDX_OVERWORLD, IDX_DUNGEON, IDX_RAID }; break;
            default:                 break;
        }
    }

    // Rolls a random equipment item from the selected pool(s) matching level & ilvl constraints.
    uint32 RollItemFromPools(
        uint8 poolMode,
        uint8 quality,
        uint32 targetLevel,
        uint32 levelRange,
        uint32 minIlvl,
        uint32 maxIlvl,
        bool useWorldDropIlvlCap,
        bool onlyRandomEnchantGreens,
        std::set<uint32> const& excludedItems)
    {
        if (!ArePoolsBuilt.load(std::memory_order_acquire) || poolMode == POOL_DISABLED || quality >= 5)
            return 0;

        std::vector<uint8> indices;
        CollectActivePoolIndices(poolMode, indices);
        if (indices.empty())
            return 0;

        uint32 minReqLvl = (targetLevel > levelRange) ? (targetLevel - levelRange) : 1u;
        uint32 effectiveMaxIlvl = maxIlvl;
        if (useWorldDropIlvlCap)
        {
            uint32 curveCap = ComputeWorldDropIlvlCap(targetLevel);
            effectiveMaxIlvl = (maxIlvl > 0) ? std::min(curveCap, maxIlvl) : curveCap;
        }

        std::vector<uint32> candidates;
        candidates.reserve(128);

        {
            std::shared_lock<std::shared_mutex> poolLock(PoolRWLock);

            auto gather = [&](uint32 lowReqLvl)
            {
                candidates.clear();
                for (uint8 pIdx : indices)
                {
                    for (PoolItemEntry const& e : Pools[pIdx][quality])
                    {
                        if (excludedItems.count(e.ItemId) > 0)
                            continue;
                        if (quality == ITEM_QUALITY_UNCOMMON && pIdx == IDX_OVERWORLD && onlyRandomEnchantGreens && !e.HasRandomEnchant)
                            continue;
                        if (e.RequiredLevel > targetLevel || e.RequiredLevel < lowReqLvl)
                            continue;
                        if (minIlvl > 0 && e.ItemLevel < minIlvl)
                            continue;
                        if (effectiveMaxIlvl > 0 && e.ItemLevel > effectiveMaxIlvl)
                            continue;

                        candidates.push_back(e.ItemId);
                    }
                }
            };

            // Primary bracket: [targetLevel - levelRange .. targetLevel]
            gather(minReqLvl);

            // Graceful fallback if the strict window is empty (e.g. rare/epic gap at some mid-level):
            // widen downward by up to 10 levels while keeping the ilvl cap intact.
            if (candidates.empty() && minReqLvl > 1u)
            {
                uint32 widerMin = (minReqLvl > 10u) ? (minReqLvl - 10u) : 1u;
                gather(widerMin);
            }
        }

        if (candidates.empty())
            return 0;

        return candidates[urand(0, static_cast<uint32>(candidates.size() - 1))];
    }

    // Finds the closest matching equipment (same Class, SubClass, normalized Slot, Quality)
    // at or below the player's level / ilvl cap for scaled quest rewards.
    uint32 FindMatchingQuestItem(
        ItemTemplate const* origProto,
        Player const* player,
        uint8 poolMode,
        uint32 targetLevel,
        uint32 configMaxIlvl,
        bool allowQualityFallback,
        bool respectFactionClass,
        std::set<uint32> const& excludedItems)
    {
        if (!origProto || !ArePoolsBuilt.load(std::memory_order_acquire) || poolMode == POOL_DISABLED)
            return 0;

        std::vector<uint8> indices;
        CollectActivePoolIndices(poolMode, indices);
        if (indices.empty())
            return 0;

        uint32 wantClass    = origProto->Class;
        uint32 wantSubClass = origProto->SubClass;
        uint32 wantInvType  = NormalizeInventoryType(origProto->InventoryType);
        uint8  wantQuality  = static_cast<uint8>(origProto->Quality);

        uint32 curveCap = ComputeWorldDropIlvlCap(targetLevel);
        uint32 effectiveMaxIlvl = (configMaxIlvl > 0) ? std::min(curveCap, configMaxIlvl) : curveCap;

        std::vector<uint32> bestTierIds;
        uint32 bestIlvl = 0;

        auto searchQuality = [&](uint8 q) -> bool
        {
            if (q >= 5)
                return false;

            bestTierIds.clear();
            bestIlvl = 0;

            std::shared_lock<std::shared_mutex> poolLock(PoolRWLock);
            for (uint8 pIdx : indices)
            {
                for (PoolItemEntry const& e : Pools[pIdx][q])
                {
                    if (e.ItemId == origProto->ItemId || excludedItems.count(e.ItemId) > 0)
                        continue;
                    if (e.Class != wantClass || e.SubClass != wantSubClass || e.NormInvType != wantInvType)
                        continue;
                    if (e.RequiredLevel > targetLevel)
                        continue;
                    if (e.ItemLevel > effectiveMaxIlvl || e.ItemLevel <= origProto->ItemLevel)
                        continue;

                    if (respectFactionClass)
                    {
                        ItemTemplate const* candProto = sObjectMgr->GetItemTemplate(e.ItemId);
                        if (!candProto || !IsUsableByPlayerFactionAndClass(candProto, player))
                            continue;
                    }

                    if (e.ItemLevel > bestIlvl)
                    {
                        bestIlvl = e.ItemLevel;
                        bestTierIds.clear();
                        bestTierIds.push_back(e.ItemId);
                    }
                    else if (e.ItemLevel == bestIlvl)
                    {
                        bestTierIds.push_back(e.ItemId);
                    }
                }
            }

            return !bestTierIds.empty();
        };

        if (searchQuality(wantQuality))
            return bestTierIds[urand(0, static_cast<uint32>(bestTierIds.size() - 1))];

        if (allowQualityFallback)
        {
            // Try stepping up 1 quality tier, then down 1 quality tier
            if (wantQuality + 1 <= ITEM_QUALITY_RARE && searchQuality(wantQuality + 1))
                return bestTierIds[urand(0, static_cast<uint32>(bestTierIds.size() - 1))];
            if (wantQuality > 0 && searchQuality(wantQuality - 1))
                return bestTierIds[urand(0, static_cast<uint32>(bestTierIds.size() - 1))];
        }

        return 0;
    }

    // Safely injects an item into a Loot container with automatic RandomProperty/Suffix generation
    bool InjectItemIntoLoot(Loot* loot, uint32 itemId)
    {
        if (!loot || itemId == 0 || loot->items.size() >= MAX_NR_LOOT_ITEMS)
            return false;

        LootStoreItem storeItem(itemId, 0, 100.0f, false, LOOT_MODE_DEFAULT, 0, 1, 1);
        loot->AddItem(storeItem);
        return true;
    }

    // Copies rolled items from a donor LootStore into targetLoot
    uint32 CopyDonorLoot(Loot* targetLoot, uint32 donorLootId, LootStore const& store, Player* player, bool equipmentOnly)
    {
        if (!targetLoot || donorLootId == 0 || !player)
            return 0;

        Loot tempLoot;
        tempLoot.FillLoot(donorLootId, store, player, false, true);

        uint32 added = 0;
        for (LootItem const& src : tempLoot.items)
        {
            if (targetLoot->items.size() >= MAX_NR_LOOT_ITEMS)
                break;

            if (equipmentOnly)
            {
                ItemTemplate const* proto = sObjectMgr->GetItemTemplate(src.itemid);
                if (!proto || (proto->Class != ITEM_CLASS_WEAPON && proto->Class != ITEM_CLASS_ARMOR))
                    continue;
            }

            LootItem copy = src;
            copy.itemIndex = static_cast<uint32>(targetLoot->items.size());
            copy.is_looted = false;
            targetLoot->items.push_back(copy);
            ++targetLoot->unlootedCount;
            ++added;
        }

        return added;
    }

    void ScheduleChestStateCleanup(GameObject* go, uint64 guid)
    {
        if (!go)
            return;

        go->m_Events.AddEvent(new GlobalScalingLootBasicEvent(
            [go, guid]()
            {
                if (!go || !go->IsInWorld() || go->getLootState() != GO_ACTIVATED)
                {
                    std::lock_guard<std::mutex> lock(RuntimeMutex);
                    ProcessedChests.erase(guid);
                    return;
                }
                ScheduleChestStateCleanup(go, guid);
            },
            [guid]()
            {
                std::lock_guard<std::mutex> lock(RuntimeMutex);
                ProcessedChests.erase(guid);
            }
        ), go->m_Events.CalculateTime(2000));
    }

    bool HasLivingHostileNearby(GameObject* go, Player* player, float radius)
    {
        if (!go || !player)
            return false;

        std::list<Creature*> creatures;
        Acore::AnyUnitInObjectRangeCheck check(go, radius);
        Acore::CreatureListSearcher<Acore::AnyUnitInObjectRangeCheck> searcher(go, creatures, check);
        Cell::VisitObjects(go, searcher, radius);

        for (Creature const* c : creatures)
        {
            if (!c || !c->IsAlive() || c->isDead() || c->IsCritter() || c->IsTrigger())
                continue;
            if ((c->GetUInt32Value(UNIT_FIELD_FLAGS) & (UNIT_FLAG_NON_ATTACKABLE | UNIT_FLAG_NOT_SELECTABLE)) != 0)
                continue;
            if (c->IsHostileTo(player))
                return true;
        }

        return false;
    }

    void ProcessCreatureLoot(Player* player, Creature* creature, Loot* loot)
    {
        if (!player || !creature || !loot || creature->IsAlive())
            return;

        CreatureTemplate const* cInfo = creature->GetCreatureTemplate();
        Map const* map = creature->FindMap();
        if (!cInfo || !map)
            return;

        uint64 guid = creature->GetGUID().GetRawValue();
        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            if (!ProcessedCreatures.insert(guid).second)
                return;
        }

        uint32 masterEntry   = creature->GetEntry();
        uint32 templateEntry = cInfo->Entry;
        uint32 mapId         = map->GetId();
        uint32 liveLevel     = creature->GetLevel();
        uint32 nativeMaxLvl  = std::max<uint32>(1u, cInfo->maxlevel > 0 ? cInfo->maxlevel : cInfo->minlevel);
        uint32 maxPlayerLvl  = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);
        uint32 gearLevel     = std::min<uint32>(liveLevel, maxPlayerLvl);

        bool isDungeon = false, isRaid = false, isBattleground = false;
        GetMapEnv(map, isDungeon, isRaid, isBattleground);
        if (isBattleground)
            return;

        // Snapshot config under short read lock
        bool enable = false, debugLog = false;
        bool isExcluded = false;

        bool coEnable = false, coReqDonorLvl = true, coEquipOnly = true;
        std::vector<CreatureOverrideRule> matchedOverrides;

        bool dynEnable = false;
        uint8 poolMode = POOL_DISABLED;
        uint32 minLvl = 1, maxLvl = 80, minDelta = 5, lvlRange = 4, minIlvl = 0, maxIlvl = 200;
        bool allowEpic = true, useWorldCurve = false, onlyRandGreens = false;
        uint32 maxItems = 1;
        float chanceU = 0.0f, chanceR = 0.0f, chanceE = 0.0f;
        std::set<uint32> excludedItemsCopy;

        bool isBoss = (cInfo->rank == 3 || cInfo->rank == 2 || creature->IsDungeonBoss() || creature->isWorldBoss() || ((cInfo->type_flags & 0x00000004) != 0));

        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            enable   = Enable;
            debugLog = DebugLog;
            if (!enable)
                return;

            isExcluded = (ExcludedMaps.count(mapId) > 0) ||
                         (ExcludedCreatures.count(masterEntry) > 0) ||
                         (ExcludedCreatures.count(templateEntry) > 0);
            excludedItemsCopy = ExcludedItems;

            // Check CreatureOverrides (bypasses dynamic restrictions!)
            coEnable      = CreatureOverridesEnable;
            coReqDonorLvl = CreatureOverridesRequireDonorLevel;
            coEquipOnly   = CreatureOverridesEquipmentOnly;
            if (coEnable)
            {
                auto it = CreatureOverrides.find(masterEntry);
                if (it == CreatureOverrides.end() && templateEntry != masterEntry)
                    it = CreatureOverrides.find(templateEntry);
                if (it != CreatureOverrides.end())
                    matchedOverrides = it->second;
            }

            if (!isExcluded)
            {
                if (!isDungeon && !isRaid)
                {
                    // Overworld dynamic loot
                    dynEnable      = OWEnable;
                    poolMode       = OWPoolMode;
                    minLvl         = OWMinLevel;
                    maxLvl         = OWMaxLevel;
                    minDelta       = OWMinLevelDelta;
                    lvlRange       = OWLevelRange;
                    minIlvl        = OWMinIlvl;
                    maxIlvl        = OWMaxIlvl;
                    useWorldCurve  = (poolMode == POOL_OVERWORLD_BOE);
                    onlyRandGreens = OWOnlyRandomEnchantGreens;
                    maxItems       = OWMaxItemsPerCorpse;

                    uint8 rankIdx = (cInfo->rank <= 4) ? cInfo->rank : 0;
                    chanceU = OWRankChances[rankIdx].Uncommon;
                    chanceR = OWRankChances[rankIdx].Rare;
                    chanceE = OWRankChances[rankIdx].Epic;
                }
                else
                {
                    // Dungeon / Raid dynamic loot
                    uint32 diff = static_cast<uint32>(map->GetSpawnMode());
                    InstanceDiffConfig const* cfg = nullptr;
                    if (isRaid)
                        cfg = (diff == 0) ? &RaidNormal : &RaidHeroic;
                    else
                        cfg = (diff == 0) ? &DungeonNormal : &DungeonHeroic;

                    dynEnable      = cfg->Enable;
                    poolMode       = isBoss ? cfg->BossPoolMode : cfg->TrashPoolMode;
                    minLvl         = cfg->MinLevel;
                    maxLvl         = cfg->MaxLevel;
                    minDelta       = cfg->MinLevelDelta;
                    lvlRange       = cfg->LevelRange;
                    minIlvl        = cfg->MinIlvl;
                    maxIlvl        = cfg->MaxIlvl;
                    allowEpic      = cfg->AllowEpic;
                    useWorldCurve  = (poolMode == POOL_OVERWORLD_BOE);
                    onlyRandGreens = OWOnlyRandomEnchantGreens;

                    if (isBoss)
                    {
                        maxItems = cfg->BossMaxItems;
                        chanceU  = 0.0f;
                        chanceR  = cfg->BossRareChance;
                        chanceE  = allowEpic ? cfg->BossEpicChance : 0.0f;

                        // Apply per-map boss ilvl/tier override if defined
                        for (MapOverrideRule const& mo : MapOverrides)
                        {
                            if (mo.MapId == mapId && (mo.Difficulty == -1 || mo.Difficulty == static_cast<int32>(diff)))
                            {
                                minIlvl       = mo.MinIlvl;
                                maxIlvl       = mo.MaxIlvl;
                                poolMode      = mo.BossPoolMode;
                                maxItems      = mo.BossMaxItems;
                                useWorldCurve = (poolMode == POOL_OVERWORLD_BOE);
                                break;
                            }
                        }
                    }
                    else
                    {
                        maxItems = 1;
                        chanceU  = cfg->TrashChances.Uncommon;
                        chanceR  = cfg->TrashChances.Rare;
                        chanceE  = allowEpic ? cfg->TrashChances.Epic : 0.0f;
                    }
                }
            }
        }

        // Branch A: Creature-to-Creature Donor Overrides (BYPASSES dynamic limits)
        if (coEnable && !matchedOverrides.empty())
        {
            for (CreatureOverrideRule const& rule : matchedOverrides)
            {
                CreatureTemplate const* donorTpl = sObjectMgr->GetCreatureTemplate(rule.DonorEntry);
                if (!donorTpl || donorTpl->lootid == 0)
                    continue;

                if (coReqDonorLvl && liveLevel < donorTpl->minlevel)
                    continue;

                if (roll_chance_f(rule.ChancePct))
                {
                    uint32 added = CopyDonorLoot(loot, donorTpl->lootid, LootTemplates_Creature, player, coEquipOnly);
                    if (debugLog && added > 0)
                    {
                        LOG_INFO("module", "mod-global-scaling-loot: CreatureOverride {} (Lv {}) copied {} item(s) from donor {} (lootid {}).",
                            masterEntry, liveLevel, added, rule.DonorEntry, donorTpl->lootid);
                    }
                }
            }
        }

        // Branch B: Dynamic Pool Loot
        if (isExcluded || !dynEnable || poolMode == POOL_DISABLED || maxItems == 0)
            return;

        if (gearLevel < minLvl || gearLevel > maxLvl)
            return;

        int32 delta = static_cast<int32>(liveLevel) - static_cast<int32>(nativeMaxLvl);
        if (delta < static_cast<int32>(minDelta))
            return;

        for (uint32 rollIdx = 0; rollIdx < maxItems; ++rollIdx)
        {
            uint8 rolledQuality = 255;

            if (chanceE > 0.0f && roll_chance_f(chanceE))
                rolledQuality = ITEM_QUALITY_EPIC;
            else if (chanceR > 0.0f && roll_chance_f(chanceR))
                rolledQuality = ITEM_QUALITY_RARE;
            else if (chanceU > 0.0f && roll_chance_f(chanceU))
                rolledQuality = ITEM_QUALITY_UNCOMMON;

            if (rolledQuality == 255)
                continue;

            uint32 itemId = RollItemFromPools(
                poolMode, rolledQuality, gearLevel, lvlRange,
                minIlvl, maxIlvl, useWorldCurve, onlyRandGreens, excludedItemsCopy);

            if (itemId > 0 && InjectItemIntoLoot(loot, itemId) && debugLog)
            {
                LOG_INFO("module", "mod-global-scaling-loot: Injected dynamic item {} ({}) into {} (Native {} -> Live {}, Pool {}).",
                    itemId, GetQualityLabel(rolledQuality), masterEntry, nativeMaxLvl, liveLevel, poolMode);
            }
        }
    }

    void ProcessChestLoot(Player* player, GameObject* go, Loot* loot)
    {
        if (!player || !go || !loot)
            return;

        Map* map = go->FindMap();
        if (!map)
            return;

        uint64 guid = go->GetGUID().GetRawValue();
        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            if (!ProcessedChests.insert(guid).second)
                return;
        }
        ScheduleChestStateCleanup(go, guid);

        uint32 chestEntry = go->GetEntry();
        uint32 mapId      = map->GetId();

        bool enable = false, debugLog = false, chestEnable = false;
        bool checkGSConfig = true, reqNoHostiles = true, reqOutOfCombat = true, equipOnly = false;
        float hostileRadius = 25.0f;
        bool isExcludedMap = false;
        std::vector<ChestOverrideRule> rules;

        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            enable         = Enable;
            debugLog       = DebugLog;
            chestEnable    = ChestOverridesEnable;
            checkGSConfig  = ChestCheckGlobalScalingConfig;
            reqNoHostiles  = ChestRequireNoHostiles;
            hostileRadius  = ChestHostileCheckRadius;
            reqOutOfCombat = ChestRequireOutOfCombat;
            equipOnly      = ChestEquipmentOnly;
            isExcludedMap  = (ExcludedMaps.count(mapId) > 0);

            auto it = ChestOverrides.find(chestEntry);
            if (it != ChestOverrides.end())
                rules = it->second;
        }

        if (!enable || !chestEnable || isExcludedMap || rules.empty())
            return;

        // Safeguard 4: Check mod-global-scaling active config & ExcludedMaps (zero C++ dependency)
        uint32 gsBaseLevel = 80;
        bool gsFollowPlayer = false;
        if (checkGSConfig)
        {
            if (!sConfigMgr->GetOption<bool>("GlobalScaling.Enable", true))
                return;

            std::set<uint32> gsExcludedMaps = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScaling.ExcludedMaps", ""));
            if (gsExcludedMaps.count(mapId) > 0)
                return;

            gsBaseLevel    = sConfigMgr->GetOption<uint32>("GlobalScaling.BaseLevel", 80);
            gsFollowPlayer = sConfigMgr->GetOption<bool>("GlobalScaling.FollowPlayer.Enable", false);
        }

        // Safeguard 3: Out of combat
        if (reqOutOfCombat && player->IsInCombat())
            return;

        // Safeguard 1 & 2 (Level check): find highest satisfied MinLevel rule
        uint32 playerLevel = player->GetLevel();
        ChestOverrideRule const* bestRule = nullptr;
        for (ChestOverrideRule const& rule : rules)
        {
            if (playerLevel < rule.MinLevel)
                continue;
            if (checkGSConfig && !gsFollowPlayer && gsBaseLevel < rule.MinLevel)
                continue;
            bestRule = &rule;
            break; // Sorted descending by MinLevel
        }

        if (!bestRule)
            return;

        // Safeguard 2: No living hostile guardians within radius
        if (reqNoHostiles && HasLivingHostileNearby(go, player, hostileRadius))
            return;

        GameObjectTemplate const* donorGoTpl = sObjectMgr->GetGameObjectTemplate(bestRule->DonorEntry);
        if (!donorGoTpl || donorGoTpl->type != GAMEOBJECT_TYPE_CHEST || donorGoTpl->chest.lootId == 0)
            return;

        if (roll_chance_f(bestRule->ChancePct))
        {
            uint32 added = CopyDonorLoot(loot, donorGoTpl->chest.lootId, LootTemplates_Gameobject, player, equipOnly);
            if (debugLog && added > 0)
            {
                LOG_INFO("module", "mod-global-scaling-loot: ChestOverride {} copied {} item(s) from donor chest {} (MinLv {}).",
                    chestEntry, added, bestRule->DonorEntry, bestRule->MinLevel);
            }
        }
    }

    void GrantScaledQuestItem(Player* player, uint32 itemId, bool sendMailIfFull)
    {
        if (!player || itemId == 0)
            return;

        int32 randomProp = Item::GenerateItemRandomPropertyId(itemId);
        ItemPosCountVec dest;
        InventoryResult msg = player->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemId, false);
        if (msg == EQUIP_ERR_OK)
        {
            if (Item* item = player->StoreNewItem(dest, itemId, true, randomProp))
                player->SendNewItem(item, 1, true, false);
            return;
        }

        if (sendMailIfFull)
        {
            if (Item* mailItem = Item::CreateItem(itemId, 1, player))
            {
                if (randomProp != 0)
                    mailItem->SetItemRandomProperties(randomProp);

                CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
                mailItem->SaveToDB(trans);
                MailDraft("Scaled Quest Reward", "Your bags were full when completing a scaled quest. Here is your bonus equipment reward.")
                    .AddItem(mailItem)
                    .SendMailTo(trans, MailReceiver(player, player->GetGUID().GetCounter()), MailSender(MAIL_NORMAL, 0, MAIL_STATIONERY_DEFAULT));
                CharacterDatabase.CommitTransaction(trans);

                if (WorldSession* session = player->GetSession())
                    ChatHandler(session).PSendSysMessage("Global Scaling Loot: Your bags were full; your scaled quest reward has been sent by mail.");
            }
        }
    }
}

//==================================================================================================
// Script Implementations
//==================================================================================================

GlobalScalingLoot_WorldScript::GlobalScalingLoot_WorldScript()
    : WorldScript("GlobalScalingLoot_WorldScript") {}

void GlobalScalingLoot_WorldScript::OnBeforeConfigLoad(bool /*reload*/)
{
    GlobalScalingLoot::IsConfigInit.store(false, std::memory_order_release);
}

void GlobalScalingLoot_WorldScript::OnAfterConfigLoad(bool reload)
{
    GlobalScalingLoot::LoadConfig(reload);
}

void GlobalScalingLoot_WorldScript::OnStartup()
{
    GlobalScalingLoot::BuildItemPools();
}

GlobalScalingLoot_CreatureScript::GlobalScalingLoot_CreatureScript()
    : AllCreatureScript("GlobalScalingLoot_CreatureScript") {}

void GlobalScalingLoot_CreatureScript::OnCreatureRemoveWorld(Creature* creature)
{
    if (!creature)
        return;

    std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
    GlobalScalingLoot::ProcessedCreatures.erase(creature->GetGUID().GetRawValue());
}

GlobalScalingLoot_UnitScript::GlobalScalingLoot_UnitScript()
    : UnitScript("GlobalScalingLoot_UnitScript") {}

void GlobalScalingLoot_UnitScript::OnUnitEnterCombat(Unit* unit, Unit* /*attacker*/)
{
    if (!unit)
        return;

    if (Creature* creature = unit->ToCreature())
    {
        std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
        GlobalScalingLoot::ProcessedCreatures.erase(creature->GetGUID().GetRawValue());
    }
}

GlobalScalingLoot_PlayerScript::GlobalScalingLoot_PlayerScript()
    : PlayerScript("GlobalScalingLoot_PlayerScript") {}

void GlobalScalingLoot_PlayerScript::OnPlayerBeforeSendLoot(Player* player, ObjectGuid lootGuid, Loot* loot)
{
    if (!player || !loot || lootGuid.IsEmpty())
        return;

    GlobalScalingLoot::EnsureConfigLoaded();
    Map* map = player->FindMap();
    if (!map)
        return;

    if (lootGuid.IsCreature())
    {
        if (Creature* creature = map->GetCreature(lootGuid))
            GlobalScalingLoot::ProcessCreatureLoot(player, creature, loot);
    }
    else if (lootGuid.IsGameObject())
    {
        if (GameObject* go = map->GetGameObject(lootGuid))
            GlobalScalingLoot::ProcessChestLoot(player, go, loot);
    }
}

void GlobalScalingLoot_PlayerScript::OnPlayerQuestRewardItem(Player* player, Item* item, uint32 /*count*/)
{
    if (!player || !item)
        return;

    GlobalScalingLoot::EnsureConfigLoaded();

    bool active = false;
    {
        std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
        active = GlobalScalingLoot::Enable && GlobalScalingLoot::QuestEnable;
    }

    if (!active)
        return;

    std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
    auto& vec = GlobalScalingLoot::PendingQuestRewardItems[player->GetGUID().GetRawValue()];
    if (vec.size() < 16)
        vec.push_back(item->GetEntry());
}

void GlobalScalingLoot_PlayerScript::OnPlayerCompleteQuest(Player* player, Quest const* quest)
{
    if (!player || !quest)
        return;

    std::vector<uint32> rewardedEntries;
    {
        std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
        auto it = GlobalScalingLoot::PendingQuestRewardItems.find(player->GetGUID().GetRawValue());
        if (it != GlobalScalingLoot::PendingQuestRewardItems.end())
        {
            rewardedEntries = std::move(it->second);
            GlobalScalingLoot::PendingQuestRewardItems.erase(it);
        }
    }

    if (rewardedEntries.empty())
        return;

    GlobalScalingLoot::EnsureConfigLoaded();

    bool enable = false, questEnable = false, debugLog = false;
    uint8 poolMode = GlobalScalingLoot::POOL_DISABLED;
    uint32 minPLvl = 1, maxPLvl = 79, minDelta = 3, maxIlvl = 200, exclRepeat = 1;
    bool matchChoice = true, matchFixed = true, allowFallback = false, respectFC = true, mailFull = true;
    bool allowQual[5] = {};
    std::set<uint32> excludedQuests, excludedItems;

    {
        std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
        enable         = GlobalScalingLoot::Enable;
        questEnable    = GlobalScalingLoot::QuestEnable;
        debugLog       = GlobalScalingLoot::DebugLog;
        poolMode       = GlobalScalingLoot::QuestPoolMode;
        minPLvl        = GlobalScalingLoot::QuestMinPlayerLevel;
        maxPLvl        = GlobalScalingLoot::QuestMaxPlayerLevel;
        minDelta       = GlobalScalingLoot::QuestMinLevelDelta;
        maxIlvl        = GlobalScalingLoot::QuestMaxIlvl;
        exclRepeat     = GlobalScalingLoot::QuestExcludeRepeatable;
        matchChoice    = GlobalScalingLoot::QuestMatchChoiceReward;
        matchFixed     = GlobalScalingLoot::QuestMatchFixedRewards;
        allowFallback  = GlobalScalingLoot::QuestAllowQualityFallback;
        respectFC      = GlobalScalingLoot::QuestRespectFactionAndClass;
        mailFull       = GlobalScalingLoot::QuestSendMailIfBagFull;
        for (int i = 0; i < 5; ++i)
            allowQual[i] = GlobalScalingLoot::QuestAllowQuality[i];
        excludedQuests = GlobalScalingLoot::QuestExcludedQuests;
        excludedItems  = GlobalScalingLoot::ExcludedItems;
    }

    if (!enable || !questEnable || poolMode == GlobalScalingLoot::POOL_DISABLED)
        return;

    if (excludedQuests.count(quest->GetQuestId()) > 0)
        return;

    if (exclRepeat == 2 && quest->IsRepeatable())
        return;
    if (exclRepeat == 1 && quest->IsRepeatable() && !quest->IsDaily())
        return;

    uint32 playerLevel = player->GetLevel();
    if (playerLevel < minPLvl || playerLevel > maxPLvl)
        return;

    int32 questLevel = quest->GetQuestLevel();
    if (questLevel <= 0)
        return;

    if (static_cast<int32>(playerLevel) - questLevel < static_cast<int32>(minDelta))
        return;

    for (uint32 origItemId : rewardedEntries)
    {
        bool isChoice = false;
        for (uint32 i = 0; i < QUEST_REWARD_CHOICES_COUNT; ++i)
        {
            if (quest->RewardChoiceItemId[i] == origItemId)
            {
                isChoice = true;
                break;
            }
        }

        bool isFixed = false;
        if (!isChoice)
        {
            for (uint32 i = 0; i < QUEST_REWARDS_COUNT; ++i)
            {
                if (quest->RewardItemId[i] == origItemId)
                {
                    isFixed = true;
                    break;
                }
            }
        }

        if ((isChoice && !matchChoice) || (isFixed && !matchFixed) || (!isChoice && !isFixed))
            continue;

        ItemTemplate const* origProto = sObjectMgr->GetItemTemplate(origItemId);
        if (!origProto || (origProto->Class != ITEM_CLASS_WEAPON && origProto->Class != ITEM_CLASS_ARMOR))
            continue;

        if (origProto->Quality >= 5 || !allowQual[origProto->Quality])
            continue;

        uint32 matchedId = GlobalScalingLoot::FindMatchingQuestItem(
            origProto, player, poolMode, playerLevel, maxIlvl,
            allowFallback, respectFC, excludedItems);

        if (matchedId > 0)
        {
            GlobalScalingLoot::GrantScaledQuestItem(player, matchedId, mailFull);
            if (debugLog)
            {
                LOG_INFO("module", "mod-global-scaling-loot: Quest {} (Lv {}) for {} (Lv {}) matched item {} -> bonus item {}.",
                    quest->GetQuestId(), questLevel, player->GetName(), playerLevel, origItemId, matchedId);
            }
        }
    }
}

void GlobalScalingLoot_PlayerScript::OnPlayerLogout(Player* player)
{
    if (!player)
        return;

    std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
    GlobalScalingLoot::PendingQuestRewardItems.erase(player->GetGUID().GetRawValue());
}

//==================================================================================================
// GM Commands (.gsloot)
//==================================================================================================

GlobalScalingLoot_CommandScript::GlobalScalingLoot_CommandScript()
    : CommandScript("GlobalScalingLoot_CommandScript") {}

ChatCommandTable GlobalScalingLoot_CommandScript::GetCommands() const
{
    static ChatCommandTable gslootTable =
    {
        { "info",    HandleInfoCommand,    SEC_PLAYER,        Console::No },
        { "status",  HandleStatusCommand,  SEC_PLAYER,        Console::No },
        { "test",    HandleTestCommand,    SEC_ADMINISTRATOR, Console::No },
        { "rebuild", HandleRebuildCommand, SEC_ADMINISTRATOR, Console::No }
    };

    static ChatCommandTable rootTable = { { "gsloot", gslootTable } };
    return rootTable;
}

bool GlobalScalingLoot_CommandScript::HandleInfoCommand(ChatHandler* handler)
{
    GlobalScalingLoot::EnsureConfigLoaded();

    bool enable, owEnable, qEnable, coEnable, chEnable;
    size_t mapOvCnt, coCnt, chCnt;
    uint32 qMin, qMax;
    {
        std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
        enable   = GlobalScalingLoot::Enable;
        owEnable = GlobalScalingLoot::OWEnable;
        qEnable  = GlobalScalingLoot::QuestEnable;
        qMin     = GlobalScalingLoot::QuestMinPlayerLevel;
        qMax     = GlobalScalingLoot::QuestMaxPlayerLevel;
        coEnable = GlobalScalingLoot::CreatureOverridesEnable;
        chEnable = GlobalScalingLoot::ChestOverridesEnable;
        mapOvCnt = GlobalScalingLoot::MapOverrides.size();
        coCnt    = GlobalScalingLoot::CreatureOverrides.size();
        chCnt    = GlobalScalingLoot::ChestOverrides.size();
    }

    size_t ow[5], dun[5], raid[5];
    {
        std::shared_lock<std::shared_mutex> poolLock(GlobalScalingLoot::PoolRWLock);
        for (int q = 0; q < 5; ++q)
        {
            ow[q]   = GlobalScalingLoot::Pools[GlobalScalingLoot::IDX_OVERWORLD][q].size();
            dun[q]  = GlobalScalingLoot::Pools[GlobalScalingLoot::IDX_DUNGEON][q].size();
            raid[q] = GlobalScalingLoot::Pools[GlobalScalingLoot::IDX_RAID][q].size();
        }
    }

    handler->PSendSysMessage("--- Global Scaling Loot Info ---");
    handler->PSendSysMessage("Status: {} | Overworld: {} | Quests: {} (Lv {}-{}) | MapOverrides: {}",
        enable ? "ON" : "OFF", owEnable ? "ON" : "OFF", qEnable ? "ON" : "OFF", qMin, qMax, mapOvCnt);
    handler->PSendSysMessage("Overrides -> Creatures: {} ({} entries) | Chests: {} ({} entries)",
        coEnable ? "ON" : "OFF", coCnt, chEnable ? "ON" : "OFF", chCnt);
    handler->PSendSysMessage("RAM Pool Overworld BoE -> Grey: {} | White: {} | Green: {} | Blue: {} | Epic: {}",
        ow[0], ow[1], ow[2], ow[3], ow[4]);
    handler->PSendSysMessage("RAM Pool Dungeon       -> Green: {} | Blue: {} | Epic: {}", dun[2], dun[3], dun[4]);
    handler->PSendSysMessage("RAM Pool Raid          -> Blue: {} | Epic: {}", raid[3], raid[4]);
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleStatusCommand(ChatHandler* handler)
{
    Creature* creature = handler->getSelectedCreature();
    if (!creature)
    {
        handler->PSendSysMessage("Select a creature first.");
        return false;
    }

    CreatureTemplate const* cInfo = creature->GetCreatureTemplate();
    if (!cInfo)
        return false;

    uint32 nativeMax = std::max<uint32>(1u, cInfo->maxlevel > 0 ? cInfo->maxlevel : cInfo->minlevel);
    uint32 liveLvl   = creature->GetLevel();
    int32  delta     = static_cast<int32>(liveLvl) - static_cast<int32>(nativeMax);

    size_t overrideCount = 0;
    {
        std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
        auto it = GlobalScalingLoot::CreatureOverrides.find(creature->GetEntry());
        if (it != GlobalScalingLoot::CreatureOverrides.end())
            overrideCount = it->second.size();
    }

    handler->PSendSysMessage("--- Target Loot Scaling Status ---");
    handler->PSendSysMessage("Creature: {} (Entry: {}) | Rank: {} | Native MaxLv: {} | Live Lv: {} (Delta: {:+d})",
        creature->GetName(), creature->GetEntry(), cInfo->rank, nativeMax, liveLvl, delta);
    handler->PSendSysMessage("CreatureOverrides configured for this entry: {}", overrideCount);
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleTestCommand(ChatHandler* handler, uint32 level, Optional<std::string> poolArg, Optional<std::string> qualityArg)
{
    GlobalScalingLoot::EnsureConfigLoaded();

    uint8 poolMode = GlobalScalingLoot::POOL_OVERWORLD_BOE;
    bool useCurve  = true;
    uint32 maxIlvl = 200;

    if (poolArg)
    {
        std::string p = ToLowerCopy(*poolArg);
        if (p == "dungeon" || p == "dun" || p == "2")      { poolMode = GlobalScalingLoot::POOL_DUNGEON; useCurve = false; maxIlvl = 200; }
        else if (p == "raid" || p == "3")                  { poolMode = GlobalScalingLoot::POOL_RAID;    useCurve = false; maxIlvl = 264; }
        else if (p == "all" || p == "5")                   { poolMode = GlobalScalingLoot::POOL_ALL;     useCurve = false; maxIlvl = 264; }
    }

    uint8 quality = ITEM_QUALITY_UNCOMMON;
    if (qualityArg)
    {
        std::string q = ToLowerCopy(*qualityArg);
        if (q == "grey" || q == "poor" || q == "0")          quality = ITEM_QUALITY_POOR;
        else if (q == "white" || q == "common" || q == "1")  quality = ITEM_QUALITY_NORMAL;
        else if (q == "green" || q == "uncommon" || q == "2") quality = ITEM_QUALITY_UNCOMMON;
        else if (q == "blue" || q == "rare" || q == "3")     quality = ITEM_QUALITY_RARE;
        else if (q == "epic" || q == "purple" || q == "4")   quality = ITEM_QUALITY_EPIC;
    }

    std::set<uint32> excluded;
    {
        std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
        excluded = GlobalScalingLoot::ExcludedItems;
    }

    uint32 itemId = GlobalScalingLoot::RollItemFromPools(poolMode, quality, level, 4, 0, maxIlvl, useCurve, false, excluded);
    if (itemId == 0)
    {
        handler->PSendSysMessage("No matching item found for Lv {} (Pool {}, Quality {}).", level, poolMode, GetQualityLabel(quality));
        return true;
    }

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
    handler->PSendSysMessage("Test Roll -> [{}] (ID: {}, Quality: {}, ReqLv: {}, iLvl: {}, Bonding: {})",
        proto ? proto->Name1 : "Unknown",
        itemId,
        GetQualityLabel(quality),
        proto ? proto->RequiredLevel : 0,
        proto ? proto->ItemLevel : 0,
        proto ? proto->Bonding : 0);
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleRebuildCommand(ChatHandler* handler)
{
    GlobalScalingLoot::BuildItemPools();
    handler->PSendSysMessage("Global Scaling Loot: In-memory item pools rebuilt successfully.");
    return true;
}

void AddSC_mod_global_scaling_loot()
{
    new GlobalScalingLoot_WorldScript();
    new GlobalScalingLoot_CreatureScript();
    new GlobalScalingLoot_UnitScript();
    new GlobalScalingLoot_PlayerScript();
    new GlobalScalingLoot_CommandScript();
}
