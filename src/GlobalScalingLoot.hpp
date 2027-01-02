/*
 * Copyright (C) 2016-2026 AzerothCore <http://www.azerothcore.org/>
 * Licensed under the AGPL v3 license.
 */

#ifndef MOD_GLOBAL_SCALING_LOOT_HPP
#define MOD_GLOBAL_SCALING_LOOT_HPP

#include "ScriptMgr.h"
#include "Player.h"
#include "Creature.h"
#include "GameObject.h"
#include "Chat.h"
#include "ChatCommand.h"
#include "LootMgr.h"
#include "QuestDef.h"
#include "Item.h"
#include "Config.h"
#include <string>

class GlobalScalingLoot_WorldScript : public WorldScript
{
public:
    GlobalScalingLoot_WorldScript();

    void OnBeforeConfigLoad(bool reload) override;
    void OnAfterConfigLoad(bool reload) override;
    void OnStartup() override;
    void OnUpdate(uint32 diff) override;
};

class GlobalScalingLoot_CreatureScript : public AllCreatureScript
{
public:
    GlobalScalingLoot_CreatureScript();

    void OnCreatureRemoveWorld(Creature* creature) override;
};

class GlobalScalingLoot_UnitScript : public UnitScript
{
public:
    GlobalScalingLoot_UnitScript();

    void OnUnitEnterCombat(Unit* unit, Unit* attacker) override;
};

class GlobalScalingLoot_PlayerScript : public PlayerScript
{
public:
    GlobalScalingLoot_PlayerScript();

    void OnPlayerMapChanged(Player* player) override;
    void OnPlayerKilledByCreature(Creature* killer, Player* killed) override;
    void OnPlayerCreatureKillCredit(Player* player, Creature* killed) override;
    void OnPlayerBeforeFillQuestLootItem(Player* player, LootItem& item) override;
    void OnPlayerBeforeSendLoot(Player* player, ObjectGuid lootGuid, Loot* loot) override;
    void OnPlayerQuestRewardItem(Player* player, Item* item, uint32 count) override;
    void OnPlayerCompleteQuest(Player* player, Quest const* quest) override;
    void OnPlayerLogout(Player* player) override;
};

class GlobalScalingLoot_CommandScript : public CommandScript
{
public:
    GlobalScalingLoot_CommandScript();

    Acore::ChatCommands::ChatCommandTable GetCommands() const override;

    static bool HandleInfoCommand(ChatHandler* handler);
    static bool HandleStatusCommand(ChatHandler* handler);
    static bool HandleLootSpecCommand(ChatHandler* handler, Optional<std::string> specArg);
    static bool HandleTimerCommand(ChatHandler* handler, Optional<std::string> actionArg);
    static bool HandleSyncCommand(ChatHandler* handler, Optional<std::string> subArg);
    static bool HandleToggleCommand(ChatHandler* handler);
    static bool HandleSetCommand(ChatHandler* handler, Optional<std::string> keyArg, Optional<std::string> valArg);
    static bool HandlePresetCommand(ChatHandler* handler, Optional<std::string> presetArg);
    static bool HandleEmblemCommand(ChatHandler* handler, Optional<std::string> itemOrClearArg, Optional<uint32> countArg);
    static bool HandleMapOverrideCommand(ChatHandler* handler, Optional<std::string> minIlvlOrClearArg, Optional<uint32> maxIlvlArg, Optional<uint32> poolArg, Optional<uint32> maxItemsArg);
    static bool HandleTargetExcludeCommand(ChatHandler* handler, Optional<std::string> stateArg);
    static bool HandleTestCommand(ChatHandler* handler, uint32 level, Optional<std::string> poolArg, Optional<std::string> qualityArg);
    static bool HandleRebuildCommand(ChatHandler* handler);
};

#endif // MOD_GLOBAL_SCALING_LOOT_HPP
