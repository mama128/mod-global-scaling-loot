# Changelog

All notable changes to `mod-global-scaling-loot` are documented in this file.

## [v2.1.0] - 2027-01-02 — Bad-Luck Protection, Anti-Duplicate Personal Loot, Full Live RAM Tuning & 7-Tab `GlobalScalingLootUI`

### Added
- **Smart Personal Loot Safeguards (`GlobalScalingLoot.PersonalLoot.*`):**
  - **`AvoidEquippedDuplicates = 1`:** Prioritizes items the player does not already wear or carry whenever other valid candidates exist in the pool (cleanly falling back only if the player already owns the entire bracket).
  - **`BadLuckProtection = 1` & `BadLuckBonusPct = 10.0`:** Each missed Boss Personal Loot roll accumulates `+BadLuckBonusPct%` (capped at `+60%`) in server RAM toward the player's next boss roll, resetting to `0%` once an item drops. Live bonus percentage is synced to `GlobalScalingLootUI` and displayed in the Overview, Personal Loot tab, and Minimap tooltip.
- **Boss Emblem Loot Toasts (`EMBLEM`):** `GrantCurrencyToEligiblePlayers` now pushes `LOOT|EMBLEM` notifications to subscribed `GlobalScalingLootUI` clients so boss emblem drops appear as clickable toasts and inside the filterable Loot Log.
- **Complete Live RAM Admin Command Suite (`.gsloot`):**
  - `.gsloot toggle` — toggles `GlobalScalingLoot.Enable` live in RAM.
  - `.gsloot set <key> [value]` — flat-table (MSVC `C1061`-proof) live RAM configuration for 70+ keys covering Overworld drops, Dungeon/Raid Normal & Heroic tiers (`MinIlvl`, `MaxIlvl`, `AllowEpic`, `BossMaxItems`), native equipment cleanup, Quest Gear, Boss Emblems, Personal Loot, Bad-Luck Protection, Shared Group Quest Drops, `excludemap`, and Timed Instance Runs.
  - `.gsloot preset <name>` — 6 one-click RAM presets (`classic_shared`, `solo_personal`, `group_personal`, `click_personal`, `speedrun_timer`, `clean_upgrade`).
  - `.gsloot emblem <ItemOrCurrencyId|clear> [count]` — sets or clears Boss Emblem rules for your current map live in RAM.
  - `.gsloot mapoverride <minIlvl|clear> [maxIlvl] [pool] [maxItems]` — sets or clears per-map Boss iLvl overrides for your current map live in RAM.
  - `.gsloot target exclude [on|off]` & `.gsloot sync target` — live Target Loot Inspector (`TGT` packet) and per-entry exclusion toggle.
- **Overhauled 7-Tab `GlobalScalingLootUI` v2.1.0 (`540 × 560` — Zero Contractions, Zero Overflow):**
  - **`Overview`:** Active zone rules card with Emblem icon & Bad-Luck Protection readout, 6 one-click **Loot Presets**, full 3×3 **`LootSpec`** selector, and quick module actions (`Module ON/OFF`, `Exclude This Map`, `Rebuild RAM Pools`, `Restore .conf Defaults`).
  - **`Drops` (`/gsl drops`):** Alternating shaded table for all 4 Dungeon/Raid difficulties, Overworld & Quest Gear settings, native equipment cleanup controls, and a live **Current Map Boss Emblem & iLvl Override** editor with 7 emblem buttons (`Badge TBC`, `Heroism`, `Valor`, `Conquest`, `Triumph`, `Frost`, `Clear`).
  - **`Personal` (`/gsl personal`):** Delivery mode selector (`Disabled` / `Instant On Kill` / `On Corpse Click`), armor/weapon/spec/duplicate filters, **Bad-Luck Protection** controls, and **Shared Group Quest Drops** toggles.
  - **`Timers` (`/gsl timer`):** Live Run controls (`Start`, `Stop`, `Status`, `Show / Hide HUD`) plus full RAM configuration for start mode, time multiplier, death penalty, and Gold/Silver/Bronze medal rewards.
  - **`Target` (`/gsl target`):** Real-time Target Loot Inspector (eligibility, level delta, active pool, iLvl range, exact Uncommon/Rare/Epic chances, boss emblem rule, donor overrides) + `Exclude Creature` + GM Roll Simulator (`.gsloot test` / `rebuild`).
  - **`Loot Log` (`/gsl log`):** Expanded 14-row clickable log with 5 source filters (`All Drops`, `Personal Loot`, `Scaled Quests`, `Boss Emblems`, `Timed Runs`).
  - **`Options` (`/gsl options`):** Added `Auto-inspect targeted creatures` toggle and synchronized `Interface → AddOns` panel.

