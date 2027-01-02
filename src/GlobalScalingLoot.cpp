/*
 * Copyright (C) 2016-2026 AzerothCore <http://www.azerothcore.org/>
 * Licensed under the AGPL v3 license.
 */

#include "GlobalScalingLoot.hpp"
#include "DatabaseEnv.h"
#include "DBCStores.h"
#include "SpellMgr.h"
#include "SpellInfo.h"
#include "ObjectMgr.h"
#include "ObjectAccessor.h"
#include "Group.h"
#include "World.h"
#if __has_include("WorldConfig.h")
#include "WorldConfig.h"
#endif
#include "Map.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Cell.h"
#include "CellImpl.h"
#include "Mail.h"
#include "Log.h"
#include "Random.h"
#include "WorldSession.h"
#include "MapMgr.h"
#include "Opcodes.h"
#include "SpellAuras.h"
#include "WorldPacket.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <functional>
#include <iomanip>
#include <list>
#include <map>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <type_traits>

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

    std::string TrimCopy(std::string const& str)
    {
        size_t first = str.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return "";
        size_t last = str.find_last_not_of(" \t\r\n");
        return str.substr(first, last - first + 1);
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

    // Maps Wowhead Currency IDs or direct Item IDs to AzerothCore item_template entries
    uint32 ResolveEmblemItemId(uint32 id)
    {
        switch (id)
        {
            case 42:  return 29434; // Badge of Justice (TBC)
            case 101: return 40752; // Emblem of Heroism (WotLK)
            case 102: return 40753; // Emblem of Valor (WotLK)
            case 221: return 45624; // Emblem of Conquest (WotLK)
            case 301: return 47241; // Emblem of Triumph (WotLK)
            case 341: return 49426; // Emblem of Frost (WotLK)
            default:  return id;    // Already an Item ID (or custom token)
        }
    }

    uint32 GetDefaultEmblemMinBossLevel(uint32 itemId)
    {
        switch (itemId)
        {
            case 29434: return 72; // TBC Badge of Justice -> Boss >= Lv 72
            case 40752:            // Emblem of Heroism
            case 40753:            // Emblem of Valor
            case 45624:            // Emblem of Conquest
            case 47241:            // Emblem of Triumph
            case 49426: return 82; // WotLK Emblems -> Boss >= Lv 82
            default:
            {
                if (ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId))
                    if (proto->RequiredLevel > 0)
                        return proto->RequiredLevel;
                return 72;
            }
        }
    }

    bool IsKnownBossEmblemItem(uint32 itemId)
    {
        switch (itemId)
        {
            case 29434:
            case 40752:
            case 40753:
            case 45624:
            case 47241:
            case 49426:
                return true;
            default:
                return false;
        }
    }

    bool IsEquippableGear(ItemTemplate const* proto)
    {
        if (!proto)
            return false;
        if (proto->Class != ITEM_CLASS_WEAPON && proto->Class != ITEM_CLASS_ARMOR)
            return false;
        if (proto->InventoryType == INVTYPE_NON_EQUIP || proto->InventoryType == INVTYPE_BAG ||
            proto->InventoryType == INVTYPE_TABARD || proto->InventoryType == INVTYPE_BODY ||
            proto->InventoryType == INVTYPE_AMMO || proto->InventoryType == INVTYPE_QUIVER)
            return false;
        return true;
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

    uint32 GetMaxWearableArmorSubClass(uint8 cls, uint32 level)
    {
        switch (cls)
        {
            case CLASS_WARRIOR:
            case CLASS_PALADIN:
                return (level >= 40) ? ITEM_SUBCLASS_ARMOR_PLATE : ITEM_SUBCLASS_ARMOR_MAIL;
            case CLASS_DEATH_KNIGHT:
                return ITEM_SUBCLASS_ARMOR_PLATE;
            case CLASS_HUNTER:
            case CLASS_SHAMAN:
                return (level >= 40) ? ITEM_SUBCLASS_ARMOR_MAIL : ITEM_SUBCLASS_ARMOR_LEATHER;
            case CLASS_ROGUE:
            case CLASS_DRUID:
                return ITEM_SUBCLASS_ARMOR_LEATHER;
            case CLASS_PRIEST:
            case CLASS_MAGE:
            case CLASS_WARLOCK:
            default:
                return ITEM_SUBCLASS_ARMOR_CLOTH;
        }
    }

    bool CanClassUseWeapon(uint8 cls, uint32 subClass)
    {
        switch (cls)
        {
            case CLASS_WARRIOR:
                switch (subClass)
                {
                    case ITEM_SUBCLASS_WEAPON_AXE:
                    case ITEM_SUBCLASS_WEAPON_AXE2:
                    case ITEM_SUBCLASS_WEAPON_MACE:
                    case ITEM_SUBCLASS_WEAPON_MACE2:
                    case ITEM_SUBCLASS_WEAPON_SWORD:
                    case ITEM_SUBCLASS_WEAPON_SWORD2:
                    case ITEM_SUBCLASS_WEAPON_POLEARM:
                    case ITEM_SUBCLASS_WEAPON_STAFF:
                    case ITEM_SUBCLASS_WEAPON_DAGGER:
                    case ITEM_SUBCLASS_WEAPON_FIST:
                    case ITEM_SUBCLASS_WEAPON_BOW:
                    case ITEM_SUBCLASS_WEAPON_CROSSBOW:
                    case ITEM_SUBCLASS_WEAPON_GUN:
                    case ITEM_SUBCLASS_WEAPON_THROWN:
                        return true;
                    default:
                        return false;
                }

            case CLASS_PALADIN:
            case CLASS_DEATH_KNIGHT:
                switch (subClass)
                {
                    case ITEM_SUBCLASS_WEAPON_AXE:
                    case ITEM_SUBCLASS_WEAPON_AXE2:
                    case ITEM_SUBCLASS_WEAPON_MACE:
                    case ITEM_SUBCLASS_WEAPON_MACE2:
                    case ITEM_SUBCLASS_WEAPON_SWORD:
                    case ITEM_SUBCLASS_WEAPON_SWORD2:
                    case ITEM_SUBCLASS_WEAPON_POLEARM:
                        return true;
                    default:
                        return false;
                }

            case CLASS_HUNTER:
                switch (subClass)
                {
                    case ITEM_SUBCLASS_WEAPON_AXE:
                    case ITEM_SUBCLASS_WEAPON_AXE2:
                    case ITEM_SUBCLASS_WEAPON_SWORD:
                    case ITEM_SUBCLASS_WEAPON_SWORD2:
                    case ITEM_SUBCLASS_WEAPON_POLEARM:
                    case ITEM_SUBCLASS_WEAPON_STAFF:
                    case ITEM_SUBCLASS_WEAPON_DAGGER:
                    case ITEM_SUBCLASS_WEAPON_FIST:
                    case ITEM_SUBCLASS_WEAPON_BOW:
                    case ITEM_SUBCLASS_WEAPON_CROSSBOW:
                    case ITEM_SUBCLASS_WEAPON_GUN:
                        return true;
                    default:
                        return false;
                }

            case CLASS_ROGUE:
                switch (subClass)
                {
                    case ITEM_SUBCLASS_WEAPON_DAGGER:
                    case ITEM_SUBCLASS_WEAPON_FIST:
                    case ITEM_SUBCLASS_WEAPON_AXE:
                    case ITEM_SUBCLASS_WEAPON_MACE:
                    case ITEM_SUBCLASS_WEAPON_SWORD:
                    case ITEM_SUBCLASS_WEAPON_BOW:
                    case ITEM_SUBCLASS_WEAPON_CROSSBOW:
                    case ITEM_SUBCLASS_WEAPON_GUN:
                    case ITEM_SUBCLASS_WEAPON_THROWN:
                        return true;
                    default:
                        return false;
                }

            case CLASS_PRIEST:
                switch (subClass)
                {
                    case ITEM_SUBCLASS_WEAPON_DAGGER:
                    case ITEM_SUBCLASS_WEAPON_MACE:
                    case ITEM_SUBCLASS_WEAPON_STAFF:
                    case ITEM_SUBCLASS_WEAPON_WAND:
                        return true;
                    default:
                        return false;
                }

            case CLASS_SHAMAN:
                switch (subClass)
                {
                    case ITEM_SUBCLASS_WEAPON_AXE:
                    case ITEM_SUBCLASS_WEAPON_AXE2:
                    case ITEM_SUBCLASS_WEAPON_MACE:
                    case ITEM_SUBCLASS_WEAPON_MACE2:
                    case ITEM_SUBCLASS_WEAPON_DAGGER:
                    case ITEM_SUBCLASS_WEAPON_FIST:
                    case ITEM_SUBCLASS_WEAPON_STAFF:
                        return true;
                    default:
                        return false;
                }

            case CLASS_MAGE:
            case CLASS_WARLOCK:
                switch (subClass)
                {
                    case ITEM_SUBCLASS_WEAPON_DAGGER:
                    case ITEM_SUBCLASS_WEAPON_SWORD:
                    case ITEM_SUBCLASS_WEAPON_STAFF:
                    case ITEM_SUBCLASS_WEAPON_WAND:
                        return true;
                    default:
                        return false;
                }

            case CLASS_DRUID:
                switch (subClass)
                {
                    case ITEM_SUBCLASS_WEAPON_DAGGER:
                    case ITEM_SUBCLASS_WEAPON_FIST:
                    case ITEM_SUBCLASS_WEAPON_MACE:
                    case ITEM_SUBCLASS_WEAPON_MACE2:
                    case ITEM_SUBCLASS_WEAPON_POLEARM:
                    case ITEM_SUBCLASS_WEAPON_STAFF:
                        return true;
                    default:
                        return false;
                }

            default:
                return true;
        }
    }

    bool IsItemAllowedForPersonalLoot(ItemTemplate const* proto, Player const* player, uint8 armorFilterMode, bool matchClassWeapons)
    {
        if (!proto || !player)
            return false;

        if (!IsUsableByPlayerFactionAndClass(proto, player))
            return false;

        // Safeguard: never waste a personal roll on a Unique item the player already carries
        if (proto->MaxCount > 0 && player->GetItemCount(proto->ItemId, true) >= static_cast<uint32>(proto->MaxCount))
            return false;

        uint8 cls = player->getClass();

        if (proto->Class == ITEM_CLASS_WEAPON)
        {
            if (matchClassWeapons && !CanClassUseWeapon(cls, proto->SubClass))
                return false;
            return true;
        }

        if (proto->Class == ITEM_CLASS_ARMOR)
        {
            // Accessories and Cloaks (note: Cloaks use ITEM_SUBCLASS_ARMOR_CLOTH in 3.3.5a) are usable by all classes
            if (proto->InventoryType == INVTYPE_NECK || proto->InventoryType == INVTYPE_FINGER ||
                proto->InventoryType == INVTYPE_TRINKET || proto->InventoryType == INVTYPE_CLOAK)
                return true;

            // Class-specific relics
            switch (proto->SubClass)
            {
                case ITEM_SUBCLASS_ARMOR_LIBRAM: return cls == CLASS_PALADIN;
                case ITEM_SUBCLASS_ARMOR_IDOL:   return cls == CLASS_DRUID;
                case ITEM_SUBCLASS_ARMOR_TOTEM:  return cls == CLASS_SHAMAN;
                case ITEM_SUBCLASS_ARMOR_SIGIL:  return cls == CLASS_DEATH_KNIGHT;
                case ITEM_SUBCLASS_ARMOR_SHIELD:
                    if (!matchClassWeapons)
                        return true;
                    return cls == CLASS_WARRIOR || cls == CLASS_PALADIN || cls == CLASS_SHAMAN;
                default:
                    break;
            }

            // Off-hand caster frills
            if (proto->InventoryType == INVTYPE_HOLDABLE)
            {
                if (!matchClassWeapons)
                    return true;
                return cls == CLASS_PRIEST || cls == CLASS_MAGE || cls == CLASS_WARLOCK ||
                       cls == CLASS_DRUID  || cls == CLASS_SHAMAN || cls == CLASS_PALADIN;
            }

            // Standard wearable armor slots (Cloth=1, Leather=2, Mail=3, Plate=4)
            if (proto->SubClass >= ITEM_SUBCLASS_ARMOR_CLOTH && proto->SubClass <= ITEM_SUBCLASS_ARMOR_PLATE)
            {
                if (armorFilterMode == 0)
                    return true;

                uint32 maxWearable = GetMaxWearableArmorSubClass(cls, player->GetLevel());
                if (armorFilterMode == 1)
                    return proto->SubClass <= maxWearable; // All wearable armor (preserves cross-armor BiS)
                return proto->SubClass == maxWearable;     // Primary armor type only
            }
        }

        return true;
    }

    template <typename T, typename = void>
    struct HasSessionIsHeadless : std::false_type {};
    template <typename T>
    struct HasSessionIsHeadless<T, std::void_t<decltype(std::declval<T*>()->IsHeadless())>> : std::true_type {};

    template <typename T, typename = void>
    struct HasSessionIsBot : std::false_type {};
    template <typename T>
    struct HasSessionIsBot<T, std::void_t<decltype(std::declval<T*>()->IsBot())>> : std::true_type {};

    template <typename SessionT>
    bool IsBotSessionSafe(SessionT* session)
    {
        if constexpr (HasSessionIsHeadless<SessionT>::value)
            if (session->IsHeadless())
                return true;
        if constexpr (HasSessionIsBot<SessionT>::value)
            if (session->IsBot())
                return true;
        return false;
    }

    bool IsLikelyBotPlayer(Player const* player)
    {
        if (!player)
            return true;
        WorldSession* session = const_cast<WorldSession*>(player->GetSession());
        if (!session)
            return true;
        if (IsBotSessionSafe(session))
            return true;
        std::string const& addr = session->GetRemoteAddress();
        if (addr.empty() || addr == "0.0.0.0" || addr == "<none>" || addr == "none" || addr == "<bot>" || addr == "Bot")
            return true;
        return false;
    }

    std::string FormatTimerDuration(uint32 totalSeconds)
    {
        uint32 hours   = totalSeconds / 3600u;
        uint32 minutes = (totalSeconds % 3600u) / 60u;
        uint32 seconds = totalSeconds % 60u;

        std::ostringstream oss;
        if (hours > 0)
            oss << hours << ':' << std::setw(2) << std::setfill('0') << minutes << ':' << std::setw(2) << std::setfill('0') << seconds;
        else
            oss << std::setw(2) << std::setfill('0') << minutes << ':' << std::setw(2) << std::setfill('0') << seconds;
        return oss.str();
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

    enum PersonalLootMode : uint8
    {
        PLOOT_DISABLED = 0,
        PLOOT_ON_KILL  = 1,
        PLOOT_ON_CLICK = 2
    };

    enum StatArchetype : uint8
    {
        ARCH_MELEE_STR   = 0,
        ARCH_TANK_STR    = 1,
        ARCH_MELEE_AGI   = 2,
        ARCH_TANK_AGI    = 3,
        ARCH_RANGED_AGI  = 4,
        ARCH_CASTER_DPS  = 5,
        ARCH_HEALER      = 6
    };

    enum LootSpecOverride : uint8
    {
        LOOTSPEC_AUTO      = 0,
        LOOTSPEC_ANY       = 1,
        LOOTSPEC_MELEE_STR = 2,
        LOOTSPEC_TANK_STR  = 3,
        LOOTSPEC_MELEE_AGI = 4,
        LOOTSPEC_TANK_AGI  = 5,
        LOOTSPEC_RANGED    = 6,
        LOOTSPEC_CASTER    = 7,
        LOOTSPEC_HEALER    = 8
    };

    struct StatEval
    {
        int32 Score = 0;
        bool  HasGoodStat = false;
        bool  HasBadStat  = false;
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

    struct BossEmblemRule
    {
        uint32 MapId = 0;
        uint32 ItemId = 0;
        uint32 Count = 1;
        uint32 MinBossLevel = 0; // 0 = automatic (72 TBC / 82 WotLK)
        int32  Difficulty = -1;  // -1 = any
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

    constexpr char const* ADDON_PREFIX = "GSL";

    enum TimerStartMode : uint8
    {
        TIMER_START_MANUAL       = 0,
        TIMER_START_FIRST_COMBAT = 1,
        TIMER_START_ON_ENTER     = 2
    };

    enum TimerMedal : uint8
    {
        MEDAL_NONE   = 0,
        MEDAL_BRONZE = 1,
        MEDAL_SILVER = 2,
        MEDAL_GOLD   = 3
    };

    struct TimerDiffTimes
    {
        uint32 GoldMin   = 0;
        uint32 SilverMin = 0;
        uint32 BronzeMin = 0;
    };

    struct TimerMapOverrideRule
    {
        uint32 MapId          = 0;
        int32  Difficulty     = -1;
        uint32 GoldMin        = 0;
        uint32 SilverMin      = 0;
        uint32 BronzeMin      = 0;
        uint32 MinBosses      = 0;
        uint32 FinalBossEntry = 0;
        uint32 MinTrashKills  = 0;
    };

    struct InstanceTimerState
    {
        uint32 InstanceId = 0;
        uint32 MapId      = 0;
        uint32 Difficulty = 0;
        bool   IsRaid     = false;
        std::chrono::steady_clock::time_point StartTime;
        uint32 GoldSec        = 0;
        uint32 SilverSec      = 0;
        uint32 BronzeSec      = 0;
        uint32 RequiredBosses = 1;
        uint32 FinalBossEntry = 0;
        bool   FinalBossKilled = false;
        uint32 RequiredTrash  = 0;
        uint32 TrashKilled    = 0;
        uint32 Deaths         = 0;
        uint32 PenaltySec     = 0;
        uint32 HighestBossLevel = 0;
        uint8  LastAnnouncedTier = MEDAL_GOLD;
        bool   Warned5Min     = false;
        bool   Warned1Min     = false;
        uint32 SecondsSinceAddonSync = 0;
        std::unordered_set<uint32> KilledBossEntries;
        std::unordered_set<uint64> DeadPlayerGuids;
    };

    struct LootRefRow
    {
        uint32 Item = 0;
        uint32 Reference = 0;
    };

    struct PendingPersonalLootData
    {
        uint32 CreatureEntry = 0;
        uint32 MapId = 0;
        uint8  PoolMode = POOL_DISABLED;
        uint32 GearLevel = 80;
        uint32 LevelRange = 4;
        uint32 MinIlvl = 0;
        uint32 MaxIlvl = 200;
        bool   UseWorldCurve = false;
        bool   OnlyRandGreens = false;
        uint32 MaxItems = 1;
        float  ChanceU = 0.0f;
        float  ChanceR = 0.0f;
        float  ChanceE = 0.0f;
        uint8  ArmorFilterMode = 1;
        bool   MatchClassWeapons = true;
        bool   PreferSpecStats = true;
        bool   AvoidDuplicates = true;
        bool   BadLuckProtection = true;
        float  BadLuckBonusPct = 10.0f;
        bool   IsBoss = false;
        bool   SendMailIfFull = true;
        bool   DebugLog = false;
        bool   HasUnlootedHold = false;
        std::set<uint32> ExcludedItems;
        std::unordered_set<uint64> AllowedPlayerGuids;
        std::unordered_set<uint64> ClaimedPlayerGuids;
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

    // Optional Native Low-Level Equipment Removal + Protection
    bool   RemoveNativeEquipOverworld = false;
    bool   RemoveNativeEquipDungeon   = false;
    bool   RemoveNativeEquipRaid      = false;
    bool   RemoveNativeEquipOnlyIfBonusDropped = false;
    uint32 RemoveNativeEquipMinQuality = 0;
    std::set<uint32> RemoveNativeEquipProtectedItems;

    std::set<uint32> ExcludedMaps;
    std::set<uint32> ExcludedCreatures;
    std::set<uint32> ExcludedItems;

    // Companion sync (optional read-only snapshot from mod-global-scaling config)
    std::set<uint32> CompanionForcedBosses;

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

    // 2b. Boss Emblems / Badges Config
    bool BossEmblemsEnable = true;
    bool BossEmblemsSkipIfAlreadyPresent = true;
    std::vector<BossEmblemRule> BossEmblems;

    // 2c. Personal Loot Config (0=Disabled, 1=On Kill, 2=On Corpse Click)
    uint8  PersonalLootModeCfg = PLOOT_DISABLED;
    bool   PersonalLootAffectOverworld = false;
    bool   PersonalLootAffectDungeons  = true;
    bool   PersonalLootAffectRaids     = true;
    bool   PersonalLootBossOnly        = true;
    bool   PersonalLootAllowSolo       = false;
    uint8  PersonalLootArmorFilterMode = 1;
    bool   PersonalLootMatchClassWeapons = true;
    bool   PersonalLootPreferSpecStats = true;
    float  PersonalLootChanceMultiplier = 1.0f;
    uint32 PersonalLootMaxItemsPerPlayer = 1;
    bool   PersonalLootSendMailIfBagFull = true;
    bool   PersonalLootAvoidDuplicates   = true;
    bool   PersonalLootBadLuckProtection = true;
    float  PersonalLootBadLuckBonusPct   = 10.0f;

    // 2d. Shared Group Quest Drops Config (non-personal legacy quest items -> personal per group member)
    bool GroupQuestDropsEnable          = false;
    bool GroupQuestDropsAffectOverworld = true;
    bool GroupQuestDropsAffectDungeons  = true;
    bool GroupQuestDropsAffectRaids     = false;
    std::set<uint32> GroupQuestDropsExcludedItems;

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
    bool   QuestPreferSpecStats = true;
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

    // 6. Optional Timed Instance Runs & Addon Sync Config
    bool   TimerEnable = false;
    uint8  TimerStartModeCfg = TIMER_START_FIRST_COMBAT;
    bool   TimerAffectDungeons = true;
    bool   TimerAffectRaids = true;
    bool   TimerRequireScaledInstance = true;
    float  TimerTimeMultiplier = 1.0f;
    std::string TimerGlobalScalingMultKey;
    float  TimerGlobalScalingMultWeight = 0.5f;
    bool   TimerAnnounceChat = true;
    bool   TimerShowBuffIcon = false;
    uint32 TimerBuffSpellId = 0;
    bool   TimerAddonSync = true;
    uint32 TimerAutoBossPercent = 100;
    uint32 TimerMinTrashKillsDungeon = 0;
    uint32 TimerMinTrashKillsRaid = 0;
    uint32 TimerDeathPenaltySeconds = 0;
    bool   TimerIgnoreBotDeaths = true;
    TimerDiffTimes TimerDungeonNormal = { 20, 30, 40 };
    TimerDiffTimes TimerDungeonHeroic = { 25, 35, 45 };
    TimerDiffTimes TimerRaidNormal    = { 45, 65, 90 };
    TimerDiffTimes TimerRaidHeroic    = { 55, 80, 110 };
    uint32 TimerFallbackEmblemItemId  = 47241;
    uint32 TimerRewardEmblems[4]      = { 0, 1, 2, 3 };
    uint32 TimerRewardGearRolls[4]    = { 0, 0, 1, 2 };
    bool   TimerGoldGuaranteeEpic     = true;
    bool   TimerRewardUsePersonalLoot = true;
    bool   TimerRewardBots            = false;
    bool   TimerRewardSendMailIfFull  = true;
    std::set<uint32> TimerExcludedMaps;
    std::vector<TimerMapOverrideRule> TimerMapOverrides;

    // In-memory item pools & auto-detected boss counts (protected by PoolRWLock)
    std::vector<PoolItemEntry> Pools[IDX_COUNT][5];
    std::unordered_map<uint32, uint32> AutoMapBossCounts;

    // Runtime state (protected strictly by RuntimeMutex)
    std::unordered_set<uint64> ScheduledCreatures;
    std::unordered_set<uint64> ProcessedCreatures;
    std::unordered_set<uint64> ProcessedChests;
    std::unordered_map<uint64, std::vector<uint32>> PendingQuestRewardItems;
    std::unordered_map<uint64, PendingPersonalLootData> PendingPersonalLoot;
    std::unordered_map<uint64, LootSpecOverride> PlayerLootSpecOverrides;
    std::unordered_map<uint32, InstanceTimerState> ActiveInstanceTimers;
    std::unordered_set<uint32> CompletedInstanceTimers;
    std::unordered_map<uint64, ObjectGuid> AddonSubscribers;
    std::unordered_map<uint64, uint32> PlayerBadLuckMisses;
    uint32 TimerUpdateAccumMs = 0; // Main world thread only

    void SendAddonConfigSync(Player* player);
    void SendAddonTargetSync(Player* player, Creature* creature);
    void BroadcastAddonStateToAll();

    char const* GetArchetypeLabel(StatArchetype arch)
    {
        switch (arch)
        {
            case ARCH_MELEE_STR:  return "Melee (Str)";
            case ARCH_TANK_STR:   return "Tank (Str)";
            case ARCH_MELEE_AGI:  return "Melee (Agi)";
            case ARCH_TANK_AGI:   return "Tank (Agi)";
            case ARCH_RANGED_AGI: return "Ranged (Agi)";
            case ARCH_CASTER_DPS: return "Caster DPS";
            case ARCH_HEALER:     return "Healer";
            default:              return "Unknown";
        }
    }

    char const* GetLootSpecOverrideLabel(LootSpecOverride ov)
    {
        switch (ov)
        {
            case LOOTSPEC_AUTO:      return "Auto (Active Spec)";
            case LOOTSPEC_ANY:       return "Any (Unfiltered)";
            case LOOTSPEC_MELEE_STR: return "Melee (Str)";
            case LOOTSPEC_TANK_STR:  return "Tank (Str)";
            case LOOTSPEC_MELEE_AGI: return "Melee (Agi)";
            case LOOTSPEC_TANK_AGI:  return "Tank (Agi)";
            case LOOTSPEC_RANGED:    return "Ranged (Agi)";
            case LOOTSPEC_CASTER:    return "Caster DPS";
            case LOOTSPEC_HEALER:    return "Healer";
            default:                 return "Auto";
        }
    }

    char const* GetPersonalLootModeLabel(uint8 mode)
    {
        switch (mode)
        {
            case PLOOT_ON_KILL:  return "On Kill";
            case PLOOT_ON_CLICK: return "On Corpse Click";
            default:             return "OFF";
        }
    }

    char const* GetTimerStartModeLabel(uint8 mode)
    {
        switch (mode)
        {
            case TIMER_START_MANUAL:       return "Manual";
            case TIMER_START_FIRST_COMBAT: return "First Combat";
            case TIMER_START_ON_ENTER:     return "On Enter";
            default:                       return "Manual";
        }
    }

    char const* GetMedalLabel(uint8 medal)
    {
        switch (medal)
        {
            case MEDAL_GOLD:   return "Gold";
            case MEDAL_SILVER: return "Silver";
            case MEDAL_BRONZE: return "Bronze";
            default:           return "None";
        }
    }

    std::vector<TimerMapOverrideRule> ParseTimerMapOverrides(std::string const& str)
    {
        std::vector<TimerMapOverrideRule> res;
        std::stringstream ss(str);
        std::string entry;
        while (std::getline(ss, entry, ','))
        {
            std::stringstream ss2(entry);
            TimerMapOverrideRule r;
            if (ss2 >> r.MapId >> r.Difficulty >> r.GoldMin >> r.SilverMin >> r.BronzeMin)
            {
                if (r.MapId == 0)
                    continue;
                if (ss2 >> r.MinBosses)
                    if (ss2 >> r.FinalBossEntry)
                        ss2 >> r.MinTrashKills;
                res.push_back(r);
            }
        }
        return res;
    }

    // Detects the player's active role/stat archetype from their active talent tree, presence, or form.
    StatArchetype DetectPlayerArchetype(Player* player)
    {
        if (!player)
            return ARCH_MELEE_STR;

        uint8 cls = player->getClass();
        uint32 const* tabPages = GetTalentTabPages(cls);
        uint32 treePoints[3] = { 0, 0, 0 };

        if (tabPages)
        {
            std::unordered_map<uint32, uint32> maxRankByTalent;
            for (auto const& pair : player->GetTalentMap())
            {
                PlayerTalent* pt = pair.second;
                if (!pt || pt->State == PLAYERSPELL_REMOVED || !pt->IsInSpec(player->GetActiveSpec()))
                    continue;

                if (TalentSpellPos const* pos = GetTalentSpellPos(pair.first))
                {
                    uint32 pts = static_cast<uint32>(pos->rank) + 1u;
                    auto& cur = maxRankByTalent[pos->talent_id];
                    if (pts > cur)
                        cur = pts;
                }
            }

            for (auto const& kv : maxRankByTalent)
            {
                if (TalentEntry const* tInfo = sTalentStore.LookupEntry(kv.first))
                {
                    for (uint8 t = 0; t < 3; ++t)
                    {
                        if (tInfo->TalentTab == tabPages[t])
                        {
                            treePoints[t] += kv.second;
                            break;
                        }
                    }
                }
            }
        }

        int32 domTree = -1;
        uint32 bestPts = 0;
        for (int32 t = 0; t < 3; ++t)
        {
            if (treePoints[t] > bestPts)
            {
                bestPts = treePoints[t];
                domTree = t;
            }
        }

        switch (cls)
        {
            case CLASS_WARRIOR:
                return (domTree == 2) ? ARCH_TANK_STR : ARCH_MELEE_STR;

            case CLASS_PALADIN:
                if (domTree == 0) return ARCH_HEALER;    // Holy
                if (domTree == 1) return ARCH_TANK_STR;  // Protection
                return ARCH_MELEE_STR;                   // Retribution (or leveling < Lv 10)

            case CLASS_HUNTER:
                return ARCH_RANGED_AGI;

            case CLASS_ROGUE:
                return ARCH_MELEE_AGI;

            case CLASS_PRIEST:
                return (domTree == 2) ? ARCH_CASTER_DPS : ARCH_HEALER;

            case CLASS_DEATH_KNIGHT:
            {
                // In WotLK 3.3.5a all 3 DK trees can tank or DPS: detect Tank via Frost Presence (48263) or equipped Defense rating.
                bool hasFrostPresence = player->HasAura(48263);
                bool hasDefenseGear = (player->GetUInt32Value(PLAYER_FIELD_COMBAT_RATING_1 + CR_DEFENSE_SKILL) > 0);
                return (hasFrostPresence || hasDefenseGear) ? ARCH_TANK_STR : ARCH_MELEE_STR;
            }

            case CLASS_SHAMAN:
                if (domTree == 0) return ARCH_CASTER_DPS; // Elemental
                if (domTree == 2) return ARCH_HEALER;     // Restoration
                return ARCH_MELEE_AGI;                    // Enhancement (or leveling < Lv 10)

            case CLASS_MAGE:
            case CLASS_WARLOCK:
                return ARCH_CASTER_DPS;

            case CLASS_DRUID:
                if (domTree == 0) return ARCH_CASTER_DPS; // Balance
                if (domTree == 2) return ARCH_HEALER;     // Restoration
                if (domTree == 1 && (player->GetShapeshiftForm() == FORM_BEAR || player->GetShapeshiftForm() == FORM_DIREBEAR))
                    return ARCH_TANK_AGI;                 // Feral Bear
                return ARCH_MELEE_AGI;                    // Feral Cat (or leveling < Lv 10)

            default:
                return ARCH_MELEE_STR;
        }
    }

    LootSpecOverride GetPlayerLootSpecOverride(Player const* player)
    {
        if (!player)
            return LOOTSPEC_AUTO;

        std::lock_guard<std::mutex> lock(RuntimeMutex);
        auto it = PlayerLootSpecOverrides.find(player->GetGUID().GetRawValue());
        return (it != PlayerLootSpecOverrides.end()) ? it->second : LOOTSPEC_AUTO;
    }

    // Returns false if player explicitly chose ".gsloot lootspec any" (unfiltered stats).
    bool ResolveEffectiveLootSpec(Player* player, StatArchetype& outArch)
    {
        if (!player)
            return false;

        LootSpecOverride ov = GetPlayerLootSpecOverride(player);
        switch (ov)
        {
            case LOOTSPEC_ANY:       return false;
            case LOOTSPEC_MELEE_STR: outArch = ARCH_MELEE_STR;  return true;
            case LOOTSPEC_TANK_STR:  outArch = ARCH_TANK_STR;   return true;
            case LOOTSPEC_MELEE_AGI: outArch = ARCH_MELEE_AGI;  return true;
            case LOOTSPEC_TANK_AGI:  outArch = ARCH_TANK_AGI;   return true;
            case LOOTSPEC_RANGED:    outArch = ARCH_RANGED_AGI; return true;
            case LOOTSPEC_CASTER:    outArch = ARCH_CASTER_DPS; return true;
            case LOOTSPEC_HEALER:    outArch = ARCH_HEALER;     return true;
            case LOOTSPEC_AUTO:
            default:
                outArch = DetectPlayerArchetype(player);
                return true;
        }
    }

    int32 GetStatWeightForSpec(StatArchetype arch, uint8 playerClass, uint32 statType)
    {
        switch (arch)
        {
            case ARCH_TANK_STR:
                switch (statType)
                {
                    case ITEM_MOD_DEFENSE_SKILL_RATING:
                    case ITEM_MOD_DODGE_RATING:
                    case ITEM_MOD_PARRY_RATING:         return 3;
                    case ITEM_MOD_BLOCK_RATING:
                    case ITEM_MOD_BLOCK_VALUE:          return (playerClass == CLASS_DEATH_KNIGHT) ? -3 : 3;
                    case ITEM_MOD_STAMINA:
                    case ITEM_MOD_STRENGTH:
                    case ITEM_MOD_EXPERTISE_RATING:
                    case ITEM_MOD_HIT_RATING:
                    case ITEM_MOD_HIT_MELEE_RATING:     return 2;
                    case ITEM_MOD_AGILITY:
                    case ITEM_MOD_ATTACK_POWER:
                    case ITEM_MOD_HEALTH:
                    case ITEM_MOD_HEALTH_REGEN:         return 1;
                    case ITEM_MOD_INTELLECT:
                    case ITEM_MOD_SPIRIT:
                    case ITEM_MOD_SPELL_POWER:
                    case ITEM_MOD_SPELL_HEALING_DONE:
                    case ITEM_MOD_SPELL_DAMAGE_DONE:
                    case ITEM_MOD_MANA_REGENERATION:
                    case ITEM_MOD_MANA:
                    case ITEM_MOD_HIT_SPELL_RATING:
                    case ITEM_MOD_CRIT_SPELL_RATING:
                    case ITEM_MOD_HASTE_SPELL_RATING:
                    case ITEM_MOD_SPELL_PENETRATION:
                    case ITEM_MOD_RANGED_ATTACK_POWER:  return -4;
                    default:                            return 0;
                }

            case ARCH_MELEE_STR:
                switch (statType)
                {
                    case ITEM_MOD_STRENGTH:
                    case ITEM_MOD_ATTACK_POWER:
                    case ITEM_MOD_CRIT_RATING:
                    case ITEM_MOD_CRIT_MELEE_RATING:
                    case ITEM_MOD_HIT_RATING:
                    case ITEM_MOD_HIT_MELEE_RATING:
                    case ITEM_MOD_EXPERTISE_RATING:
                    case ITEM_MOD_ARMOR_PENETRATION_RATING:
                    case ITEM_MOD_HASTE_RATING:
                    case ITEM_MOD_HASTE_MELEE_RATING:   return 3;
                    case ITEM_MOD_AGILITY:
                    case ITEM_MOD_STAMINA:              return 1;
                    case ITEM_MOD_DEFENSE_SKILL_RATING:
                    case ITEM_MOD_DODGE_RATING:
                    case ITEM_MOD_PARRY_RATING:
                    case ITEM_MOD_BLOCK_RATING:
                    case ITEM_MOD_BLOCK_VALUE:          return -3;
                    case ITEM_MOD_INTELLECT:
                    case ITEM_MOD_SPIRIT:
                    case ITEM_MOD_SPELL_POWER:
                    case ITEM_MOD_SPELL_HEALING_DONE:
                    case ITEM_MOD_SPELL_DAMAGE_DONE:
                    case ITEM_MOD_MANA_REGENERATION:
                    case ITEM_MOD_MANA:
                    case ITEM_MOD_HIT_SPELL_RATING:
                    case ITEM_MOD_CRIT_SPELL_RATING:
                    case ITEM_MOD_HASTE_SPELL_RATING:
                    case ITEM_MOD_SPELL_PENETRATION:
                    case ITEM_MOD_RANGED_ATTACK_POWER:  return -4;
                    default:                            return 0;
                }

            case ARCH_MELEE_AGI:
                switch (statType)
                {
                    case ITEM_MOD_AGILITY:
                    case ITEM_MOD_ATTACK_POWER:
                    case ITEM_MOD_CRIT_RATING:
                    case ITEM_MOD_CRIT_MELEE_RATING:
                    case ITEM_MOD_HIT_RATING:
                    case ITEM_MOD_HIT_MELEE_RATING:
                    case ITEM_MOD_EXPERTISE_RATING:
                    case ITEM_MOD_HASTE_RATING:
                    case ITEM_MOD_HASTE_MELEE_RATING:
                    case ITEM_MOD_ARMOR_PENETRATION_RATING: return 3;
                    case ITEM_MOD_STAMINA:
                    case ITEM_MOD_STRENGTH:             return 1;
                    case ITEM_MOD_INTELLECT:            return (playerClass == CLASS_SHAMAN) ? 1 : -4;
                    case ITEM_MOD_SPELL_POWER:
                    case ITEM_MOD_SPELL_DAMAGE_DONE:    return (playerClass == CLASS_SHAMAN) ? 1 : -4;
                    case ITEM_MOD_DEFENSE_SKILL_RATING:
                    case ITEM_MOD_DODGE_RATING:
                    case ITEM_MOD_PARRY_RATING:
                    case ITEM_MOD_BLOCK_RATING:
                    case ITEM_MOD_BLOCK_VALUE:          return -3;
                    case ITEM_MOD_SPIRIT:
                    case ITEM_MOD_MANA_REGENERATION:
                    case ITEM_MOD_SPELL_HEALING_DONE:
                    case ITEM_MOD_RANGED_ATTACK_POWER:
                    case ITEM_MOD_SPELL_PENETRATION:    return -4;
                    default:                            return 0;
                }

            case ARCH_TANK_AGI:
                switch (statType)
                {
                    case ITEM_MOD_AGILITY:
                    case ITEM_MOD_STAMINA:
                    case ITEM_MOD_DODGE_RATING:
                    case ITEM_MOD_DEFENSE_SKILL_RATING: return 3;
                    case ITEM_MOD_EXPERTISE_RATING:
                    case ITEM_MOD_HIT_RATING:
                    case ITEM_MOD_HIT_MELEE_RATING:
                    case ITEM_MOD_ATTACK_POWER:
                    case ITEM_MOD_STRENGTH:
                    case ITEM_MOD_CRIT_RATING:          return 2;
                    case ITEM_MOD_INTELLECT:
                    case ITEM_MOD_SPIRIT:
                    case ITEM_MOD_SPELL_POWER:
                    case ITEM_MOD_SPELL_HEALING_DONE:
                    case ITEM_MOD_SPELL_DAMAGE_DONE:
                    case ITEM_MOD_MANA_REGENERATION:
                    case ITEM_MOD_MANA:
                    case ITEM_MOD_PARRY_RATING:
                    case ITEM_MOD_BLOCK_RATING:
                    case ITEM_MOD_BLOCK_VALUE:
                    case ITEM_MOD_RANGED_ATTACK_POWER:  return -4;
                    default:                            return 0;
                }

            case ARCH_RANGED_AGI:
                switch (statType)
                {
                    case ITEM_MOD_AGILITY:
                    case ITEM_MOD_ATTACK_POWER:
                    case ITEM_MOD_RANGED_ATTACK_POWER:
                    case ITEM_MOD_CRIT_RATING:
                    case ITEM_MOD_CRIT_RANGED_RATING:
                    case ITEM_MOD_HIT_RATING:
                    case ITEM_MOD_HIT_RANGED_RATING:
                    case ITEM_MOD_ARMOR_PENETRATION_RATING:
                    case ITEM_MOD_HASTE_RATING:
                    case ITEM_MOD_HASTE_RANGED_RATING:  return 3;
                    case ITEM_MOD_INTELLECT:
                    case ITEM_MOD_STAMINA:
                    case ITEM_MOD_MANA_REGENERATION:    return 1;
                    case ITEM_MOD_STRENGTH:
                    case ITEM_MOD_SPIRIT:
                    case ITEM_MOD_SPELL_POWER:
                    case ITEM_MOD_SPELL_HEALING_DONE:
                    case ITEM_MOD_SPELL_DAMAGE_DONE:
                    case ITEM_MOD_EXPERTISE_RATING:
                    case ITEM_MOD_DEFENSE_SKILL_RATING:
                    case ITEM_MOD_DODGE_RATING:
                    case ITEM_MOD_PARRY_RATING:
                    case ITEM_MOD_BLOCK_RATING:
                    case ITEM_MOD_BLOCK_VALUE:
                    case ITEM_MOD_HIT_SPELL_RATING:
                    case ITEM_MOD_CRIT_SPELL_RATING:
                    case ITEM_MOD_HASTE_SPELL_RATING:   return -4;
                    default:                            return 0;
                }

            case ARCH_CASTER_DPS:
                switch (statType)
                {
                    case ITEM_MOD_INTELLECT:
                    case ITEM_MOD_SPELL_POWER:
                    case ITEM_MOD_SPELL_DAMAGE_DONE:
                    case ITEM_MOD_HIT_RATING:
                    case ITEM_MOD_HIT_SPELL_RATING:
                    case ITEM_MOD_CRIT_RATING:
                    case ITEM_MOD_CRIT_SPELL_RATING:
                    case ITEM_MOD_HASTE_RATING:
                    case ITEM_MOD_HASTE_SPELL_RATING:   return 3;
                    case ITEM_MOD_SPIRIT:               return (playerClass == CLASS_SHAMAN) ? 0 : 2;
                    case ITEM_MOD_MANA_REGENERATION:    return (playerClass == CLASS_SHAMAN) ? 1 : 0;
                    case ITEM_MOD_STAMINA:
                    case ITEM_MOD_MANA:
                    case ITEM_MOD_SPELL_PENETRATION:    return 1;
                    case ITEM_MOD_STRENGTH:
                    case ITEM_MOD_AGILITY:
                    case ITEM_MOD_ATTACK_POWER:
                    case ITEM_MOD_RANGED_ATTACK_POWER:
                    case ITEM_MOD_ARMOR_PENETRATION_RATING:
                    case ITEM_MOD_EXPERTISE_RATING:
                    case ITEM_MOD_DEFENSE_SKILL_RATING:
                    case ITEM_MOD_DODGE_RATING:
                    case ITEM_MOD_PARRY_RATING:
                    case ITEM_MOD_BLOCK_RATING:
                    case ITEM_MOD_BLOCK_VALUE:
                    case ITEM_MOD_HIT_MELEE_RATING:
                    case ITEM_MOD_HIT_RANGED_RATING:
                    case ITEM_MOD_CRIT_MELEE_RATING:
                    case ITEM_MOD_CRIT_RANGED_RATING:
                    case ITEM_MOD_HASTE_MELEE_RATING:
                    case ITEM_MOD_HASTE_RANGED_RATING:  return -4;
                    default:                            return 0;
                }

            case ARCH_HEALER:
                switch (statType)
                {
                    case ITEM_MOD_INTELLECT:
                    case ITEM_MOD_SPELL_POWER:
                    case ITEM_MOD_SPELL_HEALING_DONE:
                    case ITEM_MOD_HASTE_RATING:
                    case ITEM_MOD_HASTE_SPELL_RATING:
                    case ITEM_MOD_CRIT_RATING:
                    case ITEM_MOD_CRIT_SPELL_RATING:
                    case ITEM_MOD_MANA_REGENERATION:    return 3;
                    case ITEM_MOD_SPIRIT:               return (playerClass == CLASS_PRIEST || playerClass == CLASS_DRUID) ? 3 : 1;
                    case ITEM_MOD_STAMINA:
                    case ITEM_MOD_MANA:                 return 1;
                    case ITEM_MOD_HIT_RATING:
                    case ITEM_MOD_HIT_SPELL_RATING:
                    case ITEM_MOD_SPELL_PENETRATION:    return -3;
                    case ITEM_MOD_STRENGTH:
                    case ITEM_MOD_AGILITY:
                    case ITEM_MOD_ATTACK_POWER:
                    case ITEM_MOD_RANGED_ATTACK_POWER:
                    case ITEM_MOD_ARMOR_PENETRATION_RATING:
                    case ITEM_MOD_EXPERTISE_RATING:
                    case ITEM_MOD_DEFENSE_SKILL_RATING:
                    case ITEM_MOD_DODGE_RATING:
                    case ITEM_MOD_PARRY_RATING:
                    case ITEM_MOD_BLOCK_RATING:
                    case ITEM_MOD_BLOCK_VALUE:
                    case ITEM_MOD_HIT_MELEE_RATING:
                    case ITEM_MOD_HIT_RANGED_RATING:
                    case ITEM_MOD_CRIT_MELEE_RATING:
                    case ITEM_MOD_CRIT_RANGED_RATING:
                    case ITEM_MOD_HASTE_MELEE_RATING:
                    case ITEM_MOD_HASTE_RANGED_RATING:  return -4;
                    default:                            return 0;
                }
        }

        return 0;
    }

    void AccumulateStatScore(StatArchetype arch, uint8 playerClass, uint32 statType, StatEval& eval)
    {
        int32 w = GetStatWeightForSpec(arch, playerClass, statType);
        eval.Score += w;
        if (w >= 2)
            eval.HasGoodStat = true;
        else if (w <= -3)
            eval.HasBadStat = true;
    }

    void EvaluateSpellForSpec(uint32 spellId, StatArchetype arch, uint8 playerClass, StatEval& eval)
    {
        SpellInfo const* sp = sSpellMgr->GetSpellInfo(spellId);
        if (!sp)
            return;

        for (uint8 e = 0; e < MAX_SPELL_EFFECTS; ++e)
        {
            switch (sp->Effects[e].ApplyAuraName)
            {
                case SPELL_AURA_MOD_DAMAGE_DONE:         AccumulateStatScore(arch, playerClass, ITEM_MOD_SPELL_POWER, eval); break;
                case SPELL_AURA_MOD_HEALING_DONE:        AccumulateStatScore(arch, playerClass, ITEM_MOD_SPELL_HEALING_DONE, eval); break;
                case SPELL_AURA_MOD_ATTACK_POWER:        AccumulateStatScore(arch, playerClass, ITEM_MOD_ATTACK_POWER, eval); break;
                case SPELL_AURA_MOD_RANGED_ATTACK_POWER: AccumulateStatScore(arch, playerClass, ITEM_MOD_RANGED_ATTACK_POWER, eval); break;
                case SPELL_AURA_MOD_POWER_REGEN:         AccumulateStatScore(arch, playerClass, ITEM_MOD_MANA_REGENERATION, eval); break;
                case SPELL_AURA_MOD_SHIELD_BLOCKVALUE:   AccumulateStatScore(arch, playerClass, ITEM_MOD_BLOCK_VALUE, eval); break;
                case SPELL_AURA_MOD_SPELL_HIT_CHANCE:    AccumulateStatScore(arch, playerClass, ITEM_MOD_HIT_SPELL_RATING, eval); break;
                case SPELL_AURA_MOD_SPELL_CRIT_CHANCE:   AccumulateStatScore(arch, playerClass, ITEM_MOD_CRIT_SPELL_RATING, eval); break;
                case SPELL_AURA_MOD_HIT_CHANCE:          AccumulateStatScore(arch, playerClass, ITEM_MOD_HIT_MELEE_RATING, eval); break;
                case SPELL_AURA_MOD_CRIT_PCT:            AccumulateStatScore(arch, playerClass, ITEM_MOD_CRIT_MELEE_RATING, eval); break;
                case SPELL_AURA_MOD_DODGE_PERCENT:       AccumulateStatScore(arch, playerClass, ITEM_MOD_DODGE_RATING, eval); break;
                case SPELL_AURA_MOD_PARRY_PERCENT:       AccumulateStatScore(arch, playerClass, ITEM_MOD_PARRY_RATING, eval); break;
                case SPELL_AURA_MOD_BLOCK_PERCENT:       AccumulateStatScore(arch, playerClass, ITEM_MOD_BLOCK_RATING, eval); break;

                case SPELL_AURA_MOD_STAT:
                {
                    switch (sp->Effects[e].MiscValue)
                    {
                        case STAT_STRENGTH:  AccumulateStatScore(arch, playerClass, ITEM_MOD_STRENGTH, eval); break;
                        case STAT_AGILITY:   AccumulateStatScore(arch, playerClass, ITEM_MOD_AGILITY, eval); break;
                        case STAT_STAMINA:   AccumulateStatScore(arch, playerClass, ITEM_MOD_STAMINA, eval); break;
                        case STAT_INTELLECT: AccumulateStatScore(arch, playerClass, ITEM_MOD_INTELLECT, eval); break;
                        case STAT_SPIRIT:    AccumulateStatScore(arch, playerClass, ITEM_MOD_SPIRIT, eval); break;
                        default: break;
                    }
                    break;
                }

                case SPELL_AURA_MOD_RATING:
                {
                    uint32 mask = static_cast<uint32>(sp->Effects[e].MiscValue);
                    if (mask & (1u << CR_DEFENSE_SKILL))    AccumulateStatScore(arch, playerClass, ITEM_MOD_DEFENSE_SKILL_RATING, eval);
                    if (mask & (1u << CR_DODGE))            AccumulateStatScore(arch, playerClass, ITEM_MOD_DODGE_RATING, eval);
                    if (mask & (1u << CR_PARRY))            AccumulateStatScore(arch, playerClass, ITEM_MOD_PARRY_RATING, eval);
                    if (mask & (1u << CR_BLOCK))            AccumulateStatScore(arch, playerClass, ITEM_MOD_BLOCK_RATING, eval);
                    if (mask & (1u << CR_HIT_MELEE))        AccumulateStatScore(arch, playerClass, ITEM_MOD_HIT_MELEE_RATING, eval);
                    if (mask & (1u << CR_HIT_RANGED))       AccumulateStatScore(arch, playerClass, ITEM_MOD_HIT_RANGED_RATING, eval);
                    if (mask & (1u << CR_HIT_SPELL))        AccumulateStatScore(arch, playerClass, ITEM_MOD_HIT_SPELL_RATING, eval);
                    if (mask & (1u << CR_CRIT_MELEE))       AccumulateStatScore(arch, playerClass, ITEM_MOD_CRIT_MELEE_RATING, eval);
                    if (mask & (1u << CR_CRIT_RANGED))      AccumulateStatScore(arch, playerClass, ITEM_MOD_CRIT_RANGED_RATING, eval);
                    if (mask & (1u << CR_CRIT_SPELL))       AccumulateStatScore(arch, playerClass, ITEM_MOD_CRIT_SPELL_RATING, eval);
                    if (mask & (1u << CR_HASTE_MELEE))      AccumulateStatScore(arch, playerClass, ITEM_MOD_HASTE_MELEE_RATING, eval);
                    if (mask & (1u << CR_HASTE_RANGED))     AccumulateStatScore(arch, playerClass, ITEM_MOD_HASTE_RANGED_RATING, eval);
                    if (mask & (1u << CR_HASTE_SPELL))      AccumulateStatScore(arch, playerClass, ITEM_MOD_HASTE_SPELL_RATING, eval);
                    if (mask & (1u << CR_EXPERTISE))        AccumulateStatScore(arch, playerClass, ITEM_MOD_EXPERTISE_RATING, eval);
                    if (mask & (1u << CR_ARMOR_PENETRATION)) AccumulateStatScore(arch, playerClass, ITEM_MOD_ARMOR_PENETRATION_RATING, eval);
                    break;
                }

                default:
                    break;
            }
        }
    }

    StatEval EvaluateItemTemplateForSpec(ItemTemplate const* proto, StatArchetype arch, uint8 playerClass)
    {
        StatEval eval;
        if (!proto)
            return eval;

        uint32 statCount = std::min<uint32>(proto->StatsCount, MAX_ITEM_PROTO_STATS);
        for (uint32 i = 0; i < statCount; ++i)
        {
            if (proto->ItemStat[i].ItemStatValue > 0)
                AccumulateStatScore(arch, playerClass, proto->ItemStat[i].ItemStatType, eval);
        }

        for (auto const& spellData : proto->Spells)
        {
            if (spellData.SpellId > 0 &&
                (spellData.SpellTrigger == ITEM_SPELLTRIGGER_ON_EQUIP || spellData.SpellTrigger == ITEM_SPELLTRIGGER_ON_USE))
            {
                EvaluateSpellForSpec(static_cast<uint32>(spellData.SpellId), arch, playerClass, eval);
            }
        }

        // Slot-specific role hints (Shields for melee DPS, caster Holdables for physical specs)
        if (proto->Class == ITEM_CLASS_ARMOR)
        {
            if (proto->SubClass == ITEM_SUBCLASS_ARMOR_SHIELD &&
                (arch == ARCH_MELEE_STR || arch == ARCH_MELEE_AGI || arch == ARCH_RANGED_AGI))
                eval.HasBadStat = true;

            if (proto->InventoryType == INVTYPE_HOLDABLE &&
                (arch == ARCH_MELEE_STR || arch == ARCH_TANK_STR || arch == ARCH_MELEE_AGI || arch == ARCH_TANK_AGI || arch == ARCH_RANGED_AGI))
                eval.HasBadStat = true;
        }

        return eval;
    }

    void EvaluateEnchantmentForSpec(uint32 enchId, StatArchetype arch, uint8 playerClass, StatEval& eval)
    {
        if (enchId == 0)
            return;

        SpellItemEnchantmentEntry const* ench = sSpellItemEnchantmentStore.LookupEntry(enchId);
        if (!ench)
            return;

        for (uint8 i = 0; i < MAX_SPELL_ITEM_ENCHANTMENT_EFFECTS; ++i)
        {
            if (ench->type[i] == ITEM_ENCHANTMENT_TYPE_STAT)
                AccumulateStatScore(arch, playerClass, ench->spellid[i], eval);
            else if (ench->type[i] == ITEM_ENCHANTMENT_TYPE_EQUIP_SPELL)
                EvaluateSpellForSpec(ench->spellid[i], arch, playerClass, eval);
        }
    }

    StatEval EvaluateRandomPropForSpec(int32 randomPropId, StatArchetype arch, uint8 playerClass)
    {
        StatEval eval;
        if (randomPropId > 0)
        {
            if (ItemRandomPropertiesEntry const* entry = sItemRandomPropertiesStore.LookupEntry(static_cast<uint32>(randomPropId)))
            {
                for (uint32 enchId : entry->Enchantment)
                    EvaluateEnchantmentForSpec(enchId, arch, playerClass, eval);
            }
        }
        else if (randomPropId < 0)
        {
            uint32 suffixId = static_cast<uint32>(-static_cast<int64>(randomPropId));
            if (ItemRandomSuffixEntry const* entry = sItemRandomSuffixStore.LookupEntry(suffixId))
            {
                for (uint32 enchId : entry->Enchantment)
                    EvaluateEnchantmentForSpec(enchId, arch, playerClass, eval);
            }
        }
        return eval;
    }

    // Rolls a valid Blizzard RandomProperty/Suffix for itemId, re-rolling up to 40 times to match player's spec.
    int32 RollSpecMatchedRandomProperty(uint32 itemId, Player* player, bool preferSpecStats)
    {
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
        if (!proto || (proto->RandomProperty == 0 && proto->RandomSuffix == 0))
            return 0;

        if (!preferSpecStats || !player)
            return Item::GenerateItemRandomPropertyId(itemId);

        StatArchetype arch = ARCH_MELEE_STR;
        if (!ResolveEffectiveLootSpec(player, arch))
            return Item::GenerateItemRandomPropertyId(itemId);

        uint8 playerClass = player->getClass();

        int32 bestProp  = 0;
        int32 bestTier  = -1;
        int32 bestScore = -10000;

        for (uint32 attempt = 0; attempt < 40; ++attempt)
        {
            int32 prop = Item::GenerateItemRandomPropertyId(itemId);
            if (prop == 0)
                continue;

            StatEval ev = EvaluateRandomPropForSpec(prop, arch, playerClass);
            int32 tier = (!ev.HasBadStat && ev.HasGoodStat) ? 2 : (!ev.HasBadStat ? 1 : 0);

            if (tier > bestTier || (tier == bestTier && ev.Score > bestScore))
            {
                bestTier  = tier;
                bestScore = ev.Score;
                bestProp  = prop;

                // Stop early on a strong, clean spec match (e.g. Int+Spi, Str+Stam+Crit, Def+Dodge)
                if (bestTier == 2 && bestScore >= 4)
                    break;
            }
        }

        return bestProp != 0 ? bestProp : Item::GenerateItemRandomPropertyId(itemId);
    }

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

    // Supports: "MapId EmblemOrCurrencyId Count [MinBossLevel] [Difficulty], ..."
    std::vector<BossEmblemRule> ParseBossEmblems(std::string const& str)
    {
        std::vector<BossEmblemRule> res;
        std::stringstream ss(str);
        std::string entry;
        while (std::getline(ss, entry, ','))
        {
            std::stringstream ss2(entry);
            uint32 mapId = 0, rawId = 0, count = 0;
            if (ss2 >> mapId >> rawId >> count)
            {
                if (mapId == 0 || rawId == 0 || count == 0)
                    continue;

                BossEmblemRule rule;
                rule.MapId        = mapId;
                rule.ItemId       = ResolveEmblemItemId(rawId);
                rule.Count        = std::clamp<uint32>(count, 1u, 100u);
                rule.MinBossLevel = 0;
                rule.Difficulty   = -1;

                uint32 minLvl = 0;
                int32 diff = -1;
                if (ss2 >> minLvl)
                {
                    rule.MinBossLevel = minLvl;
                    if (ss2 >> diff)
                        rule.Difficulty = diff;
                }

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

        RemoveNativeEquipOverworld          = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Overworld.RemoveNativeEquipment", false);
        RemoveNativeEquipDungeon            = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Dungeon.RemoveNativeEquipment", false);
        RemoveNativeEquipRaid               = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Raid.RemoveNativeEquipment", false);
        RemoveNativeEquipOnlyIfBonusDropped = sConfigMgr->GetOption<bool>("GlobalScalingLoot.RemoveNativeEquipment.OnlyIfBonusDropped", false);
        RemoveNativeEquipMinQuality         = std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.RemoveNativeEquipment.MinQuality", 0), 4u);
        RemoveNativeEquipProtectedItems     = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.RemoveNativeEquipment.ProtectedItems", ""));

        ExcludedMaps      = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.ExcludedMaps", ""));
        ExcludedCreatures = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.ExcludedCreatures", ""));
        ExcludedItems     = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.ExcludedItems", ""));

        // Optional awareness of mod-global-scaling forced bosses (zero compile-time dependency)
        CompanionForcedBosses = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScaling.ForceBossCreatures", ""));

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

        // 2b. Boss Emblems / Badges
        BossEmblemsEnable               = sConfigMgr->GetOption<bool>("GlobalScalingLoot.BossEmblems.Enable", true);
        BossEmblemsSkipIfAlreadyPresent = sConfigMgr->GetOption<bool>("GlobalScalingLoot.BossEmblems.SkipIfAlreadyPresent", true);
        BossEmblems                     = ParseBossEmblems(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.BossEmblems.List", ""));

        // 2c. Personal Loot
        PersonalLootModeCfg           = static_cast<uint8>(std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.PersonalLoot.Mode", 0), 2u));
        PersonalLootAffectOverworld   = sConfigMgr->GetOption<bool>("GlobalScalingLoot.PersonalLoot.AffectOverworld", false);
        PersonalLootAffectDungeons    = sConfigMgr->GetOption<bool>("GlobalScalingLoot.PersonalLoot.AffectDungeons", true);
        PersonalLootAffectRaids       = sConfigMgr->GetOption<bool>("GlobalScalingLoot.PersonalLoot.AffectRaids", true);
        PersonalLootBossOnly          = sConfigMgr->GetOption<bool>("GlobalScalingLoot.PersonalLoot.BossOnly", true);
        PersonalLootAllowSolo         = sConfigMgr->GetOption<bool>("GlobalScalingLoot.PersonalLoot.AllowSolo", false);
        PersonalLootArmorFilterMode   = static_cast<uint8>(std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.PersonalLoot.ArmorFilterMode", 1), 2u));
        PersonalLootMatchClassWeapons = sConfigMgr->GetOption<bool>("GlobalScalingLoot.PersonalLoot.MatchClassWeapons", true);
        PersonalLootPreferSpecStats   = sConfigMgr->GetOption<bool>("GlobalScalingLoot.PersonalLoot.PreferSpecStats", true);
        PersonalLootChanceMultiplier  = std::clamp(sConfigMgr->GetOption<float>("GlobalScalingLoot.PersonalLoot.ChanceMultiplier", 1.0f), 0.01f, 10.0f);
        PersonalLootMaxItemsPerPlayer = std::clamp<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.PersonalLoot.MaxItemsPerPlayer", 1), 1u, 4u);
        PersonalLootSendMailIfBagFull = sConfigMgr->GetOption<bool>("GlobalScalingLoot.PersonalLoot.SendMailIfBagFull", true);
        PersonalLootAvoidDuplicates   = sConfigMgr->GetOption<bool>("GlobalScalingLoot.PersonalLoot.AvoidEquippedDuplicates", true);
        PersonalLootBadLuckProtection = sConfigMgr->GetOption<bool>("GlobalScalingLoot.PersonalLoot.BadLuckProtection", true);
        PersonalLootBadLuckBonusPct   = std::clamp(sConfigMgr->GetOption<float>("GlobalScalingLoot.PersonalLoot.BadLuckBonusPct", 10.0f), 1.0f, 50.0f);

        // 2d. Shared Group Quest Drops
        GroupQuestDropsEnable          = sConfigMgr->GetOption<bool>("GlobalScalingLoot.GroupQuestDrops.Enable", false);
        GroupQuestDropsAffectOverworld = sConfigMgr->GetOption<bool>("GlobalScalingLoot.GroupQuestDrops.AffectOverworld", true);
        GroupQuestDropsAffectDungeons  = sConfigMgr->GetOption<bool>("GlobalScalingLoot.GroupQuestDrops.AffectDungeons", true);
        GroupQuestDropsAffectRaids     = sConfigMgr->GetOption<bool>("GlobalScalingLoot.GroupQuestDrops.AffectRaids", false);
        GroupQuestDropsExcludedItems   = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.GroupQuestDrops.ExcludedItems", ""));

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
        QuestPreferSpecStats        = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Quest.PreferSpecStats", true);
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

        // 6. Optional Timed Instance Runs & Addon Sync
        TimerEnable                  = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.Enable", false);
        TimerStartModeCfg            = static_cast<uint8>(std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.StartMode", 1), 2u));
        TimerAffectDungeons          = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.AffectDungeons", true);
        TimerAffectRaids             = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.AffectRaids", true);
        TimerRequireScaledInstance   = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.RequireScaledInstance", true);
        TimerExcludedMaps            = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.Timer.ExcludedMaps", ""));
        TimerTimeMultiplier          = std::clamp(sConfigMgr->GetOption<float>("GlobalScalingLoot.Timer.TimeMultiplier", 1.0f), 0.1f, 20.0f);
        TimerGlobalScalingMultKey    = sConfigMgr->GetOption<std::string>("GlobalScalingLoot.Timer.GlobalScalingMultKey", "");
        TimerGlobalScalingMultWeight = std::clamp(sConfigMgr->GetOption<float>("GlobalScalingLoot.Timer.GlobalScalingMultWeight", 0.5f), 0.0f, 5.0f);
        TimerAnnounceChat            = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.AnnounceChat", true);
        TimerShowBuffIcon            = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.ShowBuffIcon", false);
        TimerBuffSpellId             = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.BuffSpellId", 0);
        TimerAddonSync               = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.AddonSync", true);
        TimerAutoBossPercent         = std::clamp<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.AutoBossPercent", 100), 1u, 100u);
        TimerMinTrashKillsDungeon    = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.MinTrashKillsDungeon", 0);
        TimerMinTrashKillsRaid       = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.MinTrashKillsRaid", 0);
        TimerDeathPenaltySeconds     = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.DeathPenaltySeconds", 0);
        TimerIgnoreBotDeaths         = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.IgnoreBotDeaths", true);

        auto loadTimerTimes = [](std::string const& prefix, TimerDiffTimes& dst, uint32 g, uint32 s, uint32 b)
        {
            dst.GoldMin   = sConfigMgr->GetOption<uint32>(prefix + ".GoldMinutes",   g);
            dst.SilverMin = sConfigMgr->GetOption<uint32>(prefix + ".SilverMinutes", s);
            dst.BronzeMin = sConfigMgr->GetOption<uint32>(prefix + ".BronzeMinutes", b);
        };
        loadTimerTimes("GlobalScalingLoot.Timer.Dungeon.Normal", TimerDungeonNormal, 20, 30, 40);
        loadTimerTimes("GlobalScalingLoot.Timer.Dungeon.Heroic", TimerDungeonHeroic, 25, 35, 45);
        loadTimerTimes("GlobalScalingLoot.Timer.Raid.Normal",    TimerRaidNormal,    45, 65, 90);
        loadTimerTimes("GlobalScalingLoot.Timer.Raid.Heroic",    TimerRaidHeroic,    55, 80, 110);

        TimerMapOverrides = ParseTimerMapOverrides(sConfigMgr->GetOption<std::string>("GlobalScalingLoot.Timer.MapOverrides", ""));

        uint32 rawFallbackEmblem     = sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.Reward.FallbackEmblemItemId", 47241);
        TimerFallbackEmblemItemId    = (rawFallbackEmblem > 0) ? ResolveEmblemItemId(rawFallbackEmblem) : 0u;
        TimerRewardEmblems[MEDAL_GOLD]     = std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.Reward.Gold.Emblems",     3), 100u);
        TimerRewardGearRolls[MEDAL_GOLD]   = std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.Reward.Gold.GearRolls",   2), 8u);
        TimerRewardEmblems[MEDAL_SILVER]   = std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.Reward.Silver.Emblems",   2), 100u);
        TimerRewardGearRolls[MEDAL_SILVER] = std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.Reward.Silver.GearRolls", 1), 8u);
        TimerRewardEmblems[MEDAL_BRONZE]   = std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.Reward.Bronze.Emblems",   1), 100u);
        TimerRewardGearRolls[MEDAL_BRONZE] = std::min<uint32>(sConfigMgr->GetOption<uint32>("GlobalScalingLoot.Timer.Reward.Bronze.GearRolls", 0), 8u);
        TimerGoldGuaranteeEpic       = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.Reward.Gold.GuaranteeEpic", true);
        TimerRewardUsePersonalLoot   = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.Reward.UsePersonalLoot", true);
        TimerRewardBots              = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.Reward.RewardBots", false);
        TimerRewardSendMailIfFull    = sConfigMgr->GetOption<bool>("GlobalScalingLoot.Timer.Reward.SendMailIfBagFull", true);

        bool shouldClearTimers = (!Enable || !TimerEnable);
        IsConfigInit.store(true, std::memory_order_release);
        lock.unlock();

        if (shouldClearTimers)
        {
            std::lock_guard<std::mutex> rtLock(RuntimeMutex);
            ActiveInstanceTimers.clear();
            CompletedInstanceTimers.clear();
        }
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
        std::set<uint32> forcedBossesCopy;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            allowLeg          = AllowLegendaries;
            allowPvP          = AllowPvPItems;
            allowRep          = AllowReputationItems;
            allowProf         = AllowProfessionItems;
            excludedItemsCopy = ExcludedItems;
            forcedBossesCopy  = CompanionForcedBosses;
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

        // Auto-detect unique base boss counts per Dungeon/Raid map for optional Timed Instance Runs
        std::unordered_map<uint32, uint32> newAutoBossCounts;
        if (CreatureTemplateContainer const* templates = sObjectMgr->GetCreatureTemplates())
        {
            for (auto const& pair : *templates)
            {
                CreatureTemplate const& cInfo = pair.second;
                bool isBossTpl = (cInfo.rank == 3) ||
                                 ((cInfo.flags_extra & CREATURE_FLAG_EXTRA_DUNGEON_BOSS) != 0) ||
                                 (forcedBossesCopy.count(cInfo.Entry) > 0);
                if (!isBossTpl)
                    continue;

                auto itMaps = creatureSpawnMaps.find(cInfo.Entry);
                if (itMaps == creatureSpawnMaps.end())
                    continue;

                for (uint32 mapId : itMaps->second)
                {
                    if (mapId == 0 || mapId == 1 || mapId == 530 || mapId == 571)
                        continue;
                    if (MapEntry const* mapEntry = sMapStore.LookupEntry(mapId))
                        if (mapEntry->IsDungeon() || mapEntry->IsRaid() || mapId == 229)
                            ++newAutoBossCounts[mapId];
                }
            }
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
                if (!proto || !IsEquippableGear(proto))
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
            AutoMapBossCounts = std::move(newAutoBossCounts);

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

    // Rolls a class/armor/weapon/spec-aware personal item from the selected pool(s).
    // Preserves item-level variety across [minIlvl .. maxIlvl] while prioritizing spec-matched items.
    uint32 RollPersonalItemFromPools(
        Player* player,
        uint8 poolMode,
        uint8 quality,
        uint32 targetLevel,
        uint32 levelRange,
        uint32 minIlvl,
        uint32 maxIlvl,
        bool useWorldDropIlvlCap,
        bool onlyRandomEnchantGreens,
        uint8 armorFilterMode,
        bool matchClassWeapons,
        bool preferSpecStats,
        std::set<uint32> const& excludedItems,
        bool avoidDuplicates = true)
    {
        if (!player || !ArePoolsBuilt.load(std::memory_order_acquire) || poolMode == POOL_DISABLED || quality >= 5)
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

        StatArchetype arch = ARCH_MELEE_STR;
        bool useSpecFilter = preferSpecStats && ResolveEffectiveLootSpec(player, arch);
        uint8 playerClass  = player->getClass();

        std::vector<uint32> tier2, tier1, tier0;
        std::vector<uint32> dup2, dup1, dup0;
        tier2.reserve(128); tier1.reserve(64); tier0.reserve(64);

        {
            std::shared_lock<std::shared_mutex> poolLock(PoolRWLock);

            auto gather = [&](uint32 lowReqLvl)
            {
                tier2.clear(); tier1.clear(); tier0.clear();
                dup2.clear();  dup1.clear();  dup0.clear();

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

                        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(e.ItemId);
                        if (!proto || !IsItemAllowedForPersonalLoot(proto, player, armorFilterMode, matchClassWeapons))
                            continue;

                        bool alreadyOwned = avoidDuplicates && (player->GetItemCount(e.ItemId, true) > 0);

                        if (!useSpecFilter)
                        {
                            (alreadyOwned ? dup2 : tier2).push_back(e.ItemId);
                            continue;
                        }

                        StatEval ev = EvaluateItemTemplateForSpec(proto, arch, playerClass);
                        if (ev.HasBadStat)
                            (alreadyOwned ? dup0 : tier0).push_back(e.ItemId);
                        else if (ev.HasGoodStat || e.HasRandomEnchant)
                            (alreadyOwned ? dup2 : tier2).push_back(e.ItemId);
                        else
                            (alreadyOwned ? dup1 : tier1).push_back(e.ItemId);
                    }
                }
            };

            gather(minReqLvl);

            if (tier2.empty() && tier1.empty() && tier0.empty() && dup2.empty() && dup1.empty() && dup0.empty() && minReqLvl > 1u)
            {
                uint32 widerMin = (minReqLvl > 10u) ? (minReqLvl - 10u) : 1u;
                gather(widerMin);
            }
        }

        if (!tier2.empty()) return tier2[urand(0, static_cast<uint32>(tier2.size() - 1))];
        if (!dup2.empty())  return dup2[urand(0, static_cast<uint32>(dup2.size() - 1))];
        if (!tier1.empty()) return tier1[urand(0, static_cast<uint32>(tier1.size() - 1))];
        if (!dup1.empty())  return dup1[urand(0, static_cast<uint32>(dup1.size() - 1))];
        if (!tier0.empty()) return tier0[urand(0, static_cast<uint32>(tier0.size() - 1))];
        if (!dup0.empty())  return dup0[urand(0, static_cast<uint32>(dup0.size() - 1))];

        return 0;
    }

    // Finds the closest matching equipment (same Class, SubClass, normalized Slot, Quality)
    // at or below the player's level / ilvl cap for scaled quest rewards, prioritizing spec-appropriate stats.
    uint32 FindMatchingQuestItem(
        ItemTemplate const* origProto,
        Player* player,
        uint8 poolMode,
        uint32 targetLevel,
        uint32 configMaxIlvl,
        bool allowQualityFallback,
        bool respectFactionClass,
        bool preferSpecStats,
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

        StatArchetype arch = ARCH_MELEE_STR;
        bool useSpecFilter = preferSpecStats && player && ResolveEffectiveLootSpec(player, arch);
        uint8 playerClass  = player ? player->getClass() : 0;

        std::vector<uint32> bestTierIds;
        int32  bestMatchTier = -1;
        uint32 bestIlvl      = 0;

        auto searchQuality = [&](uint8 q) -> bool
        {
            if (q >= 5)
                return false;

            bestTierIds.clear();
            bestMatchTier = -1;
            bestIlvl      = 0;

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

                    ItemTemplate const* candProto = (respectFactionClass || useSpecFilter)
                        ? sObjectMgr->GetItemTemplate(e.ItemId)
                        : nullptr;

                    if (respectFactionClass)
                    {
                        if (!candProto || !IsUsableByPlayerFactionAndClass(candProto, player))
                            continue;
                    }

                    // Match tiers when PreferSpecStats is active:
                    //   2 = Spec-matched fixed stats OR random-enchantable item without off-spec fixed stats
                    //   1 = Neutral (e.g. pure Stamina or statless grey/white gear)
                    //   0 = Off-spec fixed stats (fallback only if no Tier 1/2 candidate exists)
                    int32 matchTier = 2;
                    if (useSpecFilter && candProto && player)
                    {
                        StatEval ev = EvaluateItemTemplateForSpec(candProto, arch, playerClass);
                        if (ev.HasBadStat)
                            matchTier = 0;
                        else if (ev.HasGoodStat || e.HasRandomEnchant)
                            matchTier = 2;
                        else
                            matchTier = 1;
                    }

                    if (matchTier > bestMatchTier || (matchTier == bestMatchTier && e.ItemLevel > bestIlvl))
                    {
                        bestMatchTier = matchTier;
                        bestIlvl      = e.ItemLevel;
                        bestTierIds.clear();
                        bestTierIds.push_back(e.ItemId);
                    }
                    else if (matchTier == bestMatchTier && e.ItemLevel == bestIlvl)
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

    // Collects all players eligible for personal loot, currency/emblem rewards, or BoP group trade window
    void CollectEligibleLooters(WorldObject const* lootSource, Player* fallbackPlayer, Group* group, std::vector<Player*>& outPlayers)
    {
        outPlayers.clear();
        if (group)
        {
            for (GroupReference* itr = group->GetFirstMember(); itr != nullptr; itr = itr->next())
            {
                Player* member = itr->GetSource();
                if (!member || !member->IsInWorld())
                    continue;

                bool eligible = (lootSource && member->IsAtLootRewardDistance(lootSource)) ||
                                (lootSource && !lootSource->GetAllowedLooters().empty() && lootSource->HasAllowedLooter(member->GetGUID()));
                if (eligible)
                    outPlayers.push_back(member);
            }
        }

        if (outPlayers.empty() && fallbackPlayer && fallbackPlayer->IsInWorld())
            outPlayers.push_back(fallbackPlayer);
    }

    // Grants currency/emblem directly to a player's currency tab (or bags/mail fallback)
    void GrantCurrencyOrItem(Player* player, uint32 itemId, uint32 count)
    {
        if (!player || itemId == 0 || count == 0)
            return;

        ItemPosCountVec dest;
        InventoryResult msg = player->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemId, count);
        if (msg == EQUIP_ERR_OK)
        {
            if (Item* item = player->StoreNewItem(dest, itemId, true))
                player->SendNewItem(item, count, true, false);
            return;
        }

        // Mail fallback if inventory/currency slots were full
        if (Item* mailItem = Item::CreateItem(itemId, count, player))
        {
            CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
            mailItem->SaveToDB(trans);
            MailDraft("Boss Emblem Reward", "Your bags were full when receiving boss emblems. Here is your reward.")
                .AddItem(mailItem)
                .SendMailTo(trans, MailReceiver(player, player->GetGUID().GetCounter()), MailSender(MAIL_NORMAL, 0, MAIL_STATIONERY_DEFAULT));
            CharacterDatabase.CommitTransaction(trans);
        }
    }

    void SendAddonLootToast(Player* player, char const* sourceTag, uint32 itemId, uint32 count);

    void GrantCurrencyToEligiblePlayers(WorldObject const* lootSource, Player* fallbackPlayer, Group* group, uint32 itemId, uint32 count)
    {
        std::vector<Player*> eligible;
        CollectEligibleLooters(lootSource, fallbackPlayer, group, eligible);
        for (Player* p : eligible)
        {
            GrantCurrencyOrItem(p, itemId, count);
            SendAddonLootToast(p, "EMBLEM", itemId, count);
        }
    }

    bool IsAddonSubscriber(Player const* player)
    {
        if (!player)
            return false;
        std::lock_guard<std::mutex> lock(RuntimeMutex);
        return AddonSubscribers.count(player->GetGUID().GetRawValue()) > 0;
    }

    void SendAddonPacket(Player* player, std::string const& payload)
    {
        if (!player || !player->IsInWorld() || !player->GetSession() || IsLikelyBotPlayer(player))
            return;

        std::string fullMsg = std::string(ADDON_PREFIX) + "\t" + payload;
        WorldPacket data(SMSG_MESSAGECHAT, 32 + fullMsg.size());
        data << uint8(CHAT_MSG_WHISPER);
        data << int32(LANG_ADDON);
        data << player->GetGUID();
        data << uint32(0);
        data << player->GetGUID();
        data << uint32(fullMsg.size() + 1);
        data << fullMsg;
        data << uint8(0);
        player->SendDirectMessage(&data);
    }

    void SendAddonLootToast(Player* player, char const* sourceTag, uint32 itemId, uint32 count)
    {
        if (!player || itemId == 0 || !IsAddonSubscriber(player))
            return;

        bool syncOn = false;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            syncOn = Enable && TimerAddonSync;
        }
        if (!syncOn)
            return;

        std::ostringstream oss;
        oss << "LOOT|" << (sourceTag ? sourceTag : "LOOT") << "|" << itemId << "|" << count;
        SendAddonPacket(player, oss.str());
    }

    bool GrantPersonalLootItem(Player* player, uint32 itemId, bool sendMailIfFull, bool preferSpecStats, char const* toastSource = "PERSONAL")
    {
        if (!player || itemId == 0)
            return false;

        int32 randomProp = RollSpecMatchedRandomProperty(itemId, player, preferSpecStats);
        ItemPosCountVec dest;
        InventoryResult msg = player->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemId, 1u);
        if (msg == EQUIP_ERR_OK)
        {
            if (Item* item = player->StoreNewItem(dest, itemId, true, randomProp))
            {
                player->SendNewItem(item, 1, true, false);
                SendAddonLootToast(player, toastSource, itemId, 1u);
                return true;
            }
            return false;
        }

        if (sendMailIfFull)
        {
            if (Item* mailItem = Item::CreateItem(itemId, 1, player))
            {
                if (randomProp != 0)
                    mailItem->SetItemRandomProperties(randomProp);

                CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
                mailItem->SaveToDB(trans);
                MailDraft("Personal Loot Reward", "Your bags were full when receiving personal loot. Here is your equipment drop.")
                    .AddItem(mailItem)
                    .SendMailTo(trans, MailReceiver(player, player->GetGUID().GetCounter()), MailSender(MAIL_NORMAL, 0, MAIL_STATIONERY_DEFAULT));
                CharacterDatabase.CommitTransaction(trans);

                if (WorldSession* session = player->GetSession())
                    ChatHandler(session).PSendSysMessage("Global Scaling Loot: Your bags were full; your personal loot item has been sent by mail.");
                SendAddonLootToast(player, toastSource, itemId, 1u);
                return true;
            }
        }

        return false;
    }

    // Rolls and grants personal loot for a single player using snapshotted kill parameters.
    uint32 DistributePersonalLootToPlayer(Player* player, PendingPersonalLootData const& data)
    {
        if (!player || !player->IsInWorld() || data.PoolMode == POOL_DISABLED || data.MaxItems == 0)
            return 0;

        uint64 pGuid = player->GetGUID().GetRawValue();
        float blpBonus = 0.0f;
        bool useBlp = data.IsBoss && data.BadLuckProtection && data.BadLuckBonusPct > 0.0f;
        if (useBlp)
        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            auto itB = PlayerBadLuckMisses.find(pGuid);
            if (itB != PlayerBadLuckMisses.end())
                blpBonus = std::min(60.0f, static_cast<float>(itB->second) * data.BadLuckBonusPct);
        }

        float effE = (data.ChanceE > 0.0f) ? std::min(100.0f, data.ChanceE + blpBonus) : 0.0f;
        float effR = (data.ChanceR > 0.0f) ? std::min(100.0f, data.ChanceR + ((data.ChanceE <= 0.0f) ? blpBonus : 0.0f)) : 0.0f;
        float effU = data.ChanceU;

        uint32 granted = 0;
        for (uint32 rollIdx = 0; rollIdx < data.MaxItems; ++rollIdx)
        {
            uint8 rolledQuality = 255;

            if (effE > 0.0f && roll_chance_f(effE))
                rolledQuality = ITEM_QUALITY_EPIC;
            else if (effR > 0.0f && roll_chance_f(effR))
                rolledQuality = ITEM_QUALITY_RARE;
            else if (effU > 0.0f && roll_chance_f(effU))
                rolledQuality = ITEM_QUALITY_UNCOMMON;

            if (rolledQuality == 255)
                continue;

            uint32 itemId = RollPersonalItemFromPools(
                player, data.PoolMode, rolledQuality,
                data.GearLevel, data.LevelRange,
                data.MinIlvl, data.MaxIlvl,
                data.UseWorldCurve, data.OnlyRandGreens,
                data.ArmorFilterMode, data.MatchClassWeapons,
                data.PreferSpecStats, data.ExcludedItems, data.AvoidDuplicates);

            if (itemId > 0 && GrantPersonalLootItem(player, itemId, data.SendMailIfFull, data.PreferSpecStats))
            {
                ++granted;
                if (data.DebugLog)
                {
                    LOG_INFO("module", "mod-global-scaling-loot: PersonalLoot granted item {} ({}) to {} from creature {} (Lv {}, Pool {}).",
                        itemId, GetQualityLabel(rolledQuality), player->GetName(), data.CreatureEntry, data.GearLevel, data.PoolMode);
                }
            }
        }

        if (useBlp)
        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            if (granted > 0)
                PlayerBadLuckMisses.erase(pGuid);
            else
                PlayerBadLuckMisses[pGuid] = std::min<uint32>(PlayerBadLuckMisses[pGuid] + 1u, 10u);
        }

        return granted;
    }

    // Mode 2 (On Corpse Click): triggers personal loot once per (corpse, eligible player) when opening the corpse.
    void TryClaimPersonalLootOnClick(Player* player, Creature* creature)
    {
        if (!player || !creature || creature->IsAlive())
            return;

        uint64 creatureGuid = creature->GetGUID().GetRawValue();
        uint64 playerGuid   = player->GetGUID().GetRawValue();

        PendingPersonalLootData snapshot;
        bool canClaim = false;
        bool releaseHold = false;

        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            auto it = PendingPersonalLoot.find(creatureGuid);
            if (it == PendingPersonalLoot.end())
                return;

            PendingPersonalLootData& entry = it->second;
            if (entry.AllowedPlayerGuids.count(playerGuid) == 0)
                return;
            if (!entry.ClaimedPlayerGuids.insert(playerGuid).second)
                return; // Already claimed by this player

            snapshot = entry;
            canClaim = true;

            if (entry.ClaimedPlayerGuids.size() >= entry.AllowedPlayerGuids.size())
            {
                releaseHold = entry.HasUnlootedHold;
                PendingPersonalLoot.erase(it);
            }
        }

        if (canClaim)
        {
            DistributePersonalLootToPlayer(player, snapshot);

            if (releaseHold && creature->loot.unlootedCount > 0)
                --creature->loot.unlootedCount;
        }
    }

    // Finalizes group threshold & allowed looters on a newly appended LootItem
    void FinalizeInjectedLootItem(Loot* loot, size_t itemIdx, WorldObject const* lootSource, Player* fallbackPlayer, Group* group)
    {
        if (!loot || itemIdx >= loot->items.size())
            return;

        LootItem& li = loot->items[itemIdx];
        li.itemIndex = static_cast<uint32>(itemIdx);
        li.is_looted = false;

        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(li.itemid);
        if (group && proto)
        {
            if (proto->Quality < uint32(group->GetLootThreshold()))
                li.is_underthreshold = true;
            else
                li.is_underthreshold = false;
        }

        std::vector<Player*> eligible;
        CollectEligibleLooters(lootSource, fallbackPlayer, group, eligible);
        for (Player* member : eligible)
        {
            if (li.AllowedForPlayer(member, loot->sourceWorldObjectGUID))
                li.AddAllowedLooter(member);
        }
    }

    // Safely injects an item into a Loot container with automatic RandomProperty/Suffix generation
    bool InjectItemIntoLoot(Loot* loot, uint32 itemId, WorldObject const* lootSource, Player* fallbackPlayer, Group* group)
    {
        if (!loot || itemId == 0 || loot->items.size() >= MAX_NR_LOOT_ITEMS)
            return false;

        if (loot->lootOwnerGUID.IsEmpty() && fallbackPlayer)
            loot->lootOwnerGUID = fallbackPlayer->GetGUID();
        if (loot->sourceWorldObjectGUID.IsEmpty() && lootSource)
            loot->sourceWorldObjectGUID = lootSource->GetGUID();

        size_t beforeSize = loot->items.size();
        LootStoreItem storeItem(itemId, 0, 100.0f, false, LOOT_MODE_DEFAULT, 0, 1, 1);
        loot->AddItem(storeItem);

        if (loot->items.size() <= beforeSize)
            return false;

        for (size_t idx = beforeSize; idx < loot->items.size(); ++idx)
            FinalizeInjectedLootItem(loot, idx, lootSource, fallbackPlayer, group);

        return true;
    }

    // Rolls a donor LootTemplate directly (without FillLoot currency side effects) and copies results into targetLoot.
    uint32 CopyDonorLoot(
        Loot* targetLoot,
        uint32 donorLootId,
        LootStore const& store,
        WorldObject const* lootSource,
        Player* player,
        Group* group,
        bool equipmentOnly,
        bool& outGrantedEmblem)
    {
        outGrantedEmblem = false;
        if (!targetLoot || donorLootId == 0 || !player)
            return 0;

        LootTemplate const* tab = store.GetLootFor(donorLootId);
        if (!tab)
            return 0;

        if (targetLoot->lootOwnerGUID.IsEmpty())
            targetLoot->lootOwnerGUID = player->GetGUID();
        if (targetLoot->sourceWorldObjectGUID.IsEmpty() && lootSource)
            targetLoot->sourceWorldObjectGUID = lootSource->GetGUID();

        Loot tempLoot;
        tempLoot.lootOwnerGUID = player->GetGUID();
        tempLoot.sourceWorldObjectGUID = targetLoot->sourceWorldObjectGUID;
        tab->Process(tempLoot, store, LOOT_MODE_DEFAULT, player, 0, true, false);

        uint32 added = 0;
        for (LootItem const& src : tempLoot.items)
        {
            ItemTemplate const* proto = sObjectMgr->GetItemTemplate(src.itemid);
            if (!proto)
                continue;

            if (equipmentOnly && !IsEquippableGear(proto))
                continue;

            // Currency tokens / Boss emblems from donor are awarded directly to all eligible players
            if (proto->IsCurrencyToken() || IsKnownBossEmblemItem(src.itemid))
            {
                GrantCurrencyToEligiblePlayers(lootSource, player, group, src.itemid, std::max<uint32>(1u, src.count));
                if (IsKnownBossEmblemItem(src.itemid))
                    outGrantedEmblem = true;
                ++added;
                continue;
            }

            if (targetLoot->items.size() >= MAX_NR_LOOT_ITEMS)
                break;

            LootItem copy = src;
            copy.itemIndex = static_cast<uint32>(targetLoot->items.size());
            copy.is_looted = false;
            copy.is_blocked = false;
            copy.is_underthreshold = false;
            copy.rollWinnerGUID.Clear();
            copy.allowedGUIDs.clear();

            // Non-currency FFA items cannot be safely appended if PlayerFFAItems is already built;
            // convert to regular lootable item so everyone can see/roll it cleanly.
            copy.freeforall = false;
            copy.conditions.clear();

            targetLoot->items.push_back(copy);
            ++targetLoot->unlootedCount;

            FinalizeInjectedLootItem(targetLoot, targetLoot->items.size() - 1, lootSource, player, group);
            ++added;
        }

        return added;
    }

    // Removes native low-level Weapons/Armor from indices [0 .. nativeItemCount) safely.
    // Preserves quest items, legendaries, ProtectedItems, items below MinQuality, mounts, recipes, reagents, junk, emblems, and money.
    uint32 RemoveNativeEquipmentFromLoot(
        Loot* loot,
        size_t nativeItemCount,
        bool beforeGroupLoot,
        uint32 minQuality,
        std::set<uint32> const& protectedItems)
    {
        if (!loot || nativeItemCount == 0)
            return 0;

        size_t limit = std::min(nativeItemCount, loot->items.size());
        bool canSafelyErase = beforeGroupLoot &&
                              loot->GetPlayerFFAItems().empty() &&
                              loot->GetPlayerNonQuestNonFFAConditionalItems().empty();

        uint32 removedCount = 0;

        auto shouldRemove = [&](LootItem const& li) -> bool
        {
            if (li.is_looted || li.is_blocked || li.needs_quest)
                return false;
            if (protectedItems.count(li.itemid) > 0)
                return false;

            ItemTemplate const* proto = sObjectMgr->GetItemTemplate(li.itemid);
            if (!proto || !IsEquippableGear(proto))
                return false;
            if (proto->Quality < minQuality || proto->Quality >= ITEM_QUALITY_LEGENDARY)
                return false;
            if (proto->StartQuest > 0 || proto->Bonding == BIND_QUEST_ITEM)
                return false;

            return true;
        };

        if (canSafelyErase)
        {
            // Iterate backward so erasing preserves indices < i
            for (size_t idx = limit; idx > 0; --idx)
            {
                size_t i = idx - 1;
                LootItem const& li = loot->items[i];
                if (!shouldRemove(li))
                    continue;

                if (!li.freeforall && li.conditions.empty() && loot->unlootedCount > 0)
                    --loot->unlootedCount;
                else if (li.is_counted && loot->unlootedCount > 0)
                    --loot->unlootedCount;

                loot->items.erase(loot->items.begin() + static_cast<std::ptrdiff_t>(i));
                ++removedCount;
            }

            // Re-index remaining items cleanly before GroupLoot runs
            for (size_t i = 0; i < loot->items.size(); ++i)
                loot->items[i].itemIndex = static_cast<uint32>(i);
        }
        else
        {
            // Index maps already exist (e.g., FFA/conditional items present): tombstone safely without shifting indices.
            // Marking freeforall = true (while not in PlayerFFAItems) + is_looted = true skips GroupLoot and hides it cleanly.
            for (size_t i = 0; i < limit; ++i)
            {
                LootItem& li = loot->items[i];
                if (!shouldRemove(li))
                    continue;

                if (!li.freeforall && li.conditions.empty() && loot->unlootedCount > 0)
                    --loot->unlootedCount;
                else if (li.is_counted && loot->unlootedCount > 0)
                    --loot->unlootedCount;

                li.is_looted = true;
                li.freeforall = true;
                li.is_underthreshold = true;
                ++removedCount;
            }
        }

        return removedCount;
    }

    bool LootAlreadyContainsEmblem(Loot const* loot, uint32 ruleItemId)
    {
        if (!loot)
            return false;

        for (LootItem const& li : loot->items)
        {
            if (li.itemid == ruleItemId || IsKnownBossEmblemItem(li.itemid))
                return true;
        }
        for (LootItem const& li : loot->quest_items)
        {
            if (li.itemid == ruleItemId || IsKnownBossEmblemItem(li.itemid))
                return true;
        }
        return false;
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

    void ProcessCreatureLoot(Player* player, Creature* creature, Loot* loot, bool beforeGroupLoot)
    {
        if (!creature || !loot || creature->IsAlive())
            return;

        CreatureTemplate const* cInfo = creature->GetCreatureTemplate();
        Map const* map = creature->FindMap();
        if (!cInfo || !map)
            return;

        Player* lootPlayer = player ? player : creature->GetLootRecipient();
        Group* recipientGroup = creature->GetLootRecipientGroup();
        if (!lootPlayer && recipientGroup)
        {
            for (GroupReference* itr = recipientGroup->GetFirstMember(); itr != nullptr; itr = itr->next())
            {
                if (Player* m = itr->GetSource())
                {
                    lootPlayer = m;
                    break;
                }
            }
        }
        if (!lootPlayer)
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
        uint32 diff          = static_cast<uint32>(map->GetSpawnMode());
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

        bool removeNativeEquip = false;
        bool removeNativeOnlyIfBonus = false;
        uint32 removeNativeMinQuality = 0;
        std::set<uint32> protectedNativeItemsCopy;

        bool dynEnable = false;
        uint8 poolMode = POOL_DISABLED;
        uint32 minLvl = 1, maxLvl = 80, minDelta = 5, lvlRange = 4, minIlvl = 0, maxIlvl = 200;
        bool allowEpic = true, useWorldCurve = false, onlyRandGreens = false;
        uint32 maxItems = 1;
        float chanceU = 0.0f, chanceR = 0.0f, chanceE = 0.0f;
        std::set<uint32> excludedItemsCopy;

        bool bossEmblemsEnable = false;
        bool bossEmblemsSkipDup = true;
        std::vector<BossEmblemRule> matchedEmblemRules;

        uint8  pLootMode = PLOOT_DISABLED;
        bool   pLootEnvEnabled = false;
        bool   pLootBossOnly = true;
        bool   pLootAllowSolo = false;
        uint8  pLootArmorMode = 1;
        bool   pLootMatchWeapons = true;
        bool   pLootPreferSpec = true;
        float  pLootChanceMult = 1.0f;
        uint32 pLootMaxPerPlayer = 1;
        bool   pLootMailFull = true;
        bool   pLootAvoidDup = true;
        bool   pLootBlp = true;
        float  pLootBlpPct = 10.0f;

        bool isBoss = (cInfo->rank == 3 || cInfo->rank == 2 || creature->IsDungeonBoss() || creature->isWorldBoss() || ((cInfo->type_flags & 0x00000004) != 0));

        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            enable   = Enable;
            debugLog = DebugLog;
            if (!enable)
                return;

            if (!isBoss && (CompanionForcedBosses.count(masterEntry) > 0 || CompanionForcedBosses.count(templateEntry) > 0))
                isBoss = true;

            isExcluded = (ExcludedMaps.count(mapId) > 0) ||
                         (ExcludedCreatures.count(masterEntry) > 0) ||
                         (ExcludedCreatures.count(templateEntry) > 0);
            excludedItemsCopy        = ExcludedItems;
            protectedNativeItemsCopy = RemoveNativeEquipProtectedItems;
            removeNativeMinQuality   = RemoveNativeEquipMinQuality;

            removeNativeOnlyIfBonus = RemoveNativeEquipOnlyIfBonusDropped;
            if (!isDungeon && !isRaid)
            {
                removeNativeEquip = RemoveNativeEquipOverworld;
                pLootEnvEnabled   = PersonalLootAffectOverworld;
            }
            else if (isRaid)
            {
                removeNativeEquip = RemoveNativeEquipRaid;
                pLootEnvEnabled   = PersonalLootAffectRaids;
            }
            else
            {
                removeNativeEquip = RemoveNativeEquipDungeon;
                pLootEnvEnabled   = PersonalLootAffectDungeons;
            }

            pLootMode         = PersonalLootModeCfg;
            pLootBossOnly     = PersonalLootBossOnly;
            pLootAllowSolo    = PersonalLootAllowSolo;
            pLootArmorMode    = PersonalLootArmorFilterMode;
            pLootMatchWeapons = PersonalLootMatchClassWeapons;
            pLootPreferSpec   = PersonalLootPreferSpecStats;
            pLootChanceMult   = PersonalLootChanceMultiplier;
            pLootMaxPerPlayer = PersonalLootMaxItemsPerPlayer;
            pLootMailFull     = PersonalLootSendMailIfBagFull;
            pLootAvoidDup     = PersonalLootAvoidDuplicates;
            pLootBlp          = PersonalLootBadLuckProtection;
            pLootBlpPct       = PersonalLootBadLuckBonusPct;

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

            // Check BossEmblems rules for this map & difficulty
            bossEmblemsEnable  = BossEmblemsEnable;
            bossEmblemsSkipDup = BossEmblemsSkipIfAlreadyPresent;
            if (bossEmblemsEnable && isBoss && !isExcluded)
            {
                for (BossEmblemRule const& er : BossEmblems)
                {
                    if (er.MapId == mapId && (er.Difficulty == -1 || er.Difficulty == static_cast<int32>(diff)))
                        matchedEmblemRules.push_back(er);
                }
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

        size_t const nativeItemCount = loot->items.size();
        uint32 totalBonusItemsAdded = 0;
        bool donorGrantedEmblem = false;
        bool hasPendingClickPersonalLoot = false;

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
                    bool ruleEmblem = false;
                    uint32 added = CopyDonorLoot(loot, donorTpl->lootid, LootTemplates_Creature, creature, lootPlayer, recipientGroup, coEquipOnly, ruleEmblem);
                    totalBonusItemsAdded += added;
                    if (ruleEmblem)
                        donorGrantedEmblem = true;

                    if (debugLog && added > 0)
                    {
                        LOG_INFO("module", "mod-global-scaling-loot: CreatureOverride {} (Lv {}) copied {} item(s) from donor {} (lootid {}).",
                            masterEntry, liveLevel, added, rule.DonorEntry, donorTpl->lootid);
                    }
                }
            }
        }

        // Branch B: Boss Emblems / Badges (with MinBossLevel & Anti-Duplicate guard)
        if (bossEmblemsEnable && !matchedEmblemRules.empty() && !donorGrantedEmblem)
        {
            for (BossEmblemRule const& rule : matchedEmblemRules)
            {
                uint32 minBossLvl = (rule.MinBossLevel > 0) ? rule.MinBossLevel : GetDefaultEmblemMinBossLevel(rule.ItemId);
                if (liveLevel < minBossLvl)
                    continue;

                if (bossEmblemsSkipDup && LootAlreadyContainsEmblem(loot, rule.ItemId))
                {
                    if (debugLog)
                    {
                        LOG_INFO("module", "mod-global-scaling-loot: BossEmblems skipped on {} (Map {}) because an emblem is already present.",
                            masterEntry, mapId);
                    }
                    break;
                }

                GrantCurrencyToEligiblePlayers(creature, lootPlayer, recipientGroup, rule.ItemId, rule.Count);
                if (debugLog)
                {
                    LOG_INFO("module", "mod-global-scaling-loot: BossEmblems granted {}x item {} on boss {} (Lv {}, Map {}).",
                        rule.Count, rule.ItemId, masterEntry, liveLevel, mapId);
                }
                break; // Apply first matching rule per boss
            }
        }

        // Branch C: Dynamic Pool Loot (Shared Corpse Loot OR Personal Loot Mode 1 / Mode 2)
        int32 const delta = static_cast<int32>(liveLevel) - static_cast<int32>(nativeMaxLvl);
        bool const isScaledForDynamic = !isExcluded && (gearLevel >= minLvl) && (gearLevel <= maxLvl) && (delta >= static_cast<int32>(minDelta));

        if (isScaledForDynamic && dynEnable && poolMode != POOL_DISABLED && maxItems > 0)
        {
            bool usePersonalLoot = (pLootMode != PLOOT_DISABLED) &&
                                   pLootEnvEnabled &&
                                   (!pLootBossOnly || isBoss) &&
                                   (pLootAllowSolo || recipientGroup != nullptr);

            if (usePersonalLoot)
            {
                std::vector<Player*> eligible;
                CollectEligibleLooters(creature, lootPlayer, recipientGroup, eligible);

                if (!eligible.empty())
                {
                    PendingPersonalLootData pData;
                    pData.CreatureEntry     = masterEntry;
                    pData.MapId             = mapId;
                    pData.PoolMode          = poolMode;
                    pData.GearLevel         = gearLevel;
                    pData.LevelRange        = lvlRange;
                    pData.MinIlvl           = minIlvl;
                    pData.MaxIlvl           = maxIlvl;
                    pData.UseWorldCurve     = useWorldCurve;
                    pData.OnlyRandGreens    = onlyRandGreens;
                    pData.MaxItems          = std::min(maxItems, pLootMaxPerPlayer);
                    pData.ChanceU           = std::clamp(chanceU * pLootChanceMult, 0.0f, 100.0f);
                    pData.ChanceR           = std::clamp(chanceR * pLootChanceMult, 0.0f, 100.0f);
                    pData.ChanceE           = std::clamp(chanceE * pLootChanceMult, 0.0f, 100.0f);
                    pData.ArmorFilterMode   = pLootArmorMode;
                    pData.MatchClassWeapons = pLootMatchWeapons;
                    pData.PreferSpecStats   = pLootPreferSpec;
                    pData.AvoidDuplicates   = pLootAvoidDup;
                    pData.BadLuckProtection = pLootBlp;
                    pData.BadLuckBonusPct   = pLootBlpPct;
                    pData.IsBoss            = isBoss;
                    pData.SendMailIfFull    = pLootMailFull;
                    pData.DebugLog          = debugLog;
                    pData.ExcludedItems     = excludedItemsCopy;

                    if (pLootMode == PLOOT_ON_KILL)
                    {
                        for (Player* member : eligible)
                            totalBonusItemsAdded += DistributePersonalLootToPlayer(member, pData);
                    }
                    else if (pLootMode == PLOOT_ON_CLICK)
                    {
                        for (Player* member : eligible)
                            pData.AllowedPlayerGuids.insert(member->GetGUID().GetRawValue());

                        // Keep loot->isLooted() false until all eligible members claim (or 120s timeout)
                        // so DoLootRelease does not strip UNIT_DYNFLAG_LOOTABLE after the first player closes the window.
                        if (loot->unlootedCount < 255)
                        {
                            ++loot->unlootedCount;
                            pData.HasUnlootedHold = true;
                        }

                        {
                            std::lock_guard<std::mutex> lock(RuntimeMutex);
                            PendingPersonalLoot[guid] = std::move(pData);
                        }
                        hasPendingClickPersonalLoot = true;

                        // Safety expiration (120s) so an AFK member never blocks skinning indefinitely
                        creature->m_Events.AddEvent(new GlobalScalingLootBasicEvent(
                            [creature, guid]()
                            {
                                bool hadHold = false;
                                {
                                    std::lock_guard<std::mutex> lock(RuntimeMutex);
                                    auto it = PendingPersonalLoot.find(guid);
                                    if (it != PendingPersonalLoot.end())
                                    {
                                        hadHold = it->second.HasUnlootedHold;
                                        PendingPersonalLoot.erase(it);
                                    }
                                }

                                if (hadHold && creature && creature->IsInWorld() && !creature->IsAlive())
                                {
                                    if (creature->loot.unlootedCount > 0)
                                        --creature->loot.unlootedCount;
                                    if (creature->loot.isLooted() && creature->loot.quest_items.empty())
                                    {
                                        if (creature->HasDynamicFlag(UNIT_DYNFLAG_LOOTABLE))
                                            creature->RemoveDynamicFlag(UNIT_DYNFLAG_LOOTABLE);
                                        creature->AllLootRemovedFromCorpse();
                                    }
                                }
                            }
                        ), creature->m_Events.CalculateTime(120000));
                    }
                }
            }
            else
            {
                // Classic shared corpse loot (with native Group/Raid rolls)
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

                    if (itemId > 0 && InjectItemIntoLoot(loot, itemId, creature, lootPlayer, recipientGroup))
                    {
                        ++totalBonusItemsAdded;
                        if (debugLog)
                        {
                            LOG_INFO("module", "mod-global-scaling-loot: Injected dynamic item {} ({}) into {} (Native {} -> Live {}, Pool {}).",
                                itemId, GetQualityLabel(rolledQuality), masterEntry, nativeMaxLvl, liveLevel, poolMode);
                        }
                    }
                }
            }
        }

        // Branch D: Optional Removal of Native Low-Level Equipment (only on scaled creatures)
        if (removeNativeEquip && isScaledForDynamic && nativeItemCount > 0)
        {
            if (!removeNativeOnlyIfBonus || totalBonusItemsAdded > 0)
            {
                uint32 removed = RemoveNativeEquipmentFromLoot(
                    loot, nativeItemCount, beforeGroupLoot,
                    removeNativeMinQuality, protectedNativeItemsCopy);
                if (debugLog && removed > 0)
                {
                    LOG_INFO("module", "mod-global-scaling-loot: Removed {} native equipment item(s) from scaled creature {} (Native {} -> Live {}).",
                        removed, masterEntry, nativeMaxLvl, liveLevel);
                }
            }
        }

        // Sync lootable sparkle flag on corpse if we ran post-kill before SendLoot
        if (beforeGroupLoot)
        {
            bool shouldBeLootable = hasPendingClickPersonalLoot || !loot->isLooted() || !loot->quest_items.empty();
            if (shouldBeLootable && !creature->HasDynamicFlag(UNIT_DYNFLAG_LOOTABLE) &&
                (creature->GetLootRecipient() || creature->GetLootRecipientGroup()))
            {
                creature->SetDynamicFlag(UNIT_DYNFLAG_LOOTABLE);
            }
            else if (!shouldBeLootable && creature->HasDynamicFlag(UNIT_DYNFLAG_LOOTABLE))
            {
                creature->RemoveDynamicFlag(UNIT_DYNFLAG_LOOTABLE);
                creature->AllLootRemovedFromCorpse();
            }
        }
    }

    void ProcessChestLoot(Player* player, GameObject* go, Loot* loot)
    {
        if (!player || !go || !loot)
            return;

        if (go->GetGoType() != GAMEOBJECT_TYPE_CHEST)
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

        // Check if native chest already started any group roll before we inject
        bool hadBlockedBefore = false;
        for (LootItem const& li : loot->items)
            if (li.is_blocked) { hadBlockedBefore = true; break; }
        if (!hadBlockedBefore)
        {
            for (LootItem const& li : loot->quest_items)
                if (li.is_blocked) { hadBlockedBefore = true; break; }
        }

        if (roll_chance_f(bestRule->ChancePct))
        {
            Group* group = player->GetGroup();
            size_t beforeCount = loot->items.size();
            bool dummyEmblem = false;
            uint32 added = CopyDonorLoot(loot, donorGoTpl->chest.lootId, LootTemplates_Gameobject, go, player, group, equipOnly, dummyEmblem);

            if (added > 0 && group && go->GetGOInfo()->chest.groupLootRules)
            {
                bool addedOverThreshold = false;
                for (size_t i = beforeCount; i < loot->items.size(); ++i)
                {
                    if (!loot->items[i].freeforall && !loot->items[i].is_underthreshold)
                        addedOverThreshold = true;
                }

                if (addedOverThreshold)
                {
                    LootMethod method = group->GetLootMethod();
                    if (!hadBlockedBefore)
                    {
                        if (method == GROUP_LOOT)
                            group->GroupLoot(loot, go);
                        else if (method == NEED_BEFORE_GREED)
                            group->NeedBeforeGreed(loot, go);
                        else if (method == MASTER_LOOT)
                            group->MasterLoot(loot, go);
                    }
                    else if (method == MASTER_LOOT)
                    {
                        for (size_t i = beforeCount; i < loot->items.size(); ++i)
                            if (!loot->items[i].freeforall)
                                loot->items[i].is_blocked = !loot->items[i].is_underthreshold;
                    }
                }
            }

            if (debugLog && added > 0)
            {
                LOG_INFO("module", "mod-global-scaling-loot: ChestOverride {} copied {} item(s) from donor chest {} (MinLv {}).",
                    chestEntry, added, bestRule->DonorEntry, bestRule->MinLevel);
            }
        }
    }

    void GrantScaledQuestItem(Player* player, uint32 itemId, bool sendMailIfFull, bool preferSpecStats)
    {
        if (!player || itemId == 0)
            return;

        int32 randomProp = RollSpecMatchedRandomProperty(itemId, player, preferSpecStats);
        ItemPosCountVec dest;
        InventoryResult msg = player->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemId, 1u);
        if (msg == EQUIP_ERR_OK)
        {
            if (Item* item = player->StoreNewItem(dest, itemId, true, randomProp))
            {
                player->SendNewItem(item, 1, true, false);
                SendAddonLootToast(player, "QUEST", itemId, 1u);
            }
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
                SendAddonLootToast(player, "QUEST", itemId, 1u);
            }
        }
    }

    //==============================================================================================
    // 6. Optional Timed Instance Runs & Companion Addon Sync (CHAT_MSG_ADDON)
    //==============================================================================================

    uint32 ComputeTimerElapsedSec(InstanceTimerState const& st)
    {
        auto now = std::chrono::steady_clock::now();
        int64 realSec = std::chrono::duration_cast<std::chrono::seconds>(now - st.StartTime).count();
        if (realSec < 0)
            realSec = 0;
        return static_cast<uint32>(realSec) + st.PenaltySec;
    }

    TimerMedal ComputeTimerMedal(uint32 elapsedSec, uint32 goldSec, uint32 silverSec, uint32 bronzeSec)
    {
        if (goldSec > 0 && elapsedSec <= goldSec)     return MEDAL_GOLD;
        if (silverSec > 0 && elapsedSec <= silverSec) return MEDAL_SILVER;
        if (bronzeSec > 0 && elapsedSec <= bronzeSec) return MEDAL_BRONZE;
        return MEDAL_NONE;
    }

    uint32 ComputeTimerTierRemainingSec(uint32 elapsedSec, uint32 goldSec, uint32 silverSec, uint32 bronzeSec)
    {
        if (goldSec > 0 && elapsedSec < goldSec)     return goldSec - elapsedSec;
        if (silverSec > 0 && elapsedSec < silverSec) return silverSec - elapsedSec;
        if (bronzeSec > 0 && elapsedSec < bronzeSec) return bronzeSec - elapsedSec;
        return 0;
    }

    void SyncTimerBuffForPlayer(Player* player, uint32 buffSpellId, uint32 remainingSec)
    {
        if (!player || !player->IsInWorld() || !player->IsAlive() || buffSpellId == 0 || remainingSec == 0)
            return;

        Aura* aura = player->GetAura(buffSpellId);
        if (!aura)
            aura = player->AddAura(buffSpellId, player);
        if (aura)
        {
            int32 remMs = static_cast<int32>(std::min<uint32>(remainingSec, 86400u) * 1000u);
            aura->SetMaxDuration(remMs);
            aura->SetDuration(remMs);
        }
    }

    void ClearTimerBuffForPlayer(Player* player, uint32 buffSpellId)
    {
        if (player && player->IsInWorld() && buffSpellId > 0)
            player->RemoveAurasDueToSpell(buffSpellId);
    }

    void BroadcastTimerChat(Map* map, std::string const& msg)
    {
        if (!map || msg.empty())
            return;

        for (auto itr = map->GetPlayers().begin(); itr != map->GetPlayers().end(); ++itr)
        {
            Player* p = itr->GetSource();
            if (!p || !p->IsInWorld() || IsLikelyBotPlayer(p) || !p->GetSession())
                continue;
            ChatHandler(p->GetSession()).SendSysMessage(msg.c_str());
        }
    }

    void SendAddonSpecSync(Player* player)
    {
        if (!player || !IsAddonSubscriber(player))
            return;

        LootSpecOverride ov = GetPlayerLootSpecOverride(player);
        StatArchetype det   = DetectPlayerArchetype(player);
        uint32 blpMisses = 0u;
        float blpStep = 10.0f;
        {
            std::lock_guard<std::mutex> rtLock(RuntimeMutex);
            auto itB = PlayerBadLuckMisses.find(player->GetGUID().GetRawValue());
            if (itB != PlayerBadLuckMisses.end()) blpMisses = itB->second;
        }
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            blpStep = PersonalLootBadLuckProtection ? PersonalLootBadLuckBonusPct : 0.0f;
        }
        uint32 blpPct = static_cast<uint32>(std::min(60.0f, static_cast<float>(blpMisses) * blpStep));
        std::ostringstream oss;
        oss << "SPEC|" << static_cast<uint32>(ov) << "|" << GetLootSpecOverrideLabel(ov) << "|" << GetArchetypeLabel(det) << "|" << blpPct;
        SendAddonPacket(player, oss.str());
    }

    void SendAddonEnvSync(Player* player)
    {
        if (!player || !IsAddonSubscriber(player))
            return;

        Map const* map = player->FindMap();
        if (!map)
            return;

        bool isDun = false, isRaid = false, isBG = false;
        GetMapEnv(map, isDun, isRaid, isBG);
        uint32 mapId = map->GetId();
        uint32 diff  = static_cast<uint32>(map->GetSpawnMode());
        uint8 envType = isBG ? 3 : (isRaid ? 2 : (isDun ? 1 : 0));

        uint8 pMode = 0;
        uint32 minIlvl = 0, maxIlvl = 200, embId = 0, embCnt = 0;
        bool allowEpic = false;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            pMode = PersonalLootModeCfg;
            if (!isDun && !isRaid)
            {
                minIlvl = OWMinIlvl;
                maxIlvl = OWMaxIlvl;
                allowEpic = true;
            }
            else
            {
                InstanceDiffConfig const& cfg = isRaid
                    ? ((diff == 0) ? RaidNormal : RaidHeroic)
                    : ((diff == 0) ? DungeonNormal : DungeonHeroic);
                minIlvl   = cfg.MinIlvl;
                maxIlvl   = cfg.MaxIlvl;
                allowEpic = cfg.AllowEpic;

                for (MapOverrideRule const& mo : MapOverrides)
                {
                    if (mo.MapId == mapId && (mo.Difficulty == -1 || mo.Difficulty == static_cast<int32>(diff)))
                    {
                        minIlvl = mo.MinIlvl;
                        maxIlvl = mo.MaxIlvl;
                        break;
                    }
                }
                if (BossEmblemsEnable)
                {
                    for (BossEmblemRule const& er : BossEmblems)
                    {
                        if (er.MapId == mapId && (er.Difficulty == -1 || er.Difficulty == static_cast<int32>(diff)))
                        {
                            embId  = er.ItemId;
                            embCnt = er.Count;
                            break;
                        }
                    }
                }
            }
        }

        std::ostringstream oss;
        bool mapExcl = false;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            mapExcl = (ExcludedMaps.count(mapId) > 0);
        }
        oss << "ENV|" << mapId << "|" << diff << "|" << static_cast<uint32>(envType) << "|"
            << static_cast<uint32>(pMode) << "|" << minIlvl << "|" << maxIlvl << "|"
            << (allowEpic ? 1 : 0) << "|" << embId << "|" << embCnt << "|" << (mapExcl ? 1 : 0);
        SendAddonPacket(player, oss.str());
    }

    void SendAddonConfigSync(Player* player)
    {
        if (!player || !IsAddonSubscriber(player))
            return;

        EnsureConfigLoaded();
        bool isAdmin = player->GetSession() && player->GetSession()->GetSecurity() >= SEC_ADMINISTRATOR;

        std::ostringstream c1, c2, c3;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            if (!TimerAddonSync)
                return;

            c1 << "CFG1|" << (Enable ? 1 : 0) << "|" << (isAdmin ? 1 : 0)
               << "|" << (OWEnable ? 1 : 0) << "|" << OWMaxIlvl << "|" << OWMaxItemsPerCorpse
               << "|" << (RemoveNativeEquipOverworld ? 1 : 0) << "|" << (RemoveNativeEquipDungeon ? 1 : 0)
               << "|" << (RemoveNativeEquipRaid ? 1 : 0) << "|" << (RemoveNativeEquipOnlyIfBonusDropped ? 1 : 0)
               << "|" << RemoveNativeEquipMinQuality
               << "|" << (QuestEnable ? 1 : 0) << "|" << QuestMaxPlayerLevel << "|" << QuestMaxIlvl
               << "|" << (QuestPreferSpecStats ? 1 : 0) << "|" << (QuestAllowQuality[4] ? 1 : 0)
               << "|" << (BossEmblemsEnable ? 1 : 0) << "|" << (BossEmblemsSkipIfAlreadyPresent ? 1 : 0)
               << "|" << (CreatureOverridesEnable ? 1 : 0) << "|" << (ChestOverridesEnable ? 1 : 0);

            c2 << "CFG2|" << (DungeonNormal.Enable ? 1 : 0) << "|" << DungeonNormal.MinIlvl << "|" << DungeonNormal.MaxIlvl << "|" << (DungeonNormal.AllowEpic ? 1 : 0) << "|" << DungeonNormal.BossMaxItems
               << "|" << (DungeonHeroic.Enable ? 1 : 0) << "|" << DungeonHeroic.MinIlvl << "|" << DungeonHeroic.MaxIlvl << "|" << (DungeonHeroic.AllowEpic ? 1 : 0) << "|" << DungeonHeroic.BossMaxItems
               << "|" << (RaidNormal.Enable ? 1 : 0) << "|" << RaidNormal.MinIlvl << "|" << RaidNormal.MaxIlvl << "|" << (RaidNormal.AllowEpic ? 1 : 0) << "|" << RaidNormal.BossMaxItems
               << "|" << (RaidHeroic.Enable ? 1 : 0) << "|" << RaidHeroic.MinIlvl << "|" << RaidHeroic.MaxIlvl << "|" << (RaidHeroic.AllowEpic ? 1 : 0) << "|" << RaidHeroic.BossMaxItems;

            c3 << std::fixed << std::setprecision(2)
               << "CFG3|" << static_cast<uint32>(PersonalLootModeCfg)
               << "|" << (PersonalLootAffectOverworld ? 1 : 0) << "|" << (PersonalLootAffectDungeons ? 1 : 0) << "|" << (PersonalLootAffectRaids ? 1 : 0)
               << "|" << (PersonalLootBossOnly ? 1 : 0) << "|" << (PersonalLootAllowSolo ? 1 : 0)
               << "|" << static_cast<uint32>(PersonalLootArmorFilterMode) << "|" << (PersonalLootMatchClassWeapons ? 1 : 0)
               << "|" << (PersonalLootPreferSpecStats ? 1 : 0) << "|" << (PersonalLootAvoidDuplicates ? 1 : 0)
               << "|" << (PersonalLootBadLuckProtection ? 1 : 0) << "|" << std::setprecision(0) << PersonalLootBadLuckBonusPct
               << "|" << std::setprecision(2) << PersonalLootChanceMultiplier << "|" << PersonalLootMaxItemsPerPlayer
               << "|" << (GroupQuestDropsEnable ? 1 : 0) << "|" << (GroupQuestDropsAffectOverworld ? 1 : 0)
               << "|" << (GroupQuestDropsAffectDungeons ? 1 : 0) << "|" << (GroupQuestDropsAffectRaids ? 1 : 0)
               << "|" << (TimerEnable ? 1 : 0) << "|" << static_cast<uint32>(TimerStartModeCfg)
               << "|" << (TimerAffectDungeons ? 1 : 0) << "|" << (TimerAffectRaids ? 1 : 0)
               << "|" << (TimerRequireScaledInstance ? 1 : 0) << "|" << TimerTimeMultiplier
               << "|" << TimerAutoBossPercent << "|" << TimerDeathPenaltySeconds
               << "|" << (TimerIgnoreBotDeaths ? 1 : 0) << "|" << (TimerGoldGuaranteeEpic ? 1 : 0)
               << "|" << (TimerRewardUsePersonalLoot ? 1 : 0) << "|" << (TimerRewardBots ? 1 : 0)
               << "|" << TimerRewardEmblems[MEDAL_GOLD] << "|" << TimerRewardGearRolls[MEDAL_GOLD]
               << "|" << TimerRewardEmblems[MEDAL_SILVER] << "|" << TimerRewardGearRolls[MEDAL_SILVER]
               << "|" << TimerRewardEmblems[MEDAL_BRONZE] << "|" << TimerRewardGearRolls[MEDAL_BRONZE];
        }

        SendAddonPacket(player, c1.str());
        SendAddonPacket(player, c2.str());
        SendAddonPacket(player, c3.str());
    }

    void SendAddonTargetSync(Player* player, Creature* creature)
    {
        if (!player || !IsAddonSubscriber(player))
            return;
        if (!creature || !creature->IsInWorld() || !creature->FindMap())
        {
            SendAddonPacket(player, "TARGET|NONE");
            return;
        }
        CreatureTemplate const* cInfo = creature->GetCreatureTemplate();
        if (!cInfo) { SendAddonPacket(player, "TARGET|NONE"); return; }

        Map const* map = creature->FindMap();
        bool isDun = false, isRaid = false, isBG = false;
        GetMapEnv(map, isDun, isRaid, isBG);
        uint32 mapId = map->GetId();
        uint32 diff  = static_cast<uint32>(map->GetSpawnMode());
        uint32 entry = creature->GetEntry();
        uint32 tplEntry = cInfo->Entry;
        uint32 nativeMax = std::max<uint32>(1u, cInfo->maxlevel > 0 ? cInfo->maxlevel : cInfo->minlevel);
        uint32 liveLvl = creature->GetLevel();
        int32 delta = static_cast<int32>(liveLvl) - static_cast<int32>(nativeMax);
        uint32 gearLvl = std::min<uint32>(liveLvl, sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL));

        bool isBoss = (cInfo->rank == 3 || cInfo->rank == 2 || creature->IsDungeonBoss() || creature->isWorldBoss() || ((cInfo->type_flags & 0x00000004) != 0));
        bool isExcl = false, eligible = false;
        uint8 poolMode = POOL_DISABLED;
        uint32 minIlvl = 0, maxIlvl = 200, embId = 0, embCnt = 0;
        float cU = 0.0f, cR = 0.0f, cE = 0.0f;
        size_t coCnt = 0;

        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            if (!isBoss && (CompanionForcedBosses.count(entry) > 0 || CompanionForcedBosses.count(tplEntry) > 0)) isBoss = true;
            isExcl = (ExcludedMaps.count(mapId) > 0 || ExcludedCreatures.count(entry) > 0 || ExcludedCreatures.count(tplEntry) > 0);
            auto itCo = CreatureOverrides.find(entry);
            if (itCo == CreatureOverrides.end() && tplEntry != entry) itCo = CreatureOverrides.find(tplEntry);
            if (itCo != CreatureOverrides.end()) coCnt = itCo->second.size();
            if (BossEmblemsEnable && isBoss && !isExcl)
            {
                for (BossEmblemRule const& er : BossEmblems)
                    if (er.MapId == mapId && (er.Difficulty == -1 || er.Difficulty == static_cast<int32>(diff)))
                    { embId = er.ItemId; embCnt = er.Count; break; }
            }
            if (!isExcl && !isBG && Enable)
            {
                if (!isDun && !isRaid)
                {
                    eligible = OWEnable && gearLvl >= OWMinLevel && gearLvl <= OWMaxLevel && delta >= static_cast<int32>(OWMinLevelDelta);
                    poolMode = OWPoolMode; minIlvl = OWMinIlvl; maxIlvl = OWMaxIlvl;
                    uint8 rk = (cInfo->rank <= 4) ? cInfo->rank : 0;
                    cU = OWRankChances[rk].Uncommon; cR = OWRankChances[rk].Rare; cE = OWRankChances[rk].Epic;
                }
                else
                {
                    InstanceDiffConfig const& cfg = isRaid ? ((diff == 0) ? RaidNormal : RaidHeroic) : ((diff == 0) ? DungeonNormal : DungeonHeroic);
                    eligible = cfg.Enable && gearLvl >= cfg.MinLevel && gearLvl <= cfg.MaxLevel && delta >= static_cast<int32>(cfg.MinLevelDelta);
                    poolMode = isBoss ? cfg.BossPoolMode : cfg.TrashPoolMode;
                    minIlvl = cfg.MinIlvl; maxIlvl = cfg.MaxIlvl;
                    if (isBoss)
                    {
                        cU = 0.0f; cR = cfg.BossRareChance; cE = cfg.AllowEpic ? cfg.BossEpicChance : 0.0f;
                        for (MapOverrideRule const& mo : MapOverrides)
                            if (mo.MapId == mapId && (mo.Difficulty == -1 || mo.Difficulty == static_cast<int32>(diff)))
                            { minIlvl = mo.MinIlvl; maxIlvl = mo.MaxIlvl; poolMode = mo.BossPoolMode; break; }
                    }
                    else { cU = cfg.TrashChances.Uncommon; cR = cfg.TrashChances.Rare; cE = cfg.AllowEpic ? cfg.TrashChances.Epic : 0.0f; }
                }
            }
        }

        std::string safeName = creature->GetName();
        for (char& ch : safeName) if (ch == '|' || ch == '\t' || ch == '\r' || ch == '\n') ch = ' ';
        if (safeName.size() > 48u) safeName.resize(48u);

        std::ostringstream oss;
        oss << std::fixed << std::setprecision(1)
            << "TGT|" << entry << "|" << (isBoss ? 1 : 0) << "|" << (isExcl ? 1 : 0) << "|" << (eligible ? 1 : 0)
            << "|" << nativeMax << "|" << liveLvl << "|" << delta << "|" << static_cast<uint32>(poolMode)
            << "|" << minIlvl << "|" << maxIlvl << "|" << cU << "|" << cR << "|" << cE
            << "|" << embId << "|" << embCnt << "|" << coCnt << "|" << safeName;
        SendAddonPacket(player, oss.str());
    }

    void BroadcastAddonStateToAll()
    {
        std::vector<ObjectGuid> subs;
        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            if (AddonSubscribers.empty()) return;
            subs.reserve(AddonSubscribers.size());
            for (auto const& kv : AddonSubscribers) subs.push_back(kv.second);
        }
        for (ObjectGuid const& g : subs)
        {
            if (Player* p = ObjectAccessor::FindPlayer(g))
                if (p->IsInWorld())
                {
                    SendAddonConfigSync(p);
                    SendAddonSpecSync(p);
                    SendAddonEnvSync(p);
                }
        }
    }

    void SendAddonTimerStateToPlayer(Player* player, InstanceTimerState const& st, bool isStart)
    {
        if (!player || !IsAddonSubscriber(player))
            return;

        uint32 elapsed = ComputeTimerElapsedSec(st);
        uint8 curTier  = static_cast<uint8>(ComputeTimerMedal(elapsed, st.GoldSec, st.SilverSec, st.BronzeSec));

        std::ostringstream oss;
        if (isStart)
        {
            oss << "TIMER|START|" << st.MapId << "|" << elapsed << "|"
                << st.GoldSec << "|" << st.SilverSec << "|" << st.BronzeSec << "|"
                << st.KilledBossEntries.size() << "|" << st.RequiredBosses << "|"
                << st.TrashKilled << "|" << st.RequiredTrash << "|"
                << st.Deaths << "|" << st.PenaltySec << "|" << static_cast<uint32>(curTier);
        }
        else
        {
            oss << "TIMER|UPD|" << elapsed << "|"
                << st.KilledBossEntries.size() << "|" << st.RequiredBosses << "|"
                << st.TrashKilled << "|" << st.RequiredTrash << "|"
                << st.Deaths << "|" << st.PenaltySec << "|" << static_cast<uint32>(curTier);
        }
        SendAddonPacket(player, oss.str());
    }

    void BroadcastAddonTimerPacket(Map* map, InstanceTimerState const& st, bool isStart)
    {
        if (!map)
            return;

        bool syncOn = false;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            syncOn = Enable && TimerAddonSync;
        }
        if (!syncOn)
            return;

        for (auto itr = map->GetPlayers().begin(); itr != map->GetPlayers().end(); ++itr)
        {
            if (Player* p = itr->GetSource())
                if (IsAddonSubscriber(p))
                    SendAddonTimerStateToPlayer(p, st, isStart);
        }
    }

    void RegisterAddonSubscriber(Player* player, Creature* selectedCreature = nullptr, bool targetOnly = false)
    {
        if (!player || IsLikelyBotPlayer(player))
            return;

        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            AddonSubscribers[player->GetGUID().GetRawValue()] = player->GetGUID();
        }

        if (targetOnly)
        {
            SendAddonTargetSync(player, selectedCreature);
            return;
        }

        SendAddonConfigSync(player);
        SendAddonSpecSync(player);
        SendAddonEnvSync(player);
        if (selectedCreature)
            SendAddonTargetSync(player, selectedCreature);

        if (Map* map = player->FindMap())
        {
            uint32 instId = map->GetInstanceId();
            if (instId > 0)
            {
                InstanceTimerState snapshot;
                bool found = false;
                {
                    std::lock_guard<std::mutex> lock(RuntimeMutex);
                    auto it = ActiveInstanceTimers.find(instId);
                    if (it != ActiveInstanceTimers.end())
                    {
                        snapshot = it->second;
                        found = true;
                    }
                }
                if (found)
                    SendAddonTimerStateToPlayer(player, snapshot, true);
            }
        }
    }

    bool TryStartInstanceTimer(Map* map, Player* /*triggerPlayer*/, bool manualStart, std::string* outReply = nullptr)
    {
        EnsureConfigLoaded();
        if (!map)
            return false;

        bool isDun = false, isRaid = false, isBG = false;
        GetMapEnv(map, isDun, isRaid, isBG);
        uint32 instId = map->GetInstanceId();
        uint32 mapId  = map->GetId();
        uint32 diff   = static_cast<uint32>(map->GetSpawnMode());

        if (isBG || (!isDun && !isRaid) || instId == 0)
        {
            if (outReply) *outReply = "[Timer] You must be inside an instanced Dungeon or Raid.";
            return false;
        }

        bool enable = false, tEnable = false, allowEnv = false, reqScaled = true;
        bool announceChat = true, showBuff = false;
        uint32 buffSpellId = 0, autoBossPct = 100, defMinTrash = 0;
        float timeMult = 1.0f, gsWeight = 0.5f;
        std::string gsMultKey;
        TimerDiffTimes defTimes;
        bool hasOverride = false;
        TimerMapOverrideRule overrideRule;

        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            enable       = Enable;
            tEnable      = TimerEnable;
            allowEnv     = isRaid ? TimerAffectRaids : TimerAffectDungeons;
            reqScaled    = TimerRequireScaledInstance;
            announceChat = TimerAnnounceChat;
            showBuff     = TimerShowBuffIcon;
            buffSpellId  = TimerBuffSpellId;
            autoBossPct  = TimerAutoBossPercent;
            defMinTrash  = isRaid ? TimerMinTrashKillsRaid : TimerMinTrashKillsDungeon;
            timeMult     = TimerTimeMultiplier;
            gsMultKey    = TimerGlobalScalingMultKey;
            gsWeight     = TimerGlobalScalingMultWeight;

            if (!enable || !tEnable)
            {
                if (outReply) *outReply = "[Timer] Timed Instance Runs are disabled in mod_global_scaling_loot.conf (GlobalScalingLoot.Timer.Enable = 0).";
                return false;
            }
            if (!allowEnv)
            {
                if (outReply) *outReply = "[Timer] Timed Runs are disabled for this instance type.";
                return false;
            }
            if (ExcludedMaps.count(mapId) > 0 || TimerExcludedMaps.count(mapId) > 0)
            {
                if (outReply) *outReply = "[Timer] This map is excluded from Timed Runs.";
                return false;
            }

            if (isRaid)
                defTimes = (diff == 0) ? TimerRaidNormal : TimerRaidHeroic;
            else
                defTimes = (diff == 0) ? TimerDungeonNormal : TimerDungeonHeroic;

            for (TimerMapOverrideRule const& r : TimerMapOverrides)
            {
                if (r.MapId == mapId && (r.Difficulty == -1 || r.Difficulty == static_cast<int32>(diff)))
                {
                    hasOverride  = true;
                    overrideRule = r;
                    break;
                }
            }
        }

        if (reqScaled)
        {
            if (!sConfigMgr->GetOption<bool>("GlobalScaling.Enable", true))
            {
                if (outReply) *outReply = "[Timer] Requires mod-global-scaling to be enabled (or set Timer.RequireScaledInstance = 0).";
                return false;
            }
            std::set<uint32> gsExcl = ParseUInt32Set(sConfigMgr->GetOption<std::string>("GlobalScaling.ExcludedMaps", ""));
            if (gsExcl.count(mapId) > 0)
            {
                if (outReply) *outReply = "[Timer] Map is excluded in mod-global-scaling.";
                return false;
            }
        }

        uint32 detectedBosses = 1;
        {
            std::shared_lock<std::shared_mutex> poolLock(PoolRWLock);
            auto itB = AutoMapBossCounts.find(mapId);
            if (itB != AutoMapBossCounts.end() && itB->second > 0)
                detectedBosses = std::max<uint32>(1u, static_cast<uint32>(std::ceil(static_cast<double>(itB->second) * static_cast<double>(autoBossPct) / 100.0)));
        }

        float effMult = timeMult;
        if (!hasOverride && !gsMultKey.empty())
        {
            float gsVal = sConfigMgr->GetOption<float>(gsMultKey, 1.0f);
            if (gsVal > 0.0f)
                effMult *= std::max(0.25f, 1.0f + (gsVal - 1.0f) * gsWeight);
        }

        auto scaleMinToSec = [&](uint32 mins, bool applyMult) -> uint32
        {
            if (mins == 0)
                return 0;
            double secs = static_cast<double>(mins) * 60.0;
            if (applyMult)
                secs *= static_cast<double>(effMult);
            return std::max<uint32>(60u, static_cast<uint32>(std::llround(secs)));
        };

        InstanceTimerState st;
        st.InstanceId     = instId;
        st.MapId          = mapId;
        st.Difficulty     = diff;
        st.IsRaid         = isRaid;
        st.StartTime      = std::chrono::steady_clock::now();
        if (hasOverride)
        {
            st.GoldSec        = scaleMinToSec(overrideRule.GoldMin, false);
            st.SilverSec      = scaleMinToSec(overrideRule.SilverMin, false);
            st.BronzeSec      = scaleMinToSec(overrideRule.BronzeMin, false);
            st.RequiredBosses = (overrideRule.MinBosses > 0) ? overrideRule.MinBosses : detectedBosses;
            st.FinalBossEntry = overrideRule.FinalBossEntry;
            st.RequiredTrash  = overrideRule.MinTrashKills;
        }
        else
        {
            st.GoldSec        = scaleMinToSec(defTimes.GoldMin, true);
            st.SilverSec      = scaleMinToSec(defTimes.SilverMin, true);
            st.BronzeSec      = scaleMinToSec(defTimes.BronzeMin, true);
            st.RequiredBosses = detectedBosses;
            st.FinalBossEntry = 0;
            st.RequiredTrash  = defMinTrash;
        }

        if (st.GoldSec == 0 && st.SilverSec == 0 && st.BronzeSec == 0)
        {
            if (outReply) *outReply = "[Timer] All Gold/Silver/Bronze time limits are 0 for this map.";
            return false;
        }

        st.LastAnnouncedTier = static_cast<uint8>(ComputeTimerMedal(0, st.GoldSec, st.SilverSec, st.BronzeSec));

        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            if (ActiveInstanceTimers.count(instId) > 0)
            {
                if (outReply) *outReply = "[Timer] A timed run is already active in this instance.";
                return false;
            }
            if (!manualStart && CompletedInstanceTimers.count(instId) > 0)
                return false;

            CompletedInstanceTimers.erase(instId);
            ActiveInstanceTimers[instId] = st;
        }

        if (showBuff && buffSpellId > 0)
        {
            uint32 remSec = ComputeTimerTierRemainingSec(0, st.GoldSec, st.SilverSec, st.BronzeSec);
            for (auto itr = map->GetPlayers().begin(); itr != map->GetPlayers().end(); ++itr)
                if (Player* p = itr->GetSource())
                    SyncTimerBuffForPlayer(p, buffSpellId, remSec);
        }

        if (announceChat)
        {
            std::ostringstream oss;
            oss << "[Timer] Timed run started! ";
            if (st.GoldSec > 0)   oss << "Gold: "   << FormatTimerDuration(st.GoldSec)   << " | ";
            if (st.SilverSec > 0) oss << "Silver: " << FormatTimerDuration(st.SilverSec) << " | ";
            if (st.BronzeSec > 0) oss << "Bronze: " << FormatTimerDuration(st.BronzeSec) << " | ";
            oss << "Bosses: 0/" << st.RequiredBosses;
            if (st.RequiredTrash > 0)
                oss << " | Trash: 0/" << st.RequiredTrash;
            BroadcastTimerChat(map, oss.str());
        }

        BroadcastAddonTimerPacket(map, st, true);

        if (outReply) *outReply = "[Timer] Timed run started for this instance.";
        return true;
    }

    bool StopInstanceTimer(Map* map, std::string& outReply)
    {
        if (!map || map->GetInstanceId() == 0)
        {
            outReply = "[Timer] You are not inside an instanced Dungeon or Raid.";
            return false;
        }

        uint32 instId = map->GetInstanceId();
        bool existed = false;
        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            existed = (ActiveInstanceTimers.erase(instId) > 0);
            if (existed)
                CompletedInstanceTimers.insert(instId);
        }

        if (!existed)
        {
            outReply = "[Timer] No active timed run in this instance.";
            return false;
        }

        uint32 buffSpellId = 0;
        bool announceChat = true, addonSync = true;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            buffSpellId  = TimerBuffSpellId;
            announceChat = TimerAnnounceChat;
            addonSync    = TimerAddonSync;
        }

        for (auto itr = map->GetPlayers().begin(); itr != map->GetPlayers().end(); ++itr)
        {
            if (Player* p = itr->GetSource())
            {
                ClearTimerBuffForPlayer(p, buffSpellId);
                if (addonSync && IsAddonSubscriber(p))
                    SendAddonPacket(p, "TIMER|STOP");
            }
        }

        if (announceChat)
            BroadcastTimerChat(map, "[Timer] Timed run cancelled.");

        outReply = "[Timer] Timed run stopped.";
        return true;
    }

    void CompleteInstanceTimer(Map* map, InstanceTimerState const& st, TimerMedal medal)
    {
        if (!map)
            return;

        uint32 elapsed = ComputeTimerElapsedSec(st);

        bool announceChat = true, addonSync = true, goldEpic = true, usePLoot = true, rewardBots = false, mailFull = true;
        uint32 buffSpellId = 0, rewardEmblems = 0, rewardGearRolls = 0, emblemItemId = 0;
        uint8 poolMode = POOL_DUNGEON, pArmorMode = 1;
        bool pMatchWeapons = true, pPreferSpec = true, allowEpic = false;
        uint32 lvlRange = 4, minIlvl = 0, maxIlvl = 200;
        float bossRareChance = 85.0f, bossEpicChance = 0.0f;
        std::set<uint32> excludedItemsCopy;

        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            announceChat    = TimerAnnounceChat;
            addonSync       = TimerAddonSync;
            buffSpellId     = TimerBuffSpellId;
            rewardEmblems   = TimerRewardEmblems[medal];
            rewardGearRolls = TimerRewardGearRolls[medal];
            goldEpic        = TimerGoldGuaranteeEpic;
            usePLoot        = TimerRewardUsePersonalLoot;
            rewardBots      = TimerRewardBots;
            mailFull        = TimerRewardSendMailIfFull;
            pArmorMode      = PersonalLootArmorFilterMode;
            pMatchWeapons   = PersonalLootMatchClassWeapons;
            pPreferSpec     = PersonalLootPreferSpecStats;
            excludedItemsCopy = ExcludedItems;

            // Resolve emblem item ID (map BossEmblems rule -> fallback emblem)
            for (BossEmblemRule const& er : BossEmblems)
            {
                if (er.MapId == st.MapId && (er.Difficulty == -1 || er.Difficulty == static_cast<int32>(st.Difficulty)))
                {
                    emblemItemId = er.ItemId;
                    break;
                }
            }
            if (emblemItemId == 0)
                emblemItemId = TimerFallbackEmblemItemId;

            InstanceDiffConfig const& cfg = st.IsRaid
                ? ((st.Difficulty == 0) ? RaidNormal : RaidHeroic)
                : ((st.Difficulty == 0) ? DungeonNormal : DungeonHeroic);

            poolMode       = cfg.BossPoolMode;
            lvlRange       = cfg.LevelRange;
            minIlvl        = cfg.MinIlvl;
            maxIlvl        = cfg.MaxIlvl;
            allowEpic      = cfg.AllowEpic;
            bossRareChance = cfg.BossRareChance;
            bossEpicChance = cfg.BossEpicChance;

            for (MapOverrideRule const& mo : MapOverrides)
            {
                if (mo.MapId == st.MapId && (mo.Difficulty == -1 || mo.Difficulty == static_cast<int32>(st.Difficulty)))
                {
                    minIlvl  = mo.MinIlvl;
                    maxIlvl  = mo.MaxIlvl;
                    poolMode = mo.BossPoolMode;
                    break;
                }
            }
        }

        uint32 maxPlayerLvl = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);
        bool useWorldCurve  = (poolMode == POOL_OVERWORLD_BOE);
        char const* toastTag = (medal == MEDAL_GOLD) ? "TIMER_GOLD" : ((medal == MEDAL_SILVER) ? "TIMER_SILVER" : "TIMER_BRONZE");

        for (auto itr = map->GetPlayers().begin(); itr != map->GetPlayers().end(); ++itr)
        {
            Player* member = itr->GetSource();
            if (!member || !member->IsInWorld())
                continue;

            ClearTimerBuffForPlayer(member, buffSpellId);

            if (addonSync && IsAddonSubscriber(member))
            {
                std::ostringstream oss;
                oss << "TIMER|END|" << static_cast<uint32>(medal) << "|" << elapsed << "|" << st.Deaths
                    << "|" << rewardEmblems << "|" << rewardGearRolls;
                SendAddonPacket(member, oss.str());
            }

            if (medal == MEDAL_NONE)
                continue;
            if (!rewardBots && IsLikelyBotPlayer(member))
                continue;

            if (rewardEmblems > 0 && emblemItemId > 0)
            {
                GrantCurrencyOrItem(member, emblemItemId, rewardEmblems);
                SendAddonLootToast(member, toastTag, emblemItemId, rewardEmblems);
            }

            if (rewardGearRolls > 0 && poolMode != POOL_DISABLED)
            {
                uint32 gearLvl = std::min<uint32>(st.HighestBossLevel > 0 ? st.HighestBossLevel : member->GetLevel(), maxPlayerLvl);

                for (uint32 r = 0; r < rewardGearRolls; ++r)
                {
                    uint8 quality = ITEM_QUALITY_RARE;
                    if (medal == MEDAL_GOLD && goldEpic && (allowEpic || st.IsRaid || maxIlvl >= 200))
                        quality = ITEM_QUALITY_EPIC;
                    else if (allowEpic && bossEpicChance > 0.0f && roll_chance_f(bossEpicChance))
                        quality = ITEM_QUALITY_EPIC;
                    else if (bossRareChance > 0.0f)
                        quality = ITEM_QUALITY_RARE;

                    uint32 itemId = 0;
                    if (usePLoot)
                    {
                        itemId = RollPersonalItemFromPools(
                            member, poolMode, quality, gearLvl, lvlRange, minIlvl, maxIlvl,
                            useWorldCurve, false, pArmorMode, pMatchWeapons, pPreferSpec, excludedItemsCopy);
                        if (itemId == 0 && quality == ITEM_QUALITY_EPIC)
                            itemId = RollPersonalItemFromPools(
                                member, poolMode, ITEM_QUALITY_RARE, gearLvl, lvlRange, minIlvl, maxIlvl,
                                useWorldCurve, false, pArmorMode, pMatchWeapons, pPreferSpec, excludedItemsCopy);
                    }
                    else
                    {
                        itemId = RollItemFromPools(poolMode, quality, gearLvl, lvlRange, minIlvl, maxIlvl, useWorldCurve, false, excludedItemsCopy);
                        if (itemId == 0 && quality == ITEM_QUALITY_EPIC)
                            itemId = RollItemFromPools(poolMode, ITEM_QUALITY_RARE, gearLvl, lvlRange, minIlvl, maxIlvl, useWorldCurve, false, excludedItemsCopy);
                    }

                    if (itemId > 0)
                        GrantPersonalLootItem(member, itemId, mailFull, usePLoot && pPreferSpec, toastTag);
                }
            }
        }

        if (announceChat)
        {
            std::ostringstream oss;
            if (medal != MEDAL_NONE)
            {
                oss << "[Timer] Completed in " << FormatTimerDuration(elapsed)
                    << " — Medal: " << GetMedalLabel(medal)
                    << " (Deaths: " << st.Deaths << ")! Bonus: +"
                    << rewardEmblems << " emblem(s), +" << rewardGearRolls << " gear roll(s).";
            }
            else
            {
                oss << "[Timer] Time expired (" << FormatTimerDuration(elapsed) << ", Deaths: " << st.Deaths << ") — no bonus medal earned.";
            }
            BroadcastTimerChat(map, oss.str());
        }
    }

    void OnTimerCreatureKilled(Player* /*player*/, Creature* killed)
    {
        if (!killed)
            return;

        Map* map = killed->FindMap();
        if (!map || map->GetInstanceId() == 0)
            return;

        CreatureTemplate const* cInfo = killed->GetCreatureTemplate();
        if (!cInfo)
            return;

        uint32 instId = map->GetInstanceId();
        uint32 entry  = killed->GetEntry();
        uint32 tplEntry = cInfo->Entry;

        bool forcedBoss = false, announceChat = true;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            if (!Enable || !TimerEnable)
                return;
            forcedBoss   = (CompanionForcedBosses.count(entry) > 0 || CompanionForcedBosses.count(tplEntry) > 0);
            announceChat = TimerAnnounceChat;
        }

        bool isTimerBoss = (cInfo->rank == 3) || killed->IsDungeonBoss() || forcedBoss;

        InstanceTimerState snapshot;
        bool hasTimer = false;
        bool completedNow = false;
        bool bossIncremented = false;
        TimerMedal earnedMedal = MEDAL_NONE;

        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            auto it = ActiveInstanceTimers.find(instId);
            if (it == ActiveInstanceTimers.end())
                return;

            InstanceTimerState& st = it->second;
            hasTimer = true;

            if (isTimerBoss || (st.FinalBossEntry > 0 && (entry == st.FinalBossEntry || tplEntry == st.FinalBossEntry)))
            {
                if (st.KilledBossEntries.insert(entry).second)
                    bossIncremented = true;
                if (st.FinalBossEntry > 0 && (entry == st.FinalBossEntry || tplEntry == st.FinalBossEntry))
                    st.FinalBossKilled = true;
                if (killed->GetLevel() > st.HighestBossLevel)
                    st.HighestBossLevel = killed->GetLevel();
            }
            else if (!killed->IsCritter() && !killed->IsTrigger())
            {
                ++st.TrashKilled;
            }

            bool bossesDone = (st.KilledBossEntries.size() >= st.RequiredBosses) &&
                              (st.FinalBossEntry == 0 || st.FinalBossKilled);
            bool trashDone  = (st.TrashKilled >= st.RequiredTrash);

            snapshot = st;
            if (bossesDone && trashDone)
            {
                completedNow = true;
                earnedMedal  = ComputeTimerMedal(ComputeTimerElapsedSec(st), st.GoldSec, st.SilverSec, st.BronzeSec);
                ActiveInstanceTimers.erase(it);
                CompletedInstanceTimers.insert(instId);
            }
        }

        if (!hasTimer)
            return;

        if (completedNow)
        {
            CompleteInstanceTimer(map, snapshot, earnedMedal);
            return;
        }

        if (bossIncremented)
        {
            if (announceChat)
            {
                uint32 elapsed = ComputeTimerElapsedSec(snapshot);
                TimerMedal cur = ComputeTimerMedal(elapsed, snapshot.GoldSec, snapshot.SilverSec, snapshot.BronzeSec);
                std::ostringstream oss;
                oss << "[Timer] Boss defeated (" << snapshot.KilledBossEntries.size() << "/" << snapshot.RequiredBosses
                    << ") — Elapsed: " << FormatTimerDuration(elapsed) << " | Current tier: " << GetMedalLabel(cur);
                if (snapshot.RequiredTrash > 0)
                    oss << " | Trash: " << snapshot.TrashKilled << "/" << snapshot.RequiredTrash;
                BroadcastTimerChat(map, oss.str());
            }
            BroadcastAddonTimerPacket(map, snapshot, false);
        }
    }

    void OnTimerPlayerDied(Player* killed)
    {
        if (!killed)
            return;

        Map* map = killed->FindMap();
        if (!map || map->GetInstanceId() == 0)
            return;

        uint32 penalty = 0;
        bool ignoreBots = true, announceChat = true;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            if (!Enable || !TimerEnable)
                return;
            penalty      = TimerDeathPenaltySeconds;
            ignoreBots   = TimerIgnoreBotDeaths;
            announceChat = TimerAnnounceChat;
        }

        if (ignoreBots && IsLikelyBotPlayer(killed))
            return;

        uint32 instId = map->GetInstanceId();
        uint64 pGuid  = killed->GetGUID().GetRawValue();
        InstanceTimerState snapshot;
        bool updated = false;

        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            auto it = ActiveInstanceTimers.find(instId);
            if (it == ActiveInstanceTimers.end())
                return;

            InstanceTimerState& st = it->second;
            if (!st.DeadPlayerGuids.insert(pGuid).second)
                return;

            ++st.Deaths;
            st.PenaltySec += penalty;
            snapshot = st;
            updated = true;
        }

        if (updated)
        {
            if (announceChat && penalty > 0)
            {
                std::ostringstream oss;
                oss << "[Timer] Death penalty (+" << penalty << "s) — Total deaths: " << snapshot.Deaths
                    << " | Elapsed: " << FormatTimerDuration(ComputeTimerElapsedSec(snapshot));
                BroadcastTimerChat(map, oss.str());
            }
            BroadcastAddonTimerPacket(map, snapshot, false);
        }
    }

    void OnTimerPlayerMapChanged(Player* player)
    {
        if (!player || !player->IsInWorld())
            return;

        EnsureConfigLoaded();
        Map* map = player->FindMap();
        if (!map)
            return;

        bool tEnable = false, showBuff = false;
        uint8 startMode = TIMER_START_MANUAL;
        uint32 buffSpellId = 0;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            tEnable     = Enable && TimerEnable;
            startMode   = TimerStartModeCfg;
            showBuff    = TimerShowBuffIcon;
            buffSpellId = TimerBuffSpellId;
        }

        if (IsAddonSubscriber(player))
            SendAddonEnvSync(player);

        uint32 instId = map->GetInstanceId();
        if (instId == 0)
        {
            ClearTimerBuffForPlayer(player, buffSpellId);
            if (IsAddonSubscriber(player))
                SendAddonPacket(player, "TIMER|STOP");
            return;
        }

        if (!tEnable)
            return;

        InstanceTimerState snapshot;
        bool active = false;
        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            auto it = ActiveInstanceTimers.find(instId);
            if (it != ActiveInstanceTimers.end())
            {
                snapshot = it->second;
                active = true;
            }
        }

        if (active)
        {
            if (showBuff && buffSpellId > 0)
                SyncTimerBuffForPlayer(player, buffSpellId, ComputeTimerTierRemainingSec(ComputeTimerElapsedSec(snapshot), snapshot.GoldSec, snapshot.SilverSec, snapshot.BronzeSec));
            if (IsAddonSubscriber(player))
                SendAddonTimerStateToPlayer(player, snapshot, true);
        }
        else if (startMode == TIMER_START_ON_ENTER && !IsLikelyBotPlayer(player))
        {
            TryStartInstanceTimer(map, player, false);
        }
    }

    void UpdateInstanceTimers(uint32 diff)
    {
        TimerUpdateAccumMs += diff;
        if (TimerUpdateAccumMs < 1000u)
            return;
        TimerUpdateAccumMs = 0;

        bool tEnable = false, announceChat = true, showBuff = false;
        uint32 buffSpellId = 0;
        {
            std::shared_lock<std::shared_mutex> cfgLock(ConfigRWLock);
            tEnable      = Enable && TimerEnable;
            announceChat = TimerAnnounceChat;
            showBuff     = TimerShowBuffIcon;
            buffSpellId  = TimerBuffSpellId;
        }

        if (!tEnable)
            return;

        std::vector<uint32> instIds;
        {
            std::lock_guard<std::mutex> lock(RuntimeMutex);
            if (ActiveInstanceTimers.empty())
                return;
            instIds.reserve(ActiveInstanceTimers.size());
            for (auto const& kv : ActiveInstanceTimers)
                instIds.push_back(kv.first);
        }

        for (uint32 instId : instIds)
        {
            InstanceTimerState st;
            bool exists = false;
            {
                std::lock_guard<std::mutex> lock(RuntimeMutex);
                auto it = ActiveInstanceTimers.find(instId);
                if (it != ActiveInstanceTimers.end())
                {
                    st = it->second;
                    exists = true;
                }
            }
            if (!exists)
                continue;

            Map* map = sMapMgr->FindMap(st.MapId, st.InstanceId);
            if (!map)
            {
                std::lock_guard<std::mutex> lock(RuntimeMutex);
                ActiveInstanceTimers.erase(instId);
                continue;
            }

            uint32 elapsed = ComputeTimerElapsedSec(st);
            TimerMedal curTier = ComputeTimerMedal(elapsed, st.GoldSec, st.SilverSec, st.BronzeSec);
            uint32 remSec = ComputeTimerTierRemainingSec(elapsed, st.GoldSec, st.SilverSec, st.BronzeSec);

            bool expiredNow = (curTier == MEDAL_NONE);
            bool tierChanged = (static_cast<uint8>(curTier) != st.LastAnnouncedTier);
            bool warn5 = (!expiredNow && !st.Warned5Min && remSec <= 300u && remSec > 60u);
            bool warn1 = (!expiredNow && !st.Warned1Min && remSec <= 60u && remSec > 0u);
            bool periodicSync = false;

            // Clear resurrected players from DeadPlayerGuids and sync buff aura
            std::vector<uint64> aliveGuids;
            for (auto itr = map->GetPlayers().begin(); itr != map->GetPlayers().end(); ++itr)
            {
                if (Player* p = itr->GetSource())
                {
                    if (p->IsInWorld() && p->IsAlive())
                    {
                        aliveGuids.push_back(p->GetGUID().GetRawValue());
                        if (!expiredNow && showBuff && buffSpellId > 0)
                            SyncTimerBuffForPlayer(p, buffSpellId, remSec);
                    }
                }
            }

            {
                std::lock_guard<std::mutex> lock(RuntimeMutex);
                auto it = ActiveInstanceTimers.find(instId);
                if (it == ActiveInstanceTimers.end())
                    continue;

                if (expiredNow)
                {
                    st = it->second;
                    ActiveInstanceTimers.erase(it);
                    CompletedInstanceTimers.insert(instId);
                }
                else
                {
                    for (uint64 ag : aliveGuids)
                        it->second.DeadPlayerGuids.erase(ag);

                    if (tierChanged)
                    {
                        it->second.LastAnnouncedTier = static_cast<uint8>(curTier);
                        it->second.Warned5Min = false;
                        it->second.Warned1Min = false;
                    }
                    if (warn5) it->second.Warned5Min = true;
                    if (warn1) it->second.Warned1Min = true;

                    ++it->second.SecondsSinceAddonSync;
                    if (tierChanged || it->second.SecondsSinceAddonSync >= 5u)
                    {
                        it->second.SecondsSinceAddonSync = 0;
                        periodicSync = true;
                    }
                    st = it->second;
                }
            }

            if (expiredNow)
            {
                CompleteInstanceTimer(map, st, MEDAL_NONE);
                continue;
            }

            if (announceChat)
            {
                if (tierChanged)
                {
                    std::ostringstream oss;
                    oss << "[Timer] Tier updated: now racing for " << GetMedalLabel(curTier)
                        << " (" << FormatTimerDuration(remSec) << " remaining).";
                    BroadcastTimerChat(map, oss.str());
                }
                else if (warn5)
                {
                    BroadcastTimerChat(map, std::string("[Timer] 5 minutes remaining for ") + GetMedalLabel(curTier) + "!");
                }
                else if (warn1)
                {
                    BroadcastTimerChat(map, std::string("[Timer] 1 minute remaining for ") + GetMedalLabel(curTier) + "!");
                }
            }

            if (periodicSync)
                BroadcastAddonTimerPacket(map, st, false);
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
    if (reload)
        GlobalScalingLoot::BroadcastAddonStateToAll();
}

void GlobalScalingLoot_WorldScript::OnStartup()
{
    GlobalScalingLoot::BuildItemPools();
}

void GlobalScalingLoot_WorldScript::OnUpdate(uint32 diff)
{
    GlobalScalingLoot::UpdateInstanceTimers(diff);
}

GlobalScalingLoot_CreatureScript::GlobalScalingLoot_CreatureScript()
    : AllCreatureScript("GlobalScalingLoot_CreatureScript") {}

void GlobalScalingLoot_CreatureScript::OnCreatureRemoveWorld(Creature* creature)
{
    if (!creature)
        return;

    uint64 guid = creature->GetGUID().GetRawValue();
    std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
    GlobalScalingLoot::ScheduledCreatures.erase(guid);
    GlobalScalingLoot::ProcessedCreatures.erase(guid);
    GlobalScalingLoot::PendingPersonalLoot.erase(guid);
}

GlobalScalingLoot_UnitScript::GlobalScalingLoot_UnitScript()
    : UnitScript("GlobalScalingLoot_UnitScript") {}

void GlobalScalingLoot_UnitScript::OnUnitEnterCombat(Unit* unit, Unit* attacker)
{
    if (!unit)
        return;

    if (Creature* creature = unit->ToCreature())
    {
        uint64 guid = creature->GetGUID().GetRawValue();
        {
            std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
            GlobalScalingLoot::ScheduledCreatures.erase(guid);
            GlobalScalingLoot::ProcessedCreatures.erase(guid);
            GlobalScalingLoot::PendingPersonalLoot.erase(guid);
        }

        // StartMode 1 (First Combat): only trigger on player/bot-owned combat (ignore NPC-vs-NPC fights)
        if (attacker && !creature->IsCritter() && !creature->IsTrigger())
        {
            if (Player* ownerPlayer = attacker->GetCharmerOrOwnerPlayerOrPlayerItself())
            {
                if (Map* map = creature->FindMap())
                {
                    if (map->GetInstanceId() > 0)
                    {
                        bool autoFirstCombat = false;
                        {
                            std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
                            autoFirstCombat = GlobalScalingLoot::Enable &&
                                              GlobalScalingLoot::TimerEnable &&
                                              GlobalScalingLoot::TimerStartModeCfg == GlobalScalingLoot::TIMER_START_FIRST_COMBAT;
                        }
                        if (autoFirstCombat)
                            GlobalScalingLoot::TryStartInstanceTimer(map, ownerPlayer, false);
                    }
                }
            }
        }
    }
}

GlobalScalingLoot_PlayerScript::GlobalScalingLoot_PlayerScript()
    : PlayerScript("GlobalScalingLoot_PlayerScript") {}

void GlobalScalingLoot_PlayerScript::OnPlayerMapChanged(Player* player)
{
    GlobalScalingLoot::OnTimerPlayerMapChanged(player);
}

void GlobalScalingLoot_PlayerScript::OnPlayerKilledByCreature(Creature* /*killer*/, Player* killed)
{
    GlobalScalingLoot::OnTimerPlayerDied(killed);
}

// Runs right as a creature dies; schedules a 1ms event right after Unit::Kill finishes FillLoot
// so scaled items, emblems, Personal Loot, and native equipment removal are applied BEFORE GroupLoot / NeedBeforeGreed!
void GlobalScalingLoot_PlayerScript::OnPlayerCreatureKillCredit(Player* player, Creature* killed)
{
    if (!player || !killed || !killed->IsInWorld())
        return;

    GlobalScalingLoot::EnsureConfigLoaded();
    {
        std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
        if (!GlobalScalingLoot::Enable)
            return;
    }

    uint64 guid = killed->GetGUID().GetRawValue();
    {
        std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
        if (GlobalScalingLoot::ProcessedCreatures.count(guid) > 0 || !GlobalScalingLoot::ScheduledCreatures.insert(guid).second)
            return;
    }

    GlobalScalingLoot::OnTimerCreatureKilled(player, killed);

    ObjectGuid killerGuid = player->GetGUID();
    killed->m_Events.AddEvent(new GlobalScalingLootBasicEvent(
        [killed, guid, killerGuid]()
        {
            {
                std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
                GlobalScalingLoot::ScheduledCreatures.erase(guid);
            }

            if (!killed || !killed->IsInWorld() || killed->IsAlive())
                return;

            // Only process before SendLoot (loot_type == LOOT_NONE)
            if (killed->loot.loot_type != LOOT_NONE)
                return;

            Player* lootPlayer = killed->GetLootRecipient();
            if (!lootPlayer)
                lootPlayer = ObjectAccessor::FindPlayer(killerGuid);

            GlobalScalingLoot::ProcessCreatureLoot(lootPlayer, killed, &killed->loot, true);
        },
        [guid]()
        {
            std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
            GlobalScalingLoot::ScheduledCreatures.erase(guid);
        }
    ), killed->m_Events.CalculateTime(1));
}

// Optional QoL: makes legacy non-personal quest drop items lootable by every eligible group member (freeforall = true).
// Safeguarded: ignores solo play, follow_loot_rules drops, quest starters (boss heads), legendaries, BGs, and raids by default.
void GlobalScalingLoot_PlayerScript::OnPlayerBeforeFillQuestLootItem(Player* player, LootItem& item)
{
    if (!player || !player->GetGroup())
        return;

    if (!item.needs_quest || item.freeforall || item.follow_loot_rules)
        return;

    Map const* map = player->FindMap();
    if (!map)
        return;

    bool isDungeon = false, isRaid = false, isBattleground = false;
    GlobalScalingLoot::GetMapEnv(map, isDungeon, isRaid, isBattleground);
    if (isBattleground)
        return;

    uint32 mapId = map->GetId();
    GlobalScalingLoot::EnsureConfigLoaded();

    bool allowed = false;
    {
        std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
        if (!GlobalScalingLoot::Enable || !GlobalScalingLoot::GroupQuestDropsEnable)
            return;

        if (GlobalScalingLoot::ExcludedMaps.count(mapId) > 0)
            return;
        if (GlobalScalingLoot::ExcludedItems.count(item.itemid) > 0 ||
            GlobalScalingLoot::GroupQuestDropsExcludedItems.count(item.itemid) > 0)
            return;

        if (isRaid)
            allowed = GlobalScalingLoot::GroupQuestDropsAffectRaids;
        else if (isDungeon)
            allowed = GlobalScalingLoot::GroupQuestDropsAffectDungeons;
        else
            allowed = GlobalScalingLoot::GroupQuestDropsAffectOverworld;
    }

    if (!allowed)
        return;

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(item.itemid);
    if (!proto)
        return;

    // Strict safeguards: never duplicate quest-starter drops (e.g. Boss Heads) or Legendaries
    if (proto->StartQuest > 0 || proto->Quality >= ITEM_QUALITY_LEGENDARY)
        return;

    item.freeforall = true;
}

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
        // Only act on corpse loot (never pickpocketing or skinning)
        if (loot->loot_type != LOOT_CORPSE)
            return;

        if (Creature* creature = map->GetCreature(lootGuid))
        {
            // Fallback if player clicked on the exact kill tick before the 1ms event ran
            GlobalScalingLoot::ProcessCreatureLoot(player, creature, loot, false);
            // Mode 2 (Personal Loot On Corpse Click): claim personal item once per player
            GlobalScalingLoot::TryClaimPersonalLootOnClick(player, creature);
        }
    }
    else if (lootGuid.IsGameObject())
    {
        if (loot->loot_type != LOOT_CORPSE)
            return;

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
    bool matchChoice = true, matchFixed = true, allowFallback = false, respectFC = true, preferSpec = true, mailFull = true;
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
        preferSpec     = GlobalScalingLoot::QuestPreferSpecStats;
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
        if (!origProto || !IsEquippableGear(origProto))
            continue;

        if (origProto->Quality >= 5 || !allowQual[origProto->Quality])
            continue;

        uint32 matchedId = GlobalScalingLoot::FindMatchingQuestItem(
            origProto, player, poolMode, playerLevel, maxIlvl,
            allowFallback, respectFC, preferSpec, excludedItems);

        if (matchedId > 0)
        {
            GlobalScalingLoot::GrantScaledQuestItem(player, matchedId, mailFull, preferSpec);
            if (debugLog)
            {
                GlobalScalingLoot::StatArchetype arch = GlobalScalingLoot::ARCH_MELEE_STR;
                char const* specLabel = GlobalScalingLoot::ResolveEffectiveLootSpec(player, arch)
                    ? GlobalScalingLoot::GetArchetypeLabel(arch)
                    : "Any";
                LOG_INFO("module", "mod-global-scaling-loot: Quest {} (Lv {}) for {} (Lv {}, {}) matched item {} -> bonus item {}.",
                    quest->GetQuestId(), questLevel, player->GetName(), playerLevel, specLabel, origItemId, matchedId);
            }
        }
    }
}

