# mod-global-scaling-loot (AzerothCore 3.3.5a)

![mod-global-scaling-loot](https://raw.githubusercontent.com/mama128/mod-global-scaling/main/banner.png)

**Standalone companion module for [`mod-global-scaling`](https://github.com/mama128/mod-global-scaling) (AzerothCore 3.3.5a).**

`mod-global-scaling-loot` dynamically enriches scaled PvE content with level-appropriate equipment drops, native Group/Raid loot roll support, **optional Personal Loot (On Kill or On Corpse Click) with `.gsloot lootspec`**, **optional Timed Instance Runs (Gold / Silver / Bronze) with bonus emblems and spec-aware gear**, optional **shared group quest drops**, boss emblems/badges, spec-aware scaled quest equipment rewards, optional native low-level gear cleanup with item protection, and customizable donor loot overrides — **100% in server RAM, with zero SQL modifications and zero client MPQ patches**.

It also ships with an **optional (but strongly recommended) lightweight Lua client addon (`addons/GlobalScalingLootUI/`)** that syncs in real time via `CHAT_MSG_ADDON` (prefix `GSL`, zero packets sent to Playerbots) to provide a spacious **7-tab Control Panel (`/gsl`, `540 × 560`)** (`Overview`, `Drops`, `Personal`, `Timers`, `Target`, `Loot Log`, `Options`) featuring **6 one-click Loot Presets**, **live RAM tuning of drop tiers, Boss Emblems, Personal Loot, Bad-Luck Protection & Timed Runs**, a movable **Timed Instance Run HUD**, a **1-click character-persistent `LootSpec` selector**, a **real-time Target Loot Inspector**, **clickable loot toasts & filterable session history**, hostile creature tooltip hints, and a native **Interface → AddOns** options panel.

> **Zero Hard Dependency:** While designed specifically as the loot companion to `mod-global-scaling`, this module compiles and runs completely independently. It automatically detects scaled creatures by comparing their live level against their native `creature_template` max level, and optionally reads `mod-global-scaling`'s live settings (`GlobalScaling.Enable`, `BaseLevel`, `ExcludedMaps`, `ForceBossCreatures`, and optional timer difficulty multipliers) via `sConfigMgr`.

> **Want to scale enemy levels, stats, quest XP, and loot money across Vanilla, TBC, and WotLK (with Overworld promotion & an optional live-tuning UI addon)?** Check out **[mod-global-scaling](https://github.com/mama128/mod-global-scaling)**.
>
> **Want dynamic Overworld Zone Objectives, Wanted Bounty Hunts (with live compass radar), Dungeon/Raid Objectives, Daily Contracts, and Streak rewards (with an optional live-tuning UI addon)?** Check out **[mod-global-scaling-objectives](https://github.com/mama128/mod-global-scaling-objectives)**.
>
> **Want to add Mythic+-style Dungeon/Raid Affixes, Vanilla/TBC immunity fixes, custom boss spells, or RAM-only RP overhauls (with an optional live-tuning UI addon)?** Check out **[mod-epic-bosses](https://github.com/mama128/mod-epic-bosses)**.
>
> **Want to rebalance classes, spells, talents, glyphs, procs, SP/AP coefficients, and pets live via `.ini` files (with an optional live tooltip addon)?** Check out **[mod-class-balancing](https://github.com/mama128/mod-class-balancing)**.

> 📋 **Recent Changes:** See [CHANGELOG.md](CHANGELOG.md) for the full version history.

---

## 🛡️ Non-Intrusive & Safe In-Memory Architecture

- **Zero Database or Client MPQ Modifications:** Everything runs in server memory using read-only startup queries against your existing loot tables. Nothing is written to SQL (`creature_loot_template`, `item_template`, etc.) and no client `.dbc` / MPQ patch is required.
- **Native Group & Raid Roll Integration (or Optional Personal Loot):** By default, creature loot injection and optional native gear cleanup run post-kill on the map thread *before* `Player::SendLoot`, allowing AzerothCore's native **Group Loot**, **Need Before Greed**, **Master Loot**, and **2-hour BoP group trade window** to process scaled drops automatically (including with `mod-playerbots`). If you prefer Retail-style individual drops without roll windows, enable **Personal Loot** (`Mode = 1` or `2`).
- **Playerbot-Safe (`mod-playerbots`):** All loot rolls, Personal Loot rules, Boss Emblems, and Timed Run logic safely distinguish real human players from Playerbots — allowing you to exclude bot deaths from timer penalties (`IgnoreBotDeaths = 1`), choose whether bots receive timed bonus loot (`RewardBots = 0/1`), and send **zero `CHAT_MSG_ADDON` packets to Playerbots**.
- **Hot-Reload & Full Reversibility:** Disabling the module, turning off Timed Runs (`Timer.Enable = 0`), or adjusting `mod_global_scaling_loot.conf` via `.reload config` takes effect cleanly without leaving any trace in your database.

---

## ✨ Key Features

<details>
<summary><strong>1. In-Memory Equipment Pools (Zero DB Writes)</strong></summary>

At server startup (`OnStartup`), the module performs read-only queries against your existing loot tables and builds three clean, indexed equipment pools in RAM:
- **Overworld BoE Pool (`PoolMode = 1`):** Built strictly from real Overworld creatures (Maps `0, 1, 530, 571`), excluding World Bosses (`rank == 3`), Dungeons, Raids, and BoP gear. Uses an automatic Vanilla / TBC / WotLK world-drop `ItemLevel` curve (capped at iLvl 200 by default) so a Lv 80 boar never drops Ulduar/ToC/ICC raid BoEs.
- **Dungeon Pool (`PoolMode = 2`):** BoP and BoE equipment sourced from real Dungeon creatures and boss caches.
- **Raid Pool (`PoolMode = 3`):** BoP and BoE equipment sourced from real Raid creatures and boss caches.
- **Combined Modes (`PoolMode = 4` / `5`):** Combine Dungeon + Raid or all three pools freely.
- **Global Anti-Pollution Filters:** Excludes Legendaries, PvP items (Honor/Resilience), Reputation gear, and Profession-locked items by default (all configurable). Automatically rolls valid `RandomProperty` / `RandomSuffix` enchantments on green world drops.

</details>

<details>
<summary><strong>2. Dynamic Overworld, Dungeon & Raid Scaling + Protected Native Cleanup</strong></summary>

- **Level-Bracket Matching:** Drops scale dynamically to `[ScaledLevel - LevelRange .. ScaledLevel]` (e.g., a Durotar boar scaled to Lv 40 rolls Lv 36–40 BoE gear; scaled to Lv 72, it rolls Lv 68–72 gear).
- **Native Mob Protection (`MinLevelDelta`):** Prevents native high-level mobs (e.g., Lv 80 Northrend mobs) from receiving unintended double drops.
- **Per-Difficulty Anti-Farm Controls:** Separate configuration blocks for **Overworld**, **Dungeon Normal**, **Dungeon Heroic**, **Raid Normal**, and **Raid Heroic** — each with its own `PoolMode`, `MinLevel`/`MaxLevel`, `MinIlvl`/`MaxIlvl`, `AllowEpic`, and per-rank drop chances.
- **Custom Raid Progression (`Instance.MapOverrides`):** Define per-map `MinIlvl` / `MaxIlvl` tiers to build an authentic progression ladder across scaled Classic and TBC raids (e.g., MC iLvl 200–213 → BWL iLvl 213–226 → AQ40 iLvl 226–232).
- **Optional Native Low-Level Equipment Removal & Protection:**
  - Independently toggle `Overworld.RemoveNativeEquipment`, `Dungeon.RemoveNativeEquipment`, and `Raid.RemoveNativeEquipment` (plus `OnlyIfBonusDropped`) to strip outdated native weapons/armor from scaled corpses while always preserving quest items, legendaries, mounts, recipes, reagents, junk, emblems, and money.
  - **`RemoveNativeEquipment.MinQuality`:** Set a minimum quality threshold to strip (e.g., `2` removes outdated Green/Blue/Epic gear while automatically preserving fun White/Grey items).
  - **`RemoveNativeEquipment.ProtectedItems`:** Comma-separated whitelist of Item IDs that will **never** be deleted from native mob loot (ideal for iconic cosmetic weapons, fun white hats, or transmog drops).

</details>

<details>
<summary><strong>3. Optional Personal Loot & <code>.gsloot lootspec</code> (Disabled by Default)</strong></summary>

Replace shared dynamic equipment drops with an individual roll per eligible player — bypassing WotLK 3.3.5a's hardcoded 18-slot corpse limit and removing Need/Greed roll windows on scaled gear while leaving native Blizzard drops completely untouched:
- **3 Delivery Modes (`GlobalScalingLoot.PersonalLoot.Mode`):**
  - `0` = **Disabled** *(default)*: Classic shared corpse loot with native Group/Raid roll windows.
  - `1` = **Instant on Kill**: Delivered straight to every eligible player's bags (or via mail if full) the moment the creature dies.
  - `2` = **On Corpse Click**: Nothing is added on kill; each eligible player triggers their single personal roll only when clicking to loot the corpse. Keeps the corpse lootable until every eligible group member claims (with an automatic 120s safety timeout so AFK players never block Skinning, Mining, Herbalism, and Engineering salvaging), and prevents non-participants or re-clicks from rolling.
- **Granular Scope, Anti-Duplicates & Bad-Luck Protection (New in v2.1.0):** Independently toggle `AffectOverworld`, `AffectDungeons`, `AffectRaids`, `BossOnly` (default `1` to prevent trash bag spam), `AllowSolo`, `ChanceMultiplier`, and `MaxItemsPerPlayer`. Automatically skips Unique items (`MaxCount`), prioritizes unowned items via **`AvoidEquippedDuplicates = 1`**, and builds up **`BadLuckProtection = 1`** (`+BadLuckBonusPct%` per missed boss roll, up to `+60%`, resetting on drop).
- **WotLK-Friendly Class, Armor & Hybrid Filters:**
  - `ArmorFilterMode = 0` (unfiltered), `1` (**All wearable armor types** — default, preserves WotLK cross-armor BiS like Leather/Mail on Plate DPS or Cloth on Holy Paladins), or `2` (primary armor type only).
  - `MatchClassWeapons = 1` restricts weapons, shields, off-hands, and relics (Librams/Idols/Totems/Sigils) to what the player's class can use.
  - `PreferSpecStats = 1` scores fixed stats, On-Equip/On-Use spells, and re-rolls random enchants for the player's active spec (supporting hybrid specs like Enhancement Shaman).
- **In-Game Loot Spec Selector (`.gsloot lootspec`):** Any player can switch their target role on the fly without editing configs (`auto`, `any`, `melee_str`, `tank_str`, `melee_agi`, `tank_agi`, `ranged`, `caster`, `healer`) — e.g., a Protection Paladin can choose `healer` to farm Healer gear across **Personal Loot**, **Scaled Quest Rewards**, and **Timed Instance Run Rewards**. *(With `GlobalScalingLootUI` installed, this selection is saved per character and re-applied automatically on login!)*

</details>

<details>
<summary><strong>4. Optional Timed Instance Runs — Gold / Silver / Bronze (New in v2.0.0, Disabled by Default)</strong></summary>

Turn any scaled Dungeon or Raid into an optional **speedrun / challenge timer** (`GlobalScalingLoot.Timer.Enable = 0` by default) that rewards faster clears with bonus emblems and extra spec-aware equipment rolls — **100% RAM-only, with zero impact on combat stats**:
- **All 3 Start Modes (`Timer.StartMode`):**
  - `0` = **Manual** (`.gsloot timer start`) — start only when your group/bots are buffed and ready.
  - `1` = **First Combat** *(default)* — auto-starts on the first player/bot pull in a fresh instance (strictly ignores NPC-vs-NPC fights).
  - `2` = **On Instance Enter** — auto-starts immediately upon loading into the dungeon or raid.
- **All 3 Completion Validation Methods (Combinable):**
  - **Auto-Detected Boss Count:** Automatically counts unique bosses per Dungeon/Raid map in RAM at startup (`AutoBossPercent`, default `100%`).
  - **Optional Trash Quotas:** Set `MinTrashKillsDungeon` / `MinTrashKillsRaid` (default `0` = disabled) globally or per map.
  - **Full Per-Map Overrides (`Timer.MapOverrides`):** Completely replace default times, required boss counts, a mandatory `FinalBossEntry` (ideal for multi-wing or non-linear dungeons), and trash quotas per `MapId` and `Difficulty`.
- **Flexible Difficulty Scaling & `mod-global-scaling` Link:**
  - Separate default **Gold / Silver / Bronze** minute limits for `Dungeon.Normal`, `Dungeon.Heroic`, `Raid.Normal`, and `Raid.Heroic` (set any tier to `0` to disable it).
  - **`Timer.TimeMultiplier`:** Scale all default times globally (e.g., `1.5` = +50% time) when running harder server tuning.
  - **`Timer.GlobalScalingMultKey` + `GlobalScalingMultWeight`:** Optional read-only link to any float multiplier in `mod_global_scaling.conf` so default timer limits automatically stretch with your scaling difficulty (`Timer.MapOverrides` entries always take full control and ignore multipliers).
- **All 3 Visual Tracking Methods (Independently Toggleable):**
  1. **Chat Announcements (`AnnounceChat = 1`):** Start summary, boss progress, tier downgrades, 5-minute / 1-minute warnings, death penalties, and final medal summary.
  2. **Optional In-Game Buff Icon (`ShowBuffIcon = 0` + `BuffSpellId`):** Syncs a harmless cosmetic buff's remaining duration to the active medal timer (auto-reapplied after resurrection).
  3. **Live Addon Sync (`AddonSync = 1`):** Silent `CHAT_MSG_ADDON` (`GSL`) updates driving the movable HUD in `GlobalScalingLootUI` (strictly human subscribers, zero packets to Playerbots).
- **Playerbot-Friendly Death Penalties & Spec-Aware Medal Rewards:**
  - Optional `DeathPenaltySeconds` (default `0`) with `IgnoreBotDeaths = 1` so Playerbot missteps never ruin your Gold medal.
  - Configurable bonus emblems (reusing the map's `BossEmblems.List` item or `FallbackEmblemItemId`) and bonus gear rolls per medal (`Gold`, `Silver`, `Bronze`), with `Gold.GuaranteeEpic = 1`, `RewardBots = 0/1`, and `UsePersonalLoot = 1` (fully honoring `.gsloot lootspec` even when `PersonalLoot.Mode = 0`).

</details>

<details>
<summary><strong>5. Boss Emblems & Badges per Instance / Raid (<code>BossEmblems.List</code>)</strong></summary>

Award emblems or badges directly to every eligible group/raid member upon defeating a scaled boss (sent directly to the Currency tab, with automatic mail fallback if bags are full):
- **Accepts Both Item IDs & Wowhead Currency IDs:**

| Currency | Wowhead Currency ID | AzerothCore Item ID | Auto `MinBossLevel` |
| :--- | :---: | :---: | :---: |
| **Badge of Justice** (TBC) | `42` | `29434` | `72` |
| **Emblem of Heroism** (WotLK) | `101` | `40752` | `82` |
| **Emblem of Valor** (WotLK) | `102` | `40753` | `82` |
| **Emblem of Conquest** (WotLK) | `221` | `45624` | `82` |
| **Emblem of Triumph** (WotLK) | `301` | `47241` | `82` |
| **Emblem of Frost** (WotLK) | `341` | `49426` | `82` |

- **Level Safeguard (`MinBossLevel`):** Prevents emblems from dropping if the boss is scaled below the required threshold (automatically `72` for TBC Badges and `82` for WotLK Emblems unless manually overridden per rule).
- **Anti-Duplicate Safeguard (`SkipIfAlreadyPresent = 1`):** Automatically skips granting bonus emblems on any boss that already dropped an emblem/badge natively or via `CreatureOverrides`.
- **Format:** `"MapId EmblemOrCurrencyId Count [MinBossLevel] [Difficulty], ..."` (`MinBossLevel` and `Difficulty` are optional).

</details>

<details>
<summary><strong>6. Spec-Aware Scaled Quest Rewards & Shared Group Quest Drops</strong></summary>

#### Scaled Quest Equipment Rewards (`GlobalScalingLoot.Quest.*`)
When turning in a lower-level quest that rewards equipment (chosen or fixed), the module grants a bonus world-drop item that **strictly matches**:
- **Item Class & SubClass** (Cloth, Leather, Mail, Plate, exact Weapon type)
- **Equipment Slot** (normalizes `INVTYPE_ROBE` with `INVTYPE_CHEST`)
- **Item Quality** (Poor/Grey, Common/White, Uncommon/Green, Rare/Blue, Epic/Purple — individually toggleable)
- **Active Class & Talent Spec Filtering (`Quest.PreferSpecStats = 1`):** Automatically detects the player's active role (**Tank Str/Agi**, **Healer**, **Melee Str/Agi**, **Ranged Agi**, or **Caster DPS**) from their active talent tree (including Dual Spec), DK Frost Presence / Defense gear, Druid Bear Form, or manual `.gsloot lootspec` override. Prioritizes compatible fixed stats or On-Equip/On-Use effects and re-rolls `RandomProperty` / `RandomSuffix` enchantments up to 40 times.
- **Closest Level At or Below Player Level:** Respects `MinPlayerLevel` / `MaxPlayerLevel` (default `1–79`) and `MinLevelDelta` (default `3`), checks faction/class usability flags, and automatically mails the reward via `MailDraft` if bags are full.

#### Shared Group Quest Drops (`GlobalScalingLoot.GroupQuestDrops.*`, Disabled by Default)
Modern quality-of-life option that makes legacy non-personal collection quest drops (items missing Blizzard's `ITEM_FLAG_MULTI_DROP` flag) lootable by every eligible group member who has the quest on the same corpse:
- **Configurable Scope:** Independently toggle `AffectOverworld`, `AffectDungeons`, and `AffectRaids` (default `0` in Raids), plus an `ExcludedItems` list to keep specific items single-looter.
- **Strict Safeguards:** Active only when grouped; automatically ignores solo play, `follow_loot_rules` drops, quest-starter items (`StartQuest > 0`, such as Raid Boss Heads), Legendaries, Battlegrounds/Arenas, and `ExcludedMaps`.

</details>

<details>
<summary><strong>7. Donor Creature & Chest Overrides (Bypass System)</strong></summary>

- **Creature-to-Creature Overrides (`CreatureOverrides.List`):** Let any specific scaled creature also roll loot from a higher-level donor creature (e.g., Durotar Mottled Boar rolling Borean Tundra Mammoth gear). **Bypasses** dynamic Overworld/Dungeon/Raid caps while keeping an optional `LiveLevel >= DonorMinLevel` safety check.
- **Chest-to-Chest Overrides (`ChestOverrides.List`):** Supports multi-tier `MinLevel` rules on the same chest (automatically picking the highest tier satisfied by the opening player), protected by **4 anti-abuse safeguards**:
  1. Player level `>= MinLevel`, plus active `GlobalScaling.BaseLevel >= MinLevel` via `sConfigMgr` (when `FollowPlayer` is off).
  2. No living hostile creatures within `HostileCheckRadius` (default 25 yd) — prevents stealth/ninja-looting without clearing scaled guards.
  3. Player must be out of combat.
  4. Automatically disabled if scaling is turned off or the map is in `ExcludedMaps`.

</details>

---

## 🧩 Companion Client Addon (`GlobalScalingLootUI` v2.1.0) — Optional & Recommended

While `mod-global-scaling-loot` is **100% plug-and-play server-side** and works even if players install nothing, **installing the included `GlobalScalingLootUI` Lua addon (`addons/GlobalScalingLootUI/`) is strongly recommended** to control loot rules, presets, emblems, timers, and specs live in-game with zero MPQ patches:

- **Spacious 7-Tab Control Panel (`540 × 560` — `/gsl` or `/gsloot`, Full Readable Labels):**
  - **Overview:** Active zone/instance rules card (with Emblem icon & live Bad-Luck Protection bonus), **6 one-click Loot Presets** (`Classic Shared Loot`, `Solo Personal Loot`, `Group Personal Boss`, `Corpse-Click Personal`, `Timed Speedrun Mode`, `Clean Upgrade Filter`), full 3×3 character-persistent **`LootSpec`** selector, and quick module controls.
  - **Drops (`/gsl drops`):** Live RAM tuning table for **Dungeon Normal/Heroic** & **Raid Normal/Heroic** (`Min/Max iLvl`, `Epics`, `Boss Max`), Overworld & Quest Gear settings, native equipment cleanup controls, and a **Current Map Boss Emblem & iLvl Override** editor.
  - **Personal (`/gsl personal`):** Delivery mode switcher (`Disabled` / `Instant On Kill` / `On Corpse Click`), class/armor/weapon/spec/duplicate filters, **Bad-Luck Protection** tuning, and **Shared Group Quest Drops** toggles.
  - **Timers (`/gsl timer`):** Live Timed Run controls (`Start`, `Stop`, `Status`, `Show / Hide HUD`) plus full RAM configuration for start mode, time multiplier, death penalty, and Gold/Silver/Bronze medal rewards.
  - **Target (`/gsl target`):** Real-time **Target Loot Inspector** (showing eligibility, level delta, active pool, iLvl range, exact drop chances, boss emblem rules, donor overrides) + `Exclude Creature` + GM Roll Simulator.
  - **Loot Log (`/gsl log`):** 14-row clickable bonus drop history (`Shift+Click` to link) with **5 source filters** (`All Drops`, `Personal Loot`, `Scaled Quests`, `Boss Emblems`, `Timed Runs`).
  - **Options (`/gsl options`):** Display/notification toggles, auto target inspection, `/gsl demo` preview, and native **Interface → AddOns → Global Scaling Loot** integration.
- **Movable Timed Run HUD & Clickable Loot Toasts:** Live Gold / Silver / Bronze countdown bar and up to 3 stacked item toast cards (covering Personal Loot, Scaled Quests, Boss Emblems, and Timed Run bonuses).

---

## ⚠️ Important Notes & Loot Behavior

<details>
<summary><strong>Click to view native loot behavior, Personal Loot modes, gathering safeguards, Timed Run notes & emblem delivery</strong></summary>

- **Additive by Default (Optional Cleanup):** By default (`RemoveNativeEquipment = 0`), scaled equipment drops, quest rewards, and donor overrides are **added alongside** each creature's original Blizzard loot table (so native low-level weapons/armor remain visible). Enable `GlobalScalingLoot.{Overworld|Dungeon|Raid}.RemoveNativeEquipment = 1` to strip outdated native gear, and use `RemoveNativeEquipment.MinQuality` / `ProtectedItems` to preserve specific items.
- **Group & Raid Rolls vs. Personal Loot:**
  - When `PersonalLoot.Mode = 0` *(default)*, bonus scaled items are injected into the corpse before `SendLoot` and participate in AzerothCore's native **Group Loot / Need Before Greed / Master Loot** roll windows and 2-hour BoP group trading.
  - When `PersonalLoot.Mode = 1` *(On Kill)* or `2` *(On Corpse Click)*, scaled equipment is awarded individually to each eligible player's bags (or mail) with no roll window, while native Blizzard drops (gold, quest items, mounts, recipes, reagents) remain on the corpse untouched.
- **Skinning, Mining, Herbalism, and Engineering Salvaging & Pickpocketing Safeguards:**
  - Corpse processing strictly targets standard corpse loot (`LOOT_CORPSE`) and never interferes with **Skinning, Mining, Herbalism, and Engineering salvaging** (`LOOT_SKINNING`) or **Pickpocketing** (`LOOT_PICKPOCKETING`).
  - In **Personal Loot Mode 2 (`On Corpse Click`)**, the corpse stays lootable until every eligible group member claims their roll, with an automatic **120-second safety timeout** that releases the corpse hold so an AFK player can never block gathering indefinitely.
- **Timed Instance Runs (RAM-Only):** Active timer progress is stored purely in server memory per `InstanceId` (so a `worldserver` restart clears in-progress timers, while all earned emblems and items remain saved normally by AzerothCore). All Timed Run features default to OFF (`GlobalScalingLoot.Timer.Enable = 0`) until enabled.
- **Boss Emblems Delivery:** Emblems configured in `BossEmblems.List` (and Timed Run bonus emblems) are awarded directly to every eligible group/raid member's Currency tab (with automatic mail fallback if bags are full).

</details>

---

## 🛠️ In-Game Commands (`.gsloot` & `/gsl`)

<details>
<summary><strong>Click to view all server <code>.gsloot</code> and client addon <code>/gsl</code> commands</strong></summary>

### Server Commands (`.gsloot`)

| Command | Permission | Description |
| :--- | :--- | :--- |
| `.gsloot info` | Player | Displays module status, active sections, `PersonalLoot`, `GroupQuestDrops`, `TimedRuns` config, your active/override `LootSpec`, `RemoveNativeEquipment` settings, `BossEmblems`, overrides, and RAM pool sizes. |
| `.gsloot status` | Player | Inspects the selected creature's native max level, live level, scaling delta, configured donor overrides, and active `BossEmblems` rules on the current map. |
| `.gsloot lootspec [spec]` | Player | Views or overrides your target loot specialization (`auto`, `any`, `melee_str`, `tank_str`, `melee_agi`, `tank_agi`, `ranged`, `caster`, `healer`) across Personal Loot, Scaled Quests, and Timed Run rewards. |
| `.gsloot timer [start\|stop\|status]` | Player | Starts, stops/cancels, or inspects the active Timed Instance Run (elapsed time, deaths, medal limits, boss & trash progress). |
| `.gsloot sync [target]` | Player | Called automatically by `GlobalScalingLootUI` to subscribe to live `CHAT_MSG_ADDON` (`GSL`) updates (add `target` to inspect only the selected creature). |
| `.gsloot toggle` | Admin | Toggles `GlobalScalingLoot.Enable` ON or OFF live in RAM. |
| `.gsloot set <key> [value]` | Admin | Live RAM-only tuning of 70+ settings (Overworld, Dungeon/Raid Normal & Heroic iLvl/Epics/BossMax, native cleanup, Quest gear, Emblems, Personal Loot, Bad-Luck Protection, Group Quest Drops, `excludemap`, and Timed Runs). Run `.gsloot set` with no arguments to list all keys. |
| `.gsloot preset <name>` | Admin | Applies a 1-click loot preset live in RAM: `classic_shared`, `solo_personal`, `group_personal`, `click_personal`, `speedrun_timer`, or `clean_upgrade`. |
| `.gsloot emblem <ItemOrCurrencyId\|clear> [count]` | Admin | Sets or clears Boss Emblem drops for your current map live in RAM. |
| `.gsloot mapoverride <minIlvl\|clear> [maxIlvl] [pool] [maxItems]` | Admin | Sets or clears a Boss iLvl tier override for your current map live in RAM. |
| `.gsloot target exclude [on\|off]` | Admin | Excludes or re-enables the selected creature Entry ID for Scaled Loot live in RAM. |
| `.gsloot test <level> [pool] [quality]` | Admin | Simulates a dynamic equipment roll without killing a mob (e.g., `.gsloot test 40 overworld green`, `.gsloot test 80 raid epic`). |
| `.gsloot rebuild` | Admin | Rebuilds the in-memory Overworld, Dungeon, and Raid equipment pools and auto-detected instance boss counts on the fly. |

### Client Addon Commands (`/gsl` or `/gsloot`)

| Command | Description |
| :--- | :--- |
| `/gsl` | Opens or closes the **Global Scaling Loot UI** control panel (also accessible via the Minimap watch button or **Interface → AddOns → Global Scaling Loot**). |
| `/gsl drops` | Opens the **Drops** tab (Dungeon/Raid iLvl tiers, Cleanup, Map Emblems & Overrides). |
| `/gsl personal` | Opens the **Personal** tab (Personal Loot mode, Bad-Luck Protection & Group Quest Drops). |
| `/gsl target` | Inspects the selected creature and opens the **Target** tab & GM Simulator. |
| `/gsl log` | Opens the filterable **Loot Log** tab. |
| `/gsl spec [role]` | Sets your character-persistent `LootSpec` (e.g., `/gsl spec healer`), or opens the quick role dropdown if no role is given. |
| `/gsl timer [start\|stop\|status]` | Opens the **Timers** tab, or runs `.gsloot timer <action>`. |
| `/gsl sync` | Requests a fresh sync of your LootSpec, zone rules, and active timer from the server. |
| `/gsl demo` | Displays a preview Timer HUD and sample Loot Toast so you can test and position your UI anywhere. |
| `/gsl minimap` | Toggles the Minimap button ON or OFF. |

</details>

---

## ⚙️ Configuration Examples

<details>
<summary><strong>Click to view configuration examples (Timed Runs, Personal Loot, Group Quest Drops, Native Cleanup, Anti-Farm, Raid Tiers, Emblems & Overrides)</strong></summary>

### Timed Instance Runs (Gold / Silver / Bronze + Custom Map Overrides)
```ini
GlobalScalingLoot.Timer.Enable                 = 1
GlobalScalingLoot.Timer.StartMode              = 1      # 0=Manual, 1=First Combat, 2=On Enter
GlobalScalingLoot.Timer.TimeMultiplier         = 1.0    # Raise to 1.5 for harder scaling setups
GlobalScalingLoot.Timer.DeathPenaltySeconds    = 15
GlobalScalingLoot.Timer.IgnoreBotDeaths        = 1
GlobalScalingLoot.Timer.Reward.UsePersonalLoot = 1      # Honors .gsloot lootspec (e.g., Tank farming Healer gear)
GlobalScalingLoot.Timer.Reward.Gold.Emblems    = 3
GlobalScalingLoot.Timer.Reward.Gold.GearRolls  = 2

# Per-map full override: "MapId Diff GoldMin SilverMin BronzeMin MinBosses FinalBossEntry MinTrashKills"
GlobalScalingLoot.Timer.MapOverrides = "36 -1 12 18 25 4 639 0, 409 -1 45 70 100 10 11502 0"
```

### Personal Loot on Bosses (On Corpse Click, Cross-Armor BiS Friendly)
```ini
GlobalScalingLoot.PersonalLoot.Mode              = 2
GlobalScalingLoot.PersonalLoot.AffectOverworld   = 0
GlobalScalingLoot.PersonalLoot.AffectDungeons    = 1
GlobalScalingLoot.PersonalLoot.AffectRaids       = 1
GlobalScalingLoot.PersonalLoot.BossOnly          = 1
GlobalScalingLoot.PersonalLoot.ArmorFilterMode   = 1
GlobalScalingLoot.PersonalLoot.PreferSpecStats   = 1
GlobalScalingLoot.PersonalLoot.ChanceMultiplier  = 0.5
GlobalScalingLoot.PersonalLoot.MaxItemsPerPlayer = 1
```

### Shared Legacy Quest Drops in Overworld & Dungeons
```ini
GlobalScalingLoot.GroupQuestDrops.Enable          = 1
GlobalScalingLoot.GroupQuestDrops.AffectOverworld = 1
GlobalScalingLoot.GroupQuestDrops.AffectDungeons  = 1
GlobalScalingLoot.GroupQuestDrops.AffectRaids     = 0
GlobalScalingLoot.GroupQuestDrops.ExcludedItems   = ""
```

### Strip Outdated Native Gear While Keeping Fun White Items & Specific IDs
```ini
GlobalScalingLoot.Overworld.RemoveNativeEquipment          = 0
GlobalScalingLoot.Dungeon.RemoveNativeEquipment            = 1
GlobalScalingLoot.Raid.RemoveNativeEquipment               = 1
GlobalScalingLoot.RemoveNativeEquipment.OnlyIfBonusDropped = 0
GlobalScalingLoot.RemoveNativeEquipment.MinQuality         = 2
GlobalScalingLoot.RemoveNativeEquipment.ProtectedItems     = "2997, 6833"
```

### Prevent Lv 80 Farming in Normal Dungeons
```ini
GlobalScalingLoot.Dungeon.Normal.MaxLevel  = 79
GlobalScalingLoot.Dungeon.Normal.MaxIlvl   = 187
GlobalScalingLoot.Dungeon.Normal.AllowEpic = 0
```

### Custom Raid Tier Progression (Classic Raids at Lv 80)
```ini
# Format: "MapId Difficulty MinIlvl MaxIlvl BossPoolMode BossMaxItems"
GlobalScalingLoot.Instance.MapOverrides = "409 -1 200 213 3 2, 469 -1 213 226 3 2, 531 -1 226 232 3 2"
```

### Boss Emblems & Badges per Instance / Raid
```ini
# Format: "MapId EmblemOrCurrencyId Count [MinBossLevel] [Difficulty]"
# Deadmines (36) -> 1x Emblem of Triumph (47241 or 301) if boss >= Lv 82
# Molten Core (409) -> 2x Emblem of Conquest (45624 or 221) if boss >= Lv 82
# Karazhan (532) -> 2x Badge of Justice (29434 or 42) if boss >= Lv 72
GlobalScalingLoot.BossEmblems.List = "36 47241 1, 409 45624 2, 532 29434 2"
```

### Creature & Multi-Tier Chest Donor Overrides
```ini
# Durotar Mottled Boar (3098) -> Borean Tundra Mammoth (25743) at 25% chance
GlobalScalingLoot.CreatureOverrides.List = "3098 25743 25.0"

# Battered Chest (2843) -> Lv 40 chest at Lv 40+, Northrend chest at Lv 75+
GlobalScalingLoot.ChestOverrides.List = "2843 2850 40 100.0, 2843 190172 75 100.0"
```

</details>

---

## ⚙️ Installation & Upgrading

### 1. Server Module Installation
1. Clone this repository into your AzerothCore `modules/` directory:
   ```bash
   cd /path/to/azerothcore-wotlk/modules
   git clone https://github.com/mama128/mod-global-scaling-loot.git mod-global-scaling-loot
   ```
2. Re-run **CMake** (Configure & Generate) — AzerothCore auto-discovers `src/` and `conf/` automatically without requiring a local `CMakeLists.txt`.
3. Compile `worldserver`.
4. Copy `conf/mod_global_scaling_loot.conf.dist` to `mod_global_scaling_loot.conf` in your server's `configs/modules/` directory and customize to your liking.
5. Start `worldserver` and verify the startup log:
   ```text
   mod-global-scaling-loot: Built RAM pools -> Overworld BoE (...) | Dungeon (...) | Raid (...)
   ```

### 2. Client Companion Addon Installation (Optional & Recommended)
1. Copy the folder `addons/GlobalScalingLootUI/` from this repository into your WoW 3.3.5a client:
   ```text
   <WoW_3.3.5a>/Interface/AddOns/GlobalScalingLootUI/
   ```
2. Launch WoW, click **AddOns** on the character selection screen, and enable **Global Scaling Loot UI**.
3. Log in, click the Minimap watch button (or type `/gsl` / open **Interface → AddOns → Global Scaling Loot**), and verify the status reads **Synced**.

### Upgrading to `v2.1.0`
1. Replace **both** `src/GlobalScalingLoot.hpp` and `src/GlobalScalingLoot.cpp`, rebuild **`modules`** (`RelWithDebInfo`) in Visual Studio, then build **`worldserver`**.
2. Optionally add `GlobalScalingLoot.PersonalLoot.AvoidEquippedDuplicates = 1`, `BadLuckProtection = 1`, and `BadLuckBonusPct = 10.0` from `conf/mod_global_scaling_loot.conf.dist` into your active `configs/modules/mod_global_scaling_loot.conf`.
3. Update `addons/GlobalScalingLootUI/` in your WoW 3.3.5a client and `/reload`.

#### Legacy Notes (`v1.1.0` → `v2.0.0`)
1. Pull the latest source files (`src/GlobalScalingLoot.hpp`, `src/GlobalScalingLoot.cpp`) and recompile `worldserver`.
2. Append the new **Section 6 (`GlobalScalingLoot.Timer.*`)** from `conf/mod_global_scaling_loot.conf.dist` into your active `configs/modules/mod_global_scaling_loot.conf` (or copy the fresh `.conf.dist` and re-apply your edits). Timed Runs default to `0` (Disabled) so existing setups are completely unaffected until enabled.
3. Optionally install `addons/GlobalScalingLootUI/` into your WoW 3.3.5a client for the live Timer HUD, persistent 1-click `LootSpec`, zone rules banner, and clickable bonus loot toasts.

> **Hot-Reloading:** Most configuration options support live `.reload config` in-game. If you edit global pool filters (`Filter.*` or `ExcludedItems`), run `.gsloot rebuild` to refresh the RAM pools without restarting.

---

## Compatibility & License

- **Core:** AzerothCore WotLK 3.3.5a (build `12340`, modern `creature.id` DB schema)
- **Footprint:** 100% RAM-only — zero core patches, zero SQL writes, zero client DBC/MPQ edits (read-only startup pool scan, fully reversible)
- **Client Addon:** Optional `GlobalScalingLootUI` (`CHAT_MSG_ADDON`, prefix `GSL`, zero packets sent to Playerbots); 100% functional server-side without the addon
- **Companion:** [`mod-global-scaling`](https://github.com/mama128/mod-global-scaling) (optional, zero hard C++ dependency — reads live config keys automatically when installed)
- **Compatible Modules & Playstyles:**
  - Full ecosystem synergy: [`mod-global-scaling-objectives`](https://github.com/mama128/mod-global-scaling-objectives), [`mod-epic-bosses`](https://github.com/mama128/mod-epic-bosses), and [`mod-class-balancing`](https://github.com/mama128/mod-class-balancing)
  - `mod-playerbots`, solo play, native Group / Need Before Greed / Master Loot (with 2-hour BoP trade window), and optional Personal Loot
- **License:** [GNU AGPL v3](https://www.gnu.org/licenses/agpl-3.0.en.html)