### Fixed & Improved
- **Portable SFINAE Playerbot Detection (`IsBotSessionSafe`):** Upgraded `IsLikelyBotPlayer()` to detect `IsHeadless()` / `IsBot()` across all AzerothCore / `mod-playerbots` forks and ensured automatic `BroadcastAddonStateToAll()` on `.reload config` and live admin edits.

---

## [v2.0.0] - 2026-12-30

### Added
- **Optional Timed Instance Runs (`GlobalScalingLoot.Timer.*`, Disabled by Default):**
  - **All 3 Start Modes (`Timer.StartMode`):** `0` = Manual (`.gsloot timer start`), `1` = Auto-start on first player/bot combat in a fresh instance (ignores NPC-vs-NPC combat), `2` = Auto-start on instance entry (`OnPlayerMapChanged`).
  - **All 3 Completion Validation Methods (Combinable):** Auto-detected unique boss counts per Dungeon/Raid map built in RAM at startup (`AutoBossPercent`), optional global/per-map trash kill quotas (`MinTrashKillsDungeon` / `MinTrashKillsRaid`), and full per-map overrides (`Timer.MapOverrides`: `"MapId Difficulty GoldMin SilverMin BronzeMin MinBosses FinalBossEntry MinTrashKills"`).
  - **Gold / Silver / Bronze Medal System & Difficulty Scaling:** Independent default times per difficulty (`Dungeon.Normal`, `Dungeon.Heroic`, `Raid.Normal`, `Raid.Heroic`), global `Timer.TimeMultiplier`, and optional read-only scaling link to `mod_global_scaling.conf` (`GlobalScalingMultKey` + `GlobalScalingMultWeight`). Entries in `Timer.MapOverrides` completely override default times and ignore multipliers.
  - **All 3 Visual Tracking Methods (Independently Toggleable):** Chat milestone announcements (`AnnounceChat`), optional in-game countdown buff icon (`ShowBuffIcon` + `BuffSpellId`, auto-restored on resurrection), and silent `CHAT_MSG_ADDON` sync (`AddonSync`, prefix `GSL`) strictly for subscribed human players (zero packets sent to Playerbots).
  - **Playerbot-Safe Death Penalties & Spec-Aware Medal Rewards:** Optional `DeathPenaltySeconds` with `IgnoreBotDeaths = 1`, `RewardBots = 0/1`, per-medal bonus emblems (`BossEmblems.List` or `FallbackEmblemItemId`), and bonus gear rolls (`Gold.GuaranteeEpic = 1`, `UsePersonalLoot = 1`) that fully honor each player's active spec or `.gsloot lootspec` override (e.g., Tank farming Healer gear).