void GlobalScalingLoot_PlayerScript::OnPlayerLogout(Player* player)
{
    if (!player)
        return;

    uint64 guid = player->GetGUID().GetRawValue();
    std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
    GlobalScalingLoot::PendingQuestRewardItems.erase(guid);
    GlobalScalingLoot::PlayerLootSpecOverrides.erase(guid);
    GlobalScalingLoot::PlayerBadLuckMisses.erase(guid);
    GlobalScalingLoot::AddonSubscribers.erase(guid);
}

//==================================================================================================
// GM & Player Commands (.gsloot)
//==================================================================================================

GlobalScalingLoot_CommandScript::GlobalScalingLoot_CommandScript()
    : CommandScript("GlobalScalingLoot_CommandScript") {}

ChatCommandTable GlobalScalingLoot_CommandScript::GetCommands() const
{
    static ChatCommandTable targetSubTable =
    {
        { "exclude", HandleTargetExcludeCommand, SEC_ADMINISTRATOR, Console::No }
    };

    static ChatCommandTable gslootTable =
    {
        { "info",        HandleInfoCommand,        SEC_PLAYER,        Console::No },
        { "status",      HandleStatusCommand,      SEC_PLAYER,        Console::No },
        { "lootspec",    HandleLootSpecCommand,    SEC_PLAYER,        Console::No },
        { "timer",       HandleTimerCommand,       SEC_PLAYER,        Console::No },
        { "sync",        HandleSyncCommand,        SEC_PLAYER,        Console::No },
        { "toggle",      HandleToggleCommand,      SEC_ADMINISTRATOR, Console::No },
        { "set",         HandleSetCommand,         SEC_ADMINISTRATOR, Console::No },
        { "preset",      HandlePresetCommand,      SEC_ADMINISTRATOR, Console::No },
        { "emblem",      HandleEmblemCommand,      SEC_ADMINISTRATOR, Console::No },
        { "mapoverride", HandleMapOverrideCommand, SEC_ADMINISTRATOR, Console::No },
        { "target",      targetSubTable },
        { "test",        HandleTestCommand,        SEC_ADMINISTRATOR, Console::No },
        { "rebuild",     HandleRebuildCommand,     SEC_ADMINISTRATOR, Console::No }
    };

    static ChatCommandTable rootTable = { { "gsloot", gslootTable } };
    return rootTable;
}