- **Companion WoW 3.3.5a Lua Client Addon (`addons/GlobalScalingLootUI/`):**
  - Movable **Timed Instance Run HUD** with smooth Gold/Silver/Bronze countdown bar, boss/trash progress, death counter, end-of-run medal summary, and direct Start/Stop/Status buttons.
  - **1-Click Character-Persistent `LootSpec` Selector** (Minimap right-click menu + `/gsl` Overview tab) saved in `GlobalScalingLootUICharDB` and auto-restored on login and Dual Spec switches.
  - **Live Zone / Instance Rules Panel & Entry Banner** showing active loot mode, effective `iLvl` range (including `MapOverrides`), Epic status, and configured Boss Emblem icon/name.
  - **Clickable Bonus Loot Toasts & Session Loot Log** for Personal Loot, Scaled Quest rewards, and Timed Run rewards (tooltip hover, `Shift+Click` chat link, `Right-Click` dismiss, 40-item history).
  - **Creature Tooltip Integration, Blizzard `Interface → AddOns` Options Panel, & GM Tools Tab** (`.gsloot status`, `.gsloot info`, `.gsloot test`, `.gsloot rebuild`, and `/gsl demo` preview mode).
- **New Commands:** Added `.gsloot timer [start|stop|status]` and `.gsloot sync` (plus client slash commands `/gsl` and `/gsloot`).

### Changed
- **Enhanced `.gsloot info`:** Now displays active `TimedRuns` status, `StartMode`, `TimeMultiplier`, and `Timer.MapOverrides` rule count.
- **Live `LootSpec` Sync:** `.gsloot lootspec` immediately pushes updated spec info to subscribed `GlobalScalingLootUI` clients.

## [v1.1.0] - 2026-12-26

### Added
- **Optional Personal Loot System (`GlobalScalingLoot.PersonalLoot.*`, Disabled by Default):**
  - Added 3 configurable modes via `PersonalLoot.Mode`: `0` = Disabled (classic shared corpse loot with Group/Raid rolls), `1` = Instant on Kill (bags/mail delivery), and `2` = On Corpse Click (triggers once per eligible player when opening the corpse, holding the corpse lootable via a temporary `unlootedCount` hold until all eligible group members claim or a **120-second safety timeout** expires so AFK players never block Skinning, Mining, Herbalism, and Engineering salvaging, while preventing non-participants or re-clicks from rolling).
  - Strictly targets standard corpse loot (`LOOT_CORPSE`) and never interferes with **Skinning, Mining, Herbalism, and Engineering salvaging** (`LOOT_SKINNING`) or **Pickpocketing** (`LOOT_PICKPOCKETING`).
  - Independent environment toggles (`AffectOverworld`, `AffectDungeons`, `AffectRaids`), `BossOnly` (default `1`), `AllowSolo` (default `0`), `ChanceMultiplier`, `MaxItemsPerPlayer`, and `SendMailIfBagFull`.
  - Added WotLK-friendly class/gear filters: `ArmorFilterMode` (`0` = none, `1` = all armor types wearable by the player's class to preserve cross-armor BiS, `2` = primary armor type only), `MatchClassWeapons` (class weapons, shields, caster off-hands, and relics), `PreferSpecStats` (fixed stats, On-Equip/On-Use spells, and spec-matched random enchants), and automatic Unique item (`MaxCount`) protection.
  - Leaves all native Blizzard drops (gold, quest items, mounts, recipes, crafting reagents) and `CreatureOverrides` completely untouched.
- **In-Game Loot Specialization Selector (`.gsloot lootspec`):**
  - Players can view or override their target loot archetype anytime in-game (`auto`, `any`, `melee_str`, `tank_str`, `melee_agi`, `tank_agi`, `ranged`, `caster`, `healer`), seamlessly supporting off-spec farming and hybrid builds across both **Personal Loot** and **Scaled Quest Rewards**.
- **Optional Shared Group Quest Drops (`GlobalScalingLoot.GroupQuestDrops.*`, Disabled by Default):**
  - Uses `OnPlayerBeforeFillQuestLootItem` to make legacy non-personal collection quest drops (`needs_quest` items without `ITEM_FLAG_MULTI_DROP`) lootable by every eligible group member with the quest.
  - Configurable per environment (`AffectOverworld`, `AffectDungeons`, `AffectRaids = 0` by default) and per-item exclusion list (`GroupQuestDrops.ExcludedItems`).
  - Strict safeguards automatically skip solo players, `follow_loot_rules` drops, quest-starter drops (`StartQuest > 0`, e.g., Boss Heads), Legendaries, Battlegrounds/Arenas, and `ExcludedMaps`.
- **Native Equipment Cleanup Protection (`RemoveNativeEquipment`):**
  - Added `GlobalScalingLoot.RemoveNativeEquipment.ProtectedItems` whitelist so specific native Item IDs (e.g., fun white/grey weapons, hats, or cosmetic/transmog items) are never removed when native equipment cleanup is enabled.
  - Added `GlobalScalingLoot.RemoveNativeEquipment.MinQuality` threshold (`0`–`4`) to optionally preserve low-quality white/grey items while stripping outdated Green/Blue/Epic gear.

### Changed
- **Enhanced `.gsloot info`:** Now displays active `PersonalLoot` settings, `GroupQuestDrops` status, `RemoveNativeEquipment` `MinQuality` & protected item count, and the player's current `LootSpec` override alongside their auto-detected spec.
- **Improved Spec Scoring:** Added slot-specific role filtering for Shields (avoided on melee/ranged DPS specs) and caster Holdables (avoided on physical specs), and wired `.gsloot lootspec` into `FindMatchingQuestItem` and `RollSpecMatchedRandomProperty`.

## [v1.0.0] - 2026-12-26

### Added
- **Standalone Companion Architecture:**
  - Built as an independent companion module for `mod-global-scaling` with zero C++ compile-time dependencies, zero SQL writes, and zero client patches.
  - Auto-discovered by AzerothCore CMake without requiring a local `CMakeLists.txt`; compatible with modern AzerothCore `creature.id` schemas.
  - Optionally reads live `mod-global-scaling` settings (`GlobalScaling.Enable`, `BaseLevel`, `FollowPlayer.Enable`, `ExcludedMaps`, `ForceBossCreatures`) via `sConfigMgr`.
- **In-Memory RAM Equipment Pools (`OnStartup`):**
  - Read-only expansion of `creature_loot_template`, `gameobject_loot_template`, and `reference_loot_template` (with signed `Reference` / `Data1` handling) into three indexed RAM pools: **Overworld BoE** (Maps `0, 1, 530, 571`, strictly excluding World Bosses `rank == 3`), **Dungeon**, and **Raid** (including dungeon/raid boss caches).
  - Automatic Vanilla / TBC / WotLK world-drop `ItemLevel` curve (capped at `iLvl 200` by default in Overworld) to prevent Ulduar/ToC/ICC raid BoE leaks on open-world mobs.
  - Configurable global filters (`AllowLegendaries`, `AllowPvPItems`, `AllowReputationItems`, `AllowProfessionItems`) and exclusion lists (`ExcludedMaps`, `ExcludedCreatures`, `ExcludedItems`), plus automatic `RandomProperty` / `RandomSuffix` enchantment rolling.
- **Dynamic Overworld, Dungeon & Raid Scaling + Native Group/Raid Rolls:**
  - Automatic scaled-level detection (`LiveLevel - NativeMaxLevel >= MinLevelDelta`) with dynamic `[ScaledLevel - LevelRange .. ScaledLevel]` bracket rolling and graceful downward fallback if a strict level window is empty.
  - Thread-safe post-kill map-thread processing (`OnPlayerCreatureKillCredit` 1 ms event with `OnPlayerBeforeSendLoot` fallback) so injected scaled items participate seamlessly in AzerothCore's native **Group Loot**, **Need Before Greed**, **Master Loot**, **2-hour BoP group trade window**, and `mod-playerbots`.
  - Independent per-difficulty anti-farm configuration blocks (**Overworld** per-rank Normal/Elite/Rare/RareElite/Boss, **Dungeon Normal**, **Dungeon Heroic**, **Raid Normal**, and **Raid Heroic**) with `PoolMode`, `MinLevel`/`MaxLevel`, `MinIlvl`/`MaxIlvl`, and `AllowEpic` controls.
  - Per-map boss tier overrides (`GlobalScalingLoot.Instance.MapOverrides`) to define custom `ItemLevel` progression ladders across scaled Vanilla and TBC raids.
  - Per-corpse anti-duplication tracking (`ScheduledCreatures` / `ProcessedCreatures`) so closing and reopening a corpse never re-rolls bonus loot.
- **Optional Native Low-Level Equipment Cleanup (`RemoveNativeEquipment`):**
  - Independent toggles for Overworld, Dungeons, and Raids (`GlobalScalingLoot.{Overworld|Dungeon|Raid}.RemoveNativeEquipment`) plus `RemoveNativeEquipment.OnlyIfBonusDropped`.
  - Strips outdated native Weapons and Armor from scaled creatures prior to group roll creation while strictly preserving quest items, legendaries, mounts, recipes, crafting reagents, junk, emblems, and money.
- **Boss Emblems & Badges per Instance / Raid (`BossEmblems.List`):**
  - Supports both AzerothCore **Item IDs** and Wowhead **Currency IDs**: Badge of Justice (`29434`/`42`), Emblem of Heroism (`40752`/`101`), Emblem of Valor (`40753`/`102`), Emblem of Conquest (`45624`/`221`), Emblem of Triumph (`47241`/`301`), and Emblem of Frost (`49426`/`341`).
  - Automatic boss level thresholds (`>= Lv 72` for TBC Badges, `>= Lv 82` for WotLK Emblems, overridable per rule) and optional difficulty filtering.
  - Anti-duplicate safeguard (`SkipIfAlreadyPresent = 1`) preventing double emblem drops when a boss already drops an emblem natively or via `CreatureOverrides`.
  - Awarded directly to every eligible group/raid member's Currency tab (with automatic in-game mail fallback if bags are full).
- **Spec-Aware Scaled Quest Equipment Rewards:**
  - Captures exact chosen (`RewardChoiceItemId`) and fixed (`RewardItemId`) quest equipment rewards via `OnPlayerQuestRewardItem` + `OnPlayerCompleteQuest`.
  - Matches exact Class, SubClass, normalized Slot (`INVTYPE_ROBE` → `INVTYPE_CHEST`), and Quality, granting the closest available world drop at or below the player's level.
  - Added active class & talent specialization stat filtering (`GlobalScalingLoot.Quest.PreferSpecStats = 1`): detects **Tank (Str/Agi)**, **Healer**, **Melee (Str/Agi)**, **Ranged (Agi)**, and **Caster DPS** from active talent trees (including Dual Spec), DK Frost Presence / Defense rating, or Druid Bear Form; scores fixed item stats and On-Equip/On-Use spells; and re-rolls `RandomProperty` / `RandomSuffix` enchantments up to 40 times for spec-appropriate random suffixes.
  - Configurable player level window (`MinPlayerLevel`/`MaxPlayerLevel`), `MinLevelDelta`, per-quality toggles (Poor through Epic), optional quality fallback, faction/class usability filtering, repeatable quest exclusions, and automatic in-game mail delivery (`MailDraft`) when bags are full.
- **Donor Creature & Multi-Tier Chest Overrides (Bypass System):**
  - `CreatureOverrides.List`: Rolls a donor creature's `LootTemplate` directly and copies drops into a specific scaled creature, bypassing dynamic environment caps with optional `RequireDonorLevel` and `EquipmentOnly` filters.
  - `ChestOverrides.List`: Supports multi-tier `MinLevel` rules per chest (automatically selecting the highest tier satisfied by the opening player) with **4 anti-abuse safeguards** (live `mod-global-scaling` config & map check, no living hostile creatures within `HostileCheckRadius`, out-of-combat check, and map exclusion check) plus group roll integration for `groupLootRules` chests.
- **GM Commands & Live Hot-Reload:**
  - Added `.gsloot info` (including live detected Quest Spec display), `.gsloot status`, `.gsloot test <level> [pool] [quality]`, and `.gsloot rebuild`.
  - Full thread-safe `.reload config` support via `std::shared_mutex`.