bool GlobalScalingLoot_CommandScript::HandleInfoCommand(ChatHandler* handler)
{
    GlobalScalingLoot::EnsureConfigLoaded();

    bool enable, owEnable, qEnable, qSpecStats, coEnable, chEnable, embEnable;
    bool remOW, remDun, remRaid, remOnlyBonus;
    uint32 remMinQual;
    size_t remProtCnt, mapOvCnt, coCnt, chCnt, embCnt;
    uint32 qMin, qMax;
    uint8 pMode, pArmor;
    bool pBossOnly, pSolo, pSpec;
    bool gqdEnable, gqdOW, gqdDun, gqdRaid;

    {
        std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
        enable       = GlobalScalingLoot::Enable;
        owEnable     = GlobalScalingLoot::OWEnable;
        qEnable      = GlobalScalingLoot::QuestEnable;
        qSpecStats   = GlobalScalingLoot::QuestPreferSpecStats;
        qMin         = GlobalScalingLoot::QuestMinPlayerLevel;
        qMax         = GlobalScalingLoot::QuestMaxPlayerLevel;
        coEnable     = GlobalScalingLoot::CreatureOverridesEnable;
        chEnable     = GlobalScalingLoot::ChestOverridesEnable;
        embEnable    = GlobalScalingLoot::BossEmblemsEnable;
        remOW        = GlobalScalingLoot::RemoveNativeEquipOverworld;
        remDun       = GlobalScalingLoot::RemoveNativeEquipDungeon;
        remRaid      = GlobalScalingLoot::RemoveNativeEquipRaid;
        remOnlyBonus = GlobalScalingLoot::RemoveNativeEquipOnlyIfBonusDropped;
        remMinQual   = GlobalScalingLoot::RemoveNativeEquipMinQuality;
        remProtCnt   = GlobalScalingLoot::RemoveNativeEquipProtectedItems.size();
        mapOvCnt     = GlobalScalingLoot::MapOverrides.size();
        coCnt        = GlobalScalingLoot::CreatureOverrides.size();
        chCnt        = GlobalScalingLoot::ChestOverrides.size();
        embCnt       = GlobalScalingLoot::BossEmblems.size();
        pMode        = GlobalScalingLoot::PersonalLootModeCfg;
        pArmor       = GlobalScalingLoot::PersonalLootArmorFilterMode;
        pBossOnly    = GlobalScalingLoot::PersonalLootBossOnly;
        pSolo        = GlobalScalingLoot::PersonalLootAllowSolo;
        pSpec        = GlobalScalingLoot::PersonalLootPreferSpecStats;
        gqdEnable    = GlobalScalingLoot::GroupQuestDropsEnable;
        gqdOW        = GlobalScalingLoot::GroupQuestDropsAffectOverworld;
        gqdDun       = GlobalScalingLoot::GroupQuestDropsAffectDungeons;
        gqdRaid      = GlobalScalingLoot::GroupQuestDropsAffectRaids;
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
    handler->PSendSysMessage("Status: {} | Overworld: {} | Quests: {} (Lv {}-{}, SpecStats: {}) | MapOverrides: {} | BossEmblems: {} ({} rules)",
        enable ? "ON" : "OFF", owEnable ? "ON" : "OFF", qEnable ? "ON" : "OFF", qMin, qMax, qSpecStats ? "ON" : "OFF",
        mapOvCnt, embEnable ? "ON" : "OFF", embCnt);
    handler->PSendSysMessage("PersonalLoot: {} (BossOnly: {}, Solo: {}, ArmorMode: {}, SpecStats: {}) | GroupQuestDrops: {} (OW:{} Dun:{} Raid:{})",
        GlobalScalingLoot::GetPersonalLootModeLabel(pMode), pBossOnly ? "YES" : "NO", pSolo ? "YES" : "NO", pArmor, pSpec ? "ON" : "OFF",
        gqdEnable ? "ON" : "OFF", gqdOW ? "ON" : "OFF", gqdDun ? "ON" : "OFF", gqdRaid ? "ON" : "OFF");
    if (Player* self = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr)
    {
        GlobalScalingLoot::LootSpecOverride ov = GlobalScalingLoot::GetPlayerLootSpecOverride(self);
        handler->PSendSysMessage("Your LootSpec: {} (Detected active spec: {})",
            GlobalScalingLoot::GetLootSpecOverrideLabel(ov),
            GlobalScalingLoot::GetArchetypeLabel(GlobalScalingLoot::DetectPlayerArchetype(self)));
    }
    handler->PSendSysMessage("RemoveNativeEquipment -> OW: {} | Dun: {} | Raid: {} | OnlyIfBonus: {} | MinQual: {} | Protected: {} item(s)",
        remOW ? "ON" : "OFF", remDun ? "ON" : "OFF", remRaid ? "ON" : "OFF", remOnlyBonus ? "YES" : "NO",
        GetQualityLabel(remMinQual), remProtCnt);
    handler->PSendSysMessage("Overrides -> Creatures: {} ({} entries) | Chests: {} ({} entries)",
        coEnable ? "ON" : "OFF", coCnt, chEnable ? "ON" : "OFF", chCnt);
    handler->PSendSysMessage("RAM Pool Overworld BoE -> Grey: {} | White: {} | Green: {} | Blue: {} | Epic: {}",
        ow[0], ow[1], ow[2], ow[3], ow[4]);
    handler->PSendSysMessage("RAM Pool Dungeon       -> Green: {} | Blue: {} | Epic: {}", dun[2], dun[3], dun[4]);
    bool tEnable = false;
    uint8 tStartMode = 1;
    float tMult = 1.0f;
    size_t tOvCnt = 0;
    {
        std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
        tEnable    = GlobalScalingLoot::TimerEnable;
        tStartMode = GlobalScalingLoot::TimerStartModeCfg;
        tMult      = GlobalScalingLoot::TimerTimeMultiplier;
        tOvCnt     = GlobalScalingLoot::TimerMapOverrides.size();
    }
    handler->PSendSysMessage("TimedRuns: {} (StartMode: {}, TimeMult: {:.2f}x, MapOverrides: {})",
        tEnable ? "ON" : "OFF", GlobalScalingLoot::GetTimerStartModeLabel(tStartMode), tMult, tOvCnt);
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
    size_t emblemRuleCount = 0;
    Map const* map = creature->FindMap();
    uint32 mapId = map ? map->GetId() : 0;
    int32 diff = map ? static_cast<int32>(map->GetSpawnMode()) : 0;

    {
        std::shared_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);
        auto it = GlobalScalingLoot::CreatureOverrides.find(creature->GetEntry());
        if (it != GlobalScalingLoot::CreatureOverrides.end())
            overrideCount = it->second.size();

        for (auto const& er : GlobalScalingLoot::BossEmblems)
            if (er.MapId == mapId && (er.Difficulty == -1 || er.Difficulty == diff))
                ++emblemRuleCount;
    }

    handler->PSendSysMessage("--- Target Loot Scaling Status ---");
    handler->PSendSysMessage("Creature: {} (Entry: {}) | Rank: {} | Native MaxLv: {} | Live Lv: {} (Delta: {:+d})",
        creature->GetName(), creature->GetEntry(), cInfo->rank, nativeMax, liveLvl, delta);
    handler->PSendSysMessage("CreatureOverrides: {} | BossEmblem rules on Map {}: {}", overrideCount, mapId, emblemRuleCount);
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleLootSpecCommand(ChatHandler* handler, Optional<std::string> specArg)
{
    Player* player = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr;
    if (!player)
        return false;

    if (!specArg)
    {
        GlobalScalingLoot::LootSpecOverride cur = GlobalScalingLoot::GetPlayerLootSpecOverride(player);
        handler->PSendSysMessage("Current LootSpec: {} (Detected spec: {})",
            GlobalScalingLoot::GetLootSpecOverrideLabel(cur),
            GlobalScalingLoot::GetArchetypeLabel(GlobalScalingLoot::DetectPlayerArchetype(player)));
        handler->PSendSysMessage("Usage: .gsloot lootspec <auto|any|melee_str|tank_str|melee_agi|tank_agi|ranged|caster|healer>");
        return true;
    }

    std::string arg = ToLowerCopy(*specArg);
    GlobalScalingLoot::LootSpecOverride newSpec = GlobalScalingLoot::LOOTSPEC_AUTO;
    bool valid = true;

    if (arg == "auto" || arg == "reset")                          newSpec = GlobalScalingLoot::LOOTSPEC_AUTO;
    else if (arg == "any" || arg == "off" || arg == "none")       newSpec = GlobalScalingLoot::LOOTSPEC_ANY;
    else if (arg == "melee_str" || arg == "str" || arg == "dps")  newSpec = GlobalScalingLoot::LOOTSPEC_MELEE_STR;
    else if (arg == "tank_str" || arg == "tank")                  newSpec = GlobalScalingLoot::LOOTSPEC_TANK_STR;
    else if (arg == "melee_agi" || arg == "agi" || arg == "melee") newSpec = GlobalScalingLoot::LOOTSPEC_MELEE_AGI;
    else if (arg == "tank_agi" || arg == "bear")                  newSpec = GlobalScalingLoot::LOOTSPEC_TANK_AGI;
    else if (arg == "ranged" || arg == "hunter")                  newSpec = GlobalScalingLoot::LOOTSPEC_RANGED;
    else if (arg == "caster" || arg == "spell")                   newSpec = GlobalScalingLoot::LOOTSPEC_CASTER;
    else if (arg == "healer" || arg == "heal")                    newSpec = GlobalScalingLoot::LOOTSPEC_HEALER;
    else                                                          valid = false;

    if (!valid)
    {
        handler->PSendSysMessage("Unknown loot spec '{}'. Valid options: auto, any, melee_str, tank_str, melee_agi, tank_agi, ranged, caster, healer.", *specArg);
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
        if (newSpec == GlobalScalingLoot::LOOTSPEC_AUTO)
            GlobalScalingLoot::PlayerLootSpecOverrides.erase(player->GetGUID().GetRawValue());
        else
            GlobalScalingLoot::PlayerLootSpecOverrides[player->GetGUID().GetRawValue()] = newSpec;
    }

    handler->PSendSysMessage("Global Scaling Loot: LootSpec set to {}.", GlobalScalingLoot::GetLootSpecOverrideLabel(newSpec));
    GlobalScalingLoot::SendAddonSpecSync(player);
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleTimerCommand(ChatHandler* handler, Optional<std::string> actionArg)
{
    Player* player = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr;
    if (!player)
        return false;

    Map* map = player->FindMap();
    std::string action = actionArg ? ToLowerCopy(*actionArg) : "status";

    if (action == "start")
    {
        std::string reply;
        GlobalScalingLoot::TryStartInstanceTimer(map, player, true, &reply);
        if (!reply.empty())
            handler->SendSysMessage(reply.c_str());
        return true;
    }

    if (action == "stop" || action == "cancel")
    {
        std::string reply;
        GlobalScalingLoot::StopInstanceTimer(map, reply);
        handler->SendSysMessage(reply.c_str());
        return true;
    }

    if (!map || map->GetInstanceId() == 0)
    {
        handler->SendSysMessage("[Timer] You are not inside an instanced Dungeon or Raid. Usage: .gsloot timer <start|stop|status>");
        return true;
    }

    GlobalScalingLoot::InstanceTimerState st;
    bool active = false;
    {
        std::lock_guard<std::mutex> lock(GlobalScalingLoot::RuntimeMutex);
        auto it = GlobalScalingLoot::ActiveInstanceTimers.find(map->GetInstanceId());
        if (it != GlobalScalingLoot::ActiveInstanceTimers.end())
        {
            st = it->second;
            active = true;
        }
    }

    if (!active)
    {
        handler->SendSysMessage("[Timer] No active timed run in this instance. Use '.gsloot timer start' to begin.");
        return true;
    }

    uint32 elapsed = GlobalScalingLoot::ComputeTimerElapsedSec(st);
    GlobalScalingLoot::TimerMedal cur = GlobalScalingLoot::ComputeTimerMedal(elapsed, st.GoldSec, st.SilverSec, st.BronzeSec);
    handler->PSendSysMessage("--- Timed Instance Run Status ---");
    handler->PSendSysMessage("Elapsed: {} (Deaths: {}, Penalty: +{}s) | Current Tier: {}",
        FormatTimerDuration(elapsed), st.Deaths, st.PenaltySec, GlobalScalingLoot::GetMedalLabel(cur));
    handler->PSendSysMessage("Limits -> Gold: {} | Silver: {} | Bronze: {}",
        st.GoldSec > 0 ? FormatTimerDuration(st.GoldSec) : "OFF",
        st.SilverSec > 0 ? FormatTimerDuration(st.SilverSec) : "OFF",
        st.BronzeSec > 0 ? FormatTimerDuration(st.BronzeSec) : "OFF");
    handler->PSendSysMessage("Progress -> Bosses: {}/{} | Trash: {}/{}",
        st.KilledBossEntries.size(), st.RequiredBosses, st.TrashKilled, st.RequiredTrash);
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleSyncCommand(ChatHandler* handler, Optional<std::string> subArg)
{
    if (Player* player = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr)
    {
        bool targetOnly = subArg && (ToLowerCopy(*subArg) == "target");
        GlobalScalingLoot::RegisterAddonSubscriber(player, handler->getSelectedCreature(), targetOnly);
    }
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleToggleCommand(ChatHandler* handler)
{
    GlobalScalingLoot::EnsureConfigLoaded();
    bool newState = false;
    {
        std::unique_lock<std::shared_mutex> lock(GlobalScalingLoot::ConfigRWLock);
        GlobalScalingLoot::Enable = !GlobalScalingLoot::Enable;
        newState = GlobalScalingLoot::Enable;
    }
    handler->PSendSysMessage("Global Scaling Loot is now: {}", newState ? "ENABLED" : "DISABLED");
    GlobalScalingLoot::BroadcastAddonStateToAll();
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleSetCommand(ChatHandler* handler, Optional<std::string> keyArg, Optional<std::string> valArg)
{
    GlobalScalingLoot::EnsureConfigLoaded();
    if (!keyArg)
    {
        handler->PSendSysMessage("Usage: .gsloot set <key> [value]");
        handler->PSendSysMessage("Core/Cleanup: ow, owmaxilvl, owmaxitems, remow, remdun, remraid, remonlybonus, remminqual, excludemap, emblems, emblemsskip, creatureov, chestov");
        handler->PSendSysMessage("Instances: dn/dh/rn/rh + [minilvl|maxilvl|epic|bossmax], quest, questmaxlvl, questmaxilvl, questspec, questepic");
        handler->PSendSysMessage("Personal/Group: plootmode (0-2), plootow, plootdun, plootraid, plootbossonly, plootsolo, plootarmor (0-2), plootweapons, plootspec, plootnodup, plootblp, plootblpstep, plootmult, plootmax, gqd, gqdow, gqddun, gqdraid");
        handler->PSendSysMessage("Timers: timer, timerstart (0-2), timerdun, timerraid, timerreqscaled, timermult, timerbosspct, timerdeathpen, timerignorebots, timergoldepic, timerploot, timerbots, timergoldemb/gear, timersilveremb/gear, timerbronzeemb/gear");
        return true;
    }

    std::string key = ToLowerCopy(TrimCopy(*keyArg));
    std::string valStr = valArg ? TrimCopy(*valArg) : "";
    std::string valLower = ToLowerCopy(valStr);
    std::string valNumStr = valStr;
    std::replace(valNumStr.begin(), valNumStr.end(), ',', '.');

    auto parseBool = [&](bool cur, bool& out) -> bool
    {
        if (valLower.empty() || valLower == "toggle") { out = !cur; return true; }
        if (valLower == "1" || valLower == "on" || valLower == "true" || valLower == "yes") { out = true; return true; }
        if (valLower == "0" || valLower == "off" || valLower == "false" || valLower == "no") { out = false; return true; }
        return false;
    };
    auto parseUInt = [&](uint32 mn, uint32 mx, uint32& out) -> bool
    {
        if (valNumStr.empty()) return false;
        try { out = std::clamp<uint32>(static_cast<uint32>(std::stoul(valNumStr)), mn, mx); return true; } catch (...) { return false; }
    };
    auto parseFloat = [&](float mn, float mx, float& out) -> bool
    {
        if (valNumStr.empty()) return false;
        try { float v = std::stof(valNumStr); if (!std::isfinite(v)) return false; out = std::clamp(v, mn, mx); return true; } catch (...) { return false; }
    };

    Player* player = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr;
    Map* curMap = player ? player->FindMap() : nullptr;
    std::string msg;

    {
        std::unique_lock<std::shared_mutex> cfgLock(GlobalScalingLoot::ConfigRWLock);

        struct BoolOpt  { char const* Key; bool* Field; char const* Label; };
        struct UIntOpt  { char const* Key; uint32* Field; uint32 MinV; uint32 MaxV; char const* Label; };
        struct UInt8Opt { char const* Key; uint8* Field; uint32 MinV; uint32 MaxV; char const* Label; };
        struct FloatOpt { char const* Key; float* Field; float MinV; float MaxV; char const* Label; int Prec; };

        static const BoolOpt boolOpts[] = {
            { "ow",              &GlobalScalingLoot::OWEnable,                              "Overworld.Enable" },
            { "remow",           &GlobalScalingLoot::RemoveNativeEquipOverworld,            "Overworld.RemoveNativeEquipment" },
            { "remdun",          &GlobalScalingLoot::RemoveNativeEquipDungeon,              "Dungeon.RemoveNativeEquipment" },
            { "remraid",         &GlobalScalingLoot::RemoveNativeEquipRaid,                 "Raid.RemoveNativeEquipment" },
            { "remonlybonus",    &GlobalScalingLoot::RemoveNativeEquipOnlyIfBonusDropped,   "RemoveNative.OnlyIfBonusDropped" },
            { "quest",           &GlobalScalingLoot::QuestEnable,                           "Quest.Enable" },
            { "questspec",       &GlobalScalingLoot::QuestPreferSpecStats,                  "Quest.PreferSpecStats" },
            { "questepic",       &GlobalScalingLoot::QuestAllowQuality[4],                  "Quest.AllowEpic" },
            { "emblems",         &GlobalScalingLoot::BossEmblemsEnable,                     "BossEmblems.Enable" },
            { "emblemsskip",     &GlobalScalingLoot::BossEmblemsSkipIfAlreadyPresent,       "BossEmblems.SkipIfAlreadyPresent" },
            { "creatureov",      &GlobalScalingLoot::CreatureOverridesEnable,               "CreatureOverrides.Enable" },
            { "chestov",         &GlobalScalingLoot::ChestOverridesEnable,                  "ChestOverrides.Enable" },
            { "dn",              &GlobalScalingLoot::DungeonNormal.Enable,                  "Dungeon.Normal.Enable" },
            { "dnepic",          &GlobalScalingLoot::DungeonNormal.AllowEpic,               "Dungeon.Normal.AllowEpic" },
            { "dh",              &GlobalScalingLoot::DungeonHeroic.Enable,                  "Dungeon.Heroic.Enable" },
            { "dhepic",          &GlobalScalingLoot::DungeonHeroic.AllowEpic,               "Dungeon.Heroic.AllowEpic" },
            { "rn",              &GlobalScalingLoot::RaidNormal.Enable,                     "Raid.Normal.Enable" },
            { "rnepic",          &GlobalScalingLoot::RaidNormal.AllowEpic,                  "Raid.Normal.AllowEpic" },
            { "rh",              &GlobalScalingLoot::RaidHeroic.Enable,                     "Raid.Heroic.Enable" },
            { "rhepic",          &GlobalScalingLoot::RaidHeroic.AllowEpic,                  "Raid.Heroic.AllowEpic" },
            { "plootow",         &GlobalScalingLoot::PersonalLootAffectOverworld,           "PersonalLoot.AffectOverworld" },
            { "plootdun",        &GlobalScalingLoot::PersonalLootAffectDungeons,            "PersonalLoot.AffectDungeons" },
            { "plootraid",       &GlobalScalingLoot::PersonalLootAffectRaids,               "PersonalLoot.AffectRaids" },
            { "plootbossonly",   &GlobalScalingLoot::PersonalLootBossOnly,                  "PersonalLoot.BossOnly" },
            { "plootsolo",       &GlobalScalingLoot::PersonalLootAllowSolo,                 "PersonalLoot.AllowSolo" },
            { "plootweapons",    &GlobalScalingLoot::PersonalLootMatchClassWeapons,         "PersonalLoot.MatchClassWeapons" },
            { "plootspec",       &GlobalScalingLoot::PersonalLootPreferSpecStats,           "PersonalLoot.PreferSpecStats" },
            { "plootnodup",      &GlobalScalingLoot::PersonalLootAvoidDuplicates,           "PersonalLoot.AvoidEquippedDuplicates" },
            { "plootblp",        &GlobalScalingLoot::PersonalLootBadLuckProtection,         "PersonalLoot.BadLuckProtection" },
            { "plootmail",       &GlobalScalingLoot::PersonalLootSendMailIfBagFull,         "PersonalLoot.SendMailIfBagFull" },
            { "gqd",             &GlobalScalingLoot::GroupQuestDropsEnable,                 "GroupQuestDrops.Enable" },
            { "gqdow",           &GlobalScalingLoot::GroupQuestDropsAffectOverworld,        "GroupQuestDrops.AffectOverworld" },
            { "gqddun",          &GlobalScalingLoot::GroupQuestDropsAffectDungeons,         "GroupQuestDrops.AffectDungeons" },
            { "gqdraid",         &GlobalScalingLoot::GroupQuestDropsAffectRaids,            "GroupQuestDrops.AffectRaids" },
            { "timer",           &GlobalScalingLoot::TimerEnable,                           "Timer.Enable" },
            { "timerdun",        &GlobalScalingLoot::TimerAffectDungeons,                   "Timer.AffectDungeons" },
            { "timerraid",       &GlobalScalingLoot::TimerAffectRaids,                      "Timer.AffectRaids" },
            { "timerreqscaled",  &GlobalScalingLoot::TimerRequireScaledInstance,            "Timer.RequireScaledInstance" },
            { "timerchat",       &GlobalScalingLoot::TimerAnnounceChat,                     "Timer.AnnounceChat" },
            { "timerignorebots", &GlobalScalingLoot::TimerIgnoreBotDeaths,                  "Timer.IgnoreBotDeaths" },
            { "timergoldepic",   &GlobalScalingLoot::TimerGoldGuaranteeEpic,                "Timer.Reward.Gold.GuaranteeEpic" },
            { "timerploot",      &GlobalScalingLoot::TimerRewardUsePersonalLoot,            "Timer.Reward.UsePersonalLoot" },
            { "timerbots",       &GlobalScalingLoot::TimerRewardBots,                       "Timer.Reward.RewardBots" },
        };

        static const UIntOpt uintOpts[] = {
            { "owmaxilvl",       &GlobalScalingLoot::OWMaxIlvl,                             0u, 300u, "Overworld.MaxIlvl" },
            { "owmaxitems",      &GlobalScalingLoot::OWMaxItemsPerCorpse,                   0u, 8u,   "Overworld.MaxItemsPerCorpse" },
            { "remminqual",      &GlobalScalingLoot::RemoveNativeEquipMinQuality,           0u, 4u,   "RemoveNative.MinQuality" },
            { "questmaxlvl",     &GlobalScalingLoot::QuestMaxPlayerLevel,                   1u, 80u,  "Quest.MaxPlayerLevel" },
            { "questmaxilvl",    &GlobalScalingLoot::QuestMaxIlvl,                          0u, 300u, "Quest.MaxIlvl" },
            { "dnminilvl",       &GlobalScalingLoot::DungeonNormal.MinIlvl,                 0u, 300u, "Dungeon.Normal.MinIlvl" },
            { "dnmaxilvl",       &GlobalScalingLoot::DungeonNormal.MaxIlvl,                 0u, 300u, "Dungeon.Normal.MaxIlvl" },
            { "dnbossmax",       &GlobalScalingLoot::DungeonNormal.BossMaxItems,            0u, 8u,   "Dungeon.Normal.Boss.MaxItems" },
            { "dhminilvl",       &GlobalScalingLoot::DungeonHeroic.MinIlvl,                 0u, 300u, "Dungeon.Heroic.MinIlvl" },
            { "dhmaxilvl",       &GlobalScalingLoot::DungeonHeroic.MaxIlvl,                 0u, 300u, "Dungeon.Heroic.MaxIlvl" },
            { "dhbossmax",       &GlobalScalingLoot::DungeonHeroic.BossMaxItems,            0u, 8u,   "Dungeon.Heroic.Boss.MaxItems" },
            { "rnminilvl",       &GlobalScalingLoot::RaidNormal.MinIlvl,                    0u, 300u, "Raid.Normal.MinIlvl" },
            { "rnmaxilvl",       &GlobalScalingLoot::RaidNormal.MaxIlvl,                    0u, 300u, "Raid.Normal.MaxIlvl" },
            { "rnbossmax",       &GlobalScalingLoot::RaidNormal.BossMaxItems,               0u, 8u,   "Raid.Normal.Boss.MaxItems" },
            { "rhminilvl",       &GlobalScalingLoot::RaidHeroic.MinIlvl,                    0u, 300u, "Raid.Heroic.MinIlvl" },
            { "rhmaxilvl",       &GlobalScalingLoot::RaidHeroic.MaxIlvl,                    0u, 300u, "Raid.Heroic.MaxIlvl" },
            { "rhbossmax",       &GlobalScalingLoot::RaidHeroic.BossMaxItems,               0u, 8u,   "Raid.Heroic.Boss.MaxItems" },
            { "plootmax",        &GlobalScalingLoot::PersonalLootMaxItemsPerPlayer,         1u, 4u,   "PersonalLoot.MaxItemsPerPlayer" },
            { "timerbosspct",    &GlobalScalingLoot::TimerAutoBossPercent,                  1u, 100u, "Timer.AutoBossPercent" },
            { "timerdeathpen",   &GlobalScalingLoot::TimerDeathPenaltySeconds,              0u, 300u, "Timer.DeathPenaltySeconds" },
            { "timergoldemb",    &GlobalScalingLoot::TimerRewardEmblems[GlobalScalingLoot::MEDAL_GOLD],     0u, 100u, "Timer.Gold.Emblems" },
            { "timergoldgear",   &GlobalScalingLoot::TimerRewardGearRolls[GlobalScalingLoot::MEDAL_GOLD],   0u, 8u,   "Timer.Gold.GearRolls" },
            { "timersilveremb",  &GlobalScalingLoot::TimerRewardEmblems[GlobalScalingLoot::MEDAL_SILVER],   0u, 100u, "Timer.Silver.Emblems" },
            { "timersilvergear", &GlobalScalingLoot::TimerRewardGearRolls[GlobalScalingLoot::MEDAL_SILVER], 0u, 8u,   "Timer.Silver.GearRolls" },
            { "timerbronzeemb",  &GlobalScalingLoot::TimerRewardEmblems[GlobalScalingLoot::MEDAL_BRONZE],   0u, 100u, "Timer.Bronze.Emblems" },
            { "timerbronzegear", &GlobalScalingLoot::TimerRewardGearRolls[GlobalScalingLoot::MEDAL_BRONZE], 0u, 8u,   "Timer.Bronze.GearRolls" },
        };

        static const UInt8Opt uint8Opts[] = {
            { "plootmode",  &GlobalScalingLoot::PersonalLootModeCfg,         0u, 2u, "PersonalLoot.Mode" },
            { "plootarmor", &GlobalScalingLoot::PersonalLootArmorFilterMode, 0u, 2u, "PersonalLoot.ArmorFilterMode" },
            { "timerstart", &GlobalScalingLoot::TimerStartModeCfg,           0u, 2u, "Timer.StartMode" },
        };

        static const FloatOpt floatOpts[] = {
            { "plootmult",    &GlobalScalingLoot::PersonalLootChanceMultiplier, 0.05f, 10.0f, "PersonalLoot.ChanceMultiplier", 2 },
            { "plootblpstep", &GlobalScalingLoot::PersonalLootBadLuckBonusPct,  1.0f,  50.0f, "PersonalLoot.BadLuckBonusPct",  0 },
            { "timermult",    &GlobalScalingLoot::TimerTimeMultiplier,          0.10f, 10.0f, "Timer.TimeMultiplier",          2 },
        };

        bool handled = false;
        for (auto const& o : boolOpts)
        {
            if (key == o.Key)
            {
                bool b = false;
                if (!parseBool(*o.Field, b)) { handler->PSendSysMessage("Expected on/off/toggle."); return false; }
                *o.Field = b;
                msg = std::string(o.Label) + " is now " + (b ? "ON" : "OFF");
                handled = true; break;
            }
        }
        if (!handled)
        {
            for (auto const& o : uintOpts)
            {
                if (key == o.Key)
                {
                    uint32 v = *o.Field;
                    if (!parseUInt(o.MinV, o.MaxV, v)) { handler->PSendSysMessage("Invalid value (expected {}-{}).", o.MinV, o.MaxV); return false; }
                    *o.Field = v;
                    msg = std::string(o.Label) + " set to " + std::to_string(v);
                    handled = true; break;
                }
            }
        }
        if (!handled)
        {
            for (auto const& o : uint8Opts)
            {
                if (key == o.Key)
                {
                    uint32 v = *o.Field;
                    if (!parseUInt(o.MinV, o.MaxV, v)) { handler->PSendSysMessage("Invalid value (expected {}-{}).", o.MinV, o.MaxV); return false; }
                    *o.Field = static_cast<uint8>(v);
                    msg = std::string(o.Label) + " set to " + std::to_string(v);
                    handled = true; break;
                }
            }
        }
        if (!handled)
        {
            for (auto const& o : floatOpts)
            {
                if (key == o.Key)
                {
                    float v = *o.Field;
                    if (!parseFloat(o.MinV, o.MaxV, v)) { handler->PSendSysMessage("Invalid value (expected {:.2f}-{:.2f}).", o.MinV, o.MaxV); return false; }
                    *o.Field = v;
                    std::ostringstream oss; oss << std::fixed << std::setprecision(o.Prec) << o.Label << " set to " << v;
                    msg = oss.str(); handled = true; break;
                }
            }
        }
        if (!handled && key == "excludemap")
        {
            uint32 mId = 0u;
            if (!valNumStr.empty()) { if (!parseUInt(0u, 99999u, mId)) return false; }
            else if (curMap) mId = curMap->GetId();
            else return false;
            bool nowExcl = false;
            if (GlobalScalingLoot::ExcludedMaps.count(mId) > 0) GlobalScalingLoot::ExcludedMaps.erase(mId);
            else { GlobalScalingLoot::ExcludedMaps.insert(mId); nowExcl = true; }
            msg = "Map " + std::to_string(mId) + (nowExcl ? " excluded from Scaled Loot" : " re-enabled for Scaled Loot");
            handled = true;
        }
        if (!handled)
        {
            handler->PSendSysMessage("Unknown setting '{}'. Run '.gsloot set' to list all keys.", key);
            return false;
        }
    }

    handler->PSendSysMessage("Global Scaling Loot: {}", msg);
    GlobalScalingLoot::BroadcastAddonStateToAll();
    if (player)
        if (Creature* sel = handler->getSelectedCreature())
            if (GlobalScalingLoot::IsAddonSubscriber(player))
                GlobalScalingLoot::SendAddonTargetSync(player, sel);
    return true;
}

bool GlobalScalingLoot_CommandScript::HandlePresetCommand(ChatHandler* handler, Optional<std::string> presetArg)
{
    GlobalScalingLoot::EnsureConfigLoaded();
    if (!presetArg)
    {
        handler->PSendSysMessage("Usage: .gsloot preset <classic_shared|solo_personal|group_personal|click_personal|speedrun_timer|clean_upgrade>");
        return true;
    }

    std::string p = ToLowerCopy(TrimCopy(*presetArg));
    std::string lbl;
    {
        std::unique_lock<std::shared_mutex> lock(GlobalScalingLoot::ConfigRWLock);
        GlobalScalingLoot::Enable = true;
        if (p == "classic_shared" || p == "classic")
        {
            GlobalScalingLoot::PersonalLootModeCfg = GlobalScalingLoot::PLOOT_DISABLED;
            GlobalScalingLoot::RemoveNativeEquipOverworld = false;
            GlobalScalingLoot::RemoveNativeEquipDungeon = false;
            GlobalScalingLoot::RemoveNativeEquipRaid = false;
            GlobalScalingLoot::GroupQuestDropsEnable = false;
            lbl = "Classic Shared Corpse Loot (Native Rolls + Additive Scaled Drops)";
        }
        else if (p == "solo_personal" || p == "solo")
        {
            GlobalScalingLoot::PersonalLootModeCfg = GlobalScalingLoot::PLOOT_ON_KILL;
            GlobalScalingLoot::PersonalLootAffectOverworld = true;
            GlobalScalingLoot::PersonalLootAffectDungeons = true;
            GlobalScalingLoot::PersonalLootAffectRaids = true;
            GlobalScalingLoot::PersonalLootBossOnly = false;
            GlobalScalingLoot::PersonalLootAllowSolo = true;
            GlobalScalingLoot::PersonalLootPreferSpecStats = true;
            GlobalScalingLoot::PersonalLootAvoidDuplicates = true;
            GlobalScalingLoot::PersonalLootBadLuckProtection = true;
            GlobalScalingLoot::RemoveNativeEquipOverworld = true;
            GlobalScalingLoot::RemoveNativeEquipDungeon = true;
            GlobalScalingLoot::RemoveNativeEquipRaid = true;
            GlobalScalingLoot::RemoveNativeEquipOnlyIfBonusDropped = true;
            lbl = "Solo Personal Loot (On Kill, All Environments, Smart Spec + Bad-Luck Protection)";
        }
        else if (p == "group_personal" || p == "group")
        {
            GlobalScalingLoot::PersonalLootModeCfg = GlobalScalingLoot::PLOOT_ON_KILL;
            GlobalScalingLoot::PersonalLootAffectOverworld = false;
            GlobalScalingLoot::PersonalLootAffectDungeons = true;
            GlobalScalingLoot::PersonalLootAffectRaids = true;
            GlobalScalingLoot::PersonalLootBossOnly = true;
            GlobalScalingLoot::PersonalLootAllowSolo = true;
            GlobalScalingLoot::PersonalLootPreferSpecStats = true;
            GlobalScalingLoot::PersonalLootAvoidDuplicates = true;
            GlobalScalingLoot::PersonalLootBadLuckProtection = true;
            GlobalScalingLoot::GroupQuestDropsEnable = true;
            GlobalScalingLoot::BossEmblemsEnable = true;
            lbl = "Group / Bots Personal Boss Loot (On Kill + Shared Quest Drops + Bad-Luck Protection)";
        }
        else if (p == "click_personal" || p == "click")
        {
            GlobalScalingLoot::PersonalLootModeCfg = GlobalScalingLoot::PLOOT_ON_CLICK;
            GlobalScalingLoot::PersonalLootAffectDungeons = true;
            GlobalScalingLoot::PersonalLootAffectRaids = true;
            GlobalScalingLoot::PersonalLootBossOnly = true;
            GlobalScalingLoot::PersonalLootAllowSolo = true;
            GlobalScalingLoot::PersonalLootAvoidDuplicates = true;
            GlobalScalingLoot::PersonalLootBadLuckProtection = true;
            GlobalScalingLoot::GroupQuestDropsEnable = true;
            lbl = "Corpse-Click Personal Loot (Rolls Individually When Clicking Boss Corpse)";
        }
        else if (p == "speedrun_timer" || p == "timer")
        {
            GlobalScalingLoot::TimerEnable = true;
            GlobalScalingLoot::TimerStartModeCfg = GlobalScalingLoot::TIMER_START_FIRST_COMBAT;
            GlobalScalingLoot::TimerAffectDungeons = true;
            GlobalScalingLoot::TimerAffectRaids = true;
            GlobalScalingLoot::TimerGoldGuaranteeEpic = true;
            GlobalScalingLoot::TimerRewardUsePersonalLoot = true;
            GlobalScalingLoot::BossEmblemsEnable = true;
            lbl = "Timed Speedrun Mode (Auto First Combat + Gold Guaranteed Epic + Emblems)";
        }
        else if (p == "clean_upgrade" || p == "clean")
        {
            GlobalScalingLoot::RemoveNativeEquipOverworld = true;
            GlobalScalingLoot::RemoveNativeEquipDungeon = true;
            GlobalScalingLoot::RemoveNativeEquipRaid = true;
            GlobalScalingLoot::RemoveNativeEquipOnlyIfBonusDropped = false;
            GlobalScalingLoot::RemoveNativeEquipMinQuality = 2u;
            lbl = "Clean Upgrade Mode (Strips Native Green+ Low-Level Gear, Keeps Fun Grey/White)";
        }
        else
        {
            handler->PSendSysMessage("Unknown preset '{}'. Use: classic_shared, solo_personal, group_personal, click_personal, speedrun_timer, clean_upgrade.", p);
            return false;
        }
    }

    handler->PSendSysMessage("Global Scaling Loot Preset Applied -> {}", lbl);
    GlobalScalingLoot::BroadcastAddonStateToAll();
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleEmblemCommand(ChatHandler* handler, Optional<std::string> itemOrClearArg, Optional<uint32> countArg)
{
    GlobalScalingLoot::EnsureConfigLoaded();
    Player* player = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr;
    Map* map = player ? player->FindMap() : nullptr;
    if (!map) return false;
    uint32 mapId = map->GetId();

    std::string raw = itemOrClearArg ? ToLowerCopy(TrimCopy(*itemOrClearArg)) : "";
    if (raw.empty() || raw == "clear" || raw == "0" || raw == "none")
    {
        std::unique_lock<std::shared_mutex> lock(GlobalScalingLoot::ConfigRWLock);
        auto& vec = GlobalScalingLoot::BossEmblems;
        vec.erase(std::remove_if(vec.begin(), vec.end(), [mapId](GlobalScalingLoot::BossEmblemRule const& r) { return r.MapId == mapId; }), vec.end());
        handler->PSendSysMessage("Global Scaling Loot: Cleared Boss Emblem rules for Map {}.", mapId);
    }
    else
    {
        uint32 rawId = 0u;
        try { rawId = static_cast<uint32>(std::stoul(raw)); } catch (...) { handler->PSendSysMessage("Invalid Emblem/Currency ID '{}'.", raw); return false; }
        uint32 itemId = ResolveEmblemItemId(rawId);
        uint32 cnt = countArg ? std::clamp<uint32>(*countArg, 1u, 100u) : 1u;
        {
            std::unique_lock<std::shared_mutex> lock(GlobalScalingLoot::ConfigRWLock);
            GlobalScalingLoot::BossEmblemsEnable = true;
            auto& vec = GlobalScalingLoot::BossEmblems;
            vec.erase(std::remove_if(vec.begin(), vec.end(), [mapId](GlobalScalingLoot::BossEmblemRule const& r) { return r.MapId == mapId; }), vec.end());
            vec.push_back({ mapId, itemId, cnt, 0u, -1 });
        }
        handler->PSendSysMessage("Global Scaling Loot: Map {} Boss Emblem set to {}x Item {}.", mapId, cnt, itemId);
    }

    GlobalScalingLoot::BroadcastAddonStateToAll();
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleMapOverrideCommand(ChatHandler* handler, Optional<std::string> minIlvlOrClearArg, Optional<uint32> maxIlvlArg, Optional<uint32> poolArg, Optional<uint32> maxItemsArg)
{
    GlobalScalingLoot::EnsureConfigLoaded();
    Player* player = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr;
    Map* map = player ? player->FindMap() : nullptr;
    if (!map) return false;
    uint32 mapId = map->GetId();

    std::string raw = minIlvlOrClearArg ? ToLowerCopy(TrimCopy(*minIlvlOrClearArg)) : "";
    if (raw.empty() || raw == "clear" || raw == "reset")
    {
        std::unique_lock<std::shared_mutex> lock(GlobalScalingLoot::ConfigRWLock);
        auto& vec = GlobalScalingLoot::MapOverrides;
        vec.erase(std::remove_if(vec.begin(), vec.end(), [mapId](GlobalScalingLoot::MapOverrideRule const& r) { return r.MapId == mapId; }), vec.end());
        handler->PSendSysMessage("Global Scaling Loot: Cleared Map iLvl override for Map {}.", mapId);
    }
    else
    {
        uint32 mn = 0u;
        try { mn = std::min<uint32>(static_cast<uint32>(std::stoul(raw)), 300u); } catch (...) { handler->PSendSysMessage("Invalid MinIlvl '{}'.", raw); return false; }
        uint32 mx = maxIlvlArg ? std::clamp<uint32>(*maxIlvlArg, mn, 300u) : std::max<uint32>(mn, 226u);
        uint8 pool = poolArg ? static_cast<uint8>(std::min<uint32>(*poolArg, GlobalScalingLoot::POOL_ALL)) : GlobalScalingLoot::POOL_RAID;
        uint32 maxIt = maxItemsArg ? std::clamp<uint32>(*maxItemsArg, 1u, 8u) : 2u;
        {
            std::unique_lock<std::shared_mutex> lock(GlobalScalingLoot::ConfigRWLock);
            auto& vec = GlobalScalingLoot::MapOverrides;
            vec.erase(std::remove_if(vec.begin(), vec.end(), [mapId](GlobalScalingLoot::MapOverrideRule const& r) { return r.MapId == mapId; }), vec.end());
            vec.push_back({ mapId, -1, mn, mx, pool, maxIt });
        }
        handler->PSendSysMessage("Global Scaling Loot: Map {} Boss iLvl override set to {}-{} (Pool {}, MaxItems {}).", mapId, mn, mx, pool, maxIt);
    }

    GlobalScalingLoot::BroadcastAddonStateToAll();
    return true;
}

bool GlobalScalingLoot_CommandScript::HandleTargetExcludeCommand(ChatHandler* handler, Optional<std::string> stateArg)
{
    GlobalScalingLoot::EnsureConfigLoaded();
    Creature* creature = handler->getSelectedCreature();
    if (!creature) { handler->PSendSysMessage("Select a creature first."); return false; }
    uint32 entry = creature->GetEntry();
    bool newState = false;
    {
        std::unique_lock<std::shared_mutex> lock(GlobalScalingLoot::ConfigRWLock);
        bool cur = (GlobalScalingLoot::ExcludedCreatures.count(entry) > 0);
        newState = stateArg ? (ToLowerCopy(TrimCopy(*stateArg)) == "1" || ToLowerCopy(TrimCopy(*stateArg)) == "on") : !cur;
        if (newState) GlobalScalingLoot::ExcludedCreatures.insert(entry);
        else GlobalScalingLoot::ExcludedCreatures.erase(entry);
    }
    handler->PSendSysMessage("Global Scaling Loot: Entry {} is now {} Scaled Loot.", entry, newState ? "EXCLUDED from" : "INCLUDED in");
    if (Player* p = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr)
        if (GlobalScalingLoot::IsAddonSubscriber(p))
            GlobalScalingLoot::SendAddonTargetSync(p, creature);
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
        if (q == "grey" || q == "poor" || q == "0")           quality = ITEM_QUALITY_POOR;
        else if (q == "white" || q == "common" || q == "1")   quality = ITEM_QUALITY_NORMAL;
        else if (q == "green" || q == "uncommon" || q == "2") quality = ITEM_QUALITY_UNCOMMON;
        else if (q == "blue" || q == "rare" || q == "3")      quality = ITEM_QUALITY_RARE;
        else if (q == "epic" || q == "purple" || q == "4")    quality = ITEM_QUALITY_EPIC;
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
