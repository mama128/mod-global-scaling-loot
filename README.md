# mod-global-scaling-loot (AzerothCore 3.3.5a)

![mod-global-scaling-loot](https://raw.githubusercontent.com/mama128/mod-global-scaling/main/Banner.png)

**Standalone companion module for [`mod-global-scaling`](https://github.com/mama128/mod-global-scaling) (AzerothCore 3.3.5a).**

`mod-global-scaling-loot` dynamically enriches scaled PvE content with level-appropriate equipment drops, native Group/Raid loot roll support, optional boss emblems/badges, spec-aware quest equipment rewards, optional native low-level gear cleanup, and customizable donor loot overrides — **100% in server RAM, with zero SQL modifications and zero client patches**.

> **Zero Hard Dependency:** While designed specifically as the loot companion to `mod-global-scaling`, this module compiles and runs completely independently. It automatically detects scaled creatures by comparing their live level against their native `creature_template` max level, and optionally reads `mod-global-scaling`'s live settings (`GlobalScaling.Enable`, `BaseLevel`, `ExcludedMaps`, `ForceBossCreatures`) via `sConfigMgr`.

> **Want to scale enemy levels, stats, quest XP, and loot money across Vanilla, TBC, and WotLK?** Check out **[mod-global-scaling](https://github.com/mama128/mod-global-scaling)**.
>
> **Want to customize boss encounters beyond levels and stats, such as CC immunity for Vanilla bosses?** Check out **[mod-epic-bosses](https://github.com/mama128/mod-epic-bosses)**.

> 📋 **Recent Changes:** See [CHANGELOG.md](CHANGELOG.md) for the full version history.

---

## 🛡️ Non-Intrusive & Safe In-Memory Architecture

- **Zero Database or Client Modifications:** Everything runs in server memory using read-only startup queries against your existing loot tables. Nothing is written to SQL (`creature_loot_template`, `item_template`, etc.) and no client `.dbc` / MPQ patch is required.
- **Native Group & Raid Roll Integration:** Creature loot injection and optional native gear cleanup run post-kill on the map thread *before* `Player::SendLoot`, allowing AzerothCore's native **Group Loot**, **Need Before Greed**, **Master Loot**, and **2-hour BoP group trade window** to process scaled drops automatically (including with `mod-playerbots`).
- **Hot-Reload & Full Reversibility:** Disabling the module or adjusting `mod_global_scaling_loot.conf` via `.reload config` takes effect cleanly without leaving any trace in your database.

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
<summary><strong>2. Dynamic Overworld, Dungeon & Raid Scaling</strong></summary>

- **Level-Bracket Matching:** Drops scale dynamically to `[ScaledLevel - LevelRange .. ScaledLevel]` (e.g., a Durotar boar scaled to Lv 40 rolls Lv 36–40 BoE gear; scaled to Lv 72, it rolls Lv 68–72 gear).
- **Native Mob Protection (`MinLevelDelta`):** Prevents native high-level mobs (e.g., Lv 80 Northrend mobs) from receiving unintended double drops.
- **Per-Difficulty Anti-Farm Controls:** Separate configuration blocks for **Overworld**, **Dungeon Normal**, **Dungeon Heroic**, **Raid Normal**, and **Raid Heroic** — each with its own `PoolMode`, `MinLevel`/`MaxLevel`, `MinIlvl`/`MaxIlvl`, `AllowEpic`, and per-rank drop chances.
- **Custom Raid Progression (`Instance.MapOverrides`):** Define per-map `MinIlvl` / `MaxIlvl` tiers to build an authentic progression ladder across scaled Classic and TBC raids (e.g., MC iLvl 200–213 → BWL iLvl 213–226 → AQ40 iLvl 226–232).
- **Optional Native Low-Level Equipment Removal:** Independently toggle `Overworld.RemoveNativeEquipment`, `Dungeon.RemoveNativeEquipment`, and `Raid.RemoveNativeEquipment` (plus `RemoveNativeEquipment.OnlyIfBonusDropped`) to strip outdated native weapons/armor from scaled corpses while always preserving quest items, legendaries, mounts, recipes, reagents, junk, emblems, and money.

</details>

<details>
<summary><strong>3. Boss Emblems & Badges per Instance / Raid (<code>BossEmblems.List</code>)</strong></summary>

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
<summary><strong>4. Spec-Aware Scaled Quest Equipment Rewards</strong></summary>

When turning in a lower-level quest that rewards equipment (chosen or fixed), the module grants a bonus world-drop item that **strictly matches**:
- **Item Class & SubClass** (Cloth, Leather, Mail, Plate, exact Weapon type)
- **Equipment Slot** (normalizes `INVTYPE_ROBE` with `INVTYPE_CHEST`)
- **Item Quality** (Poor/Grey, Common/White, Uncommon/Green, Rare/Blue, Epic/Purple — individually toggleable)
- **Active Class & Talent Spec Filtering (`Quest.PreferSpecStats = 1`):** Automatically detects the player's active role (**Tank Str/Agi**, **Healer**, **Melee Str/Agi**, **Ranged Agi**, or **Caster DPS**) from their active talent tree (including Dual Spec), DK Frost Presence / Defense gear, or Druid Bear Form. Prioritizes items with compatible fixed stats or On-Equip/On-Use effects (e.g., rings, necks, trinkets), and re-rolls `RandomProperty` / `RandomSuffix` enchantments up to 40 times so random green gear lands on a spec-appropriate suffix.
- **Closest Level At or Below Player Level:** Respects `MinPlayerLevel` / `MaxPlayerLevel` (default `1–79`) and `MinLevelDelta` (default `3`) to avoid cluttering native same-level or Lv 80 quests, checks faction/class usability flags, and automatically mails the reward via in-game mail (`MailDraft`) if bags are full.

</details>

<details>
<summary><strong>5. Donor Creature & Chest Overrides (Bypass System)</strong></summary>

- **Creature-to-Creature Overrides (`CreatureOverrides.List`):** Let any specific scaled creature also roll loot from a higher-level donor creature (e.g., Durotar Mottled Boar rolling Borean Tundra Mammoth gear). **Bypasses** dynamic Overworld/Dungeon/Raid caps while keeping an optional `LiveLevel >= DonorMinLevel` safety check.
- **Chest-to-Chest Overrides (`ChestOverrides.List`):** Supports multi-tier `MinLevel` rules on the same chest (automatically picking the highest tier satisfied by the opening player), protected by **4 anti-abuse safeguards**:
  1. Player level `>= MinLevel`, plus active `GlobalScaling.BaseLevel >= MinLevel` via `sConfigMgr` (when `FollowPlayer` is off).
  2. No living hostile creatures within `HostileCheckRadius` (default 25 yd) — prevents stealth/ninja-looting without clearing scaled guards.
  3. Player must be out of combat.
  4. Automatically disabled if scaling is turned off or the map is in `ExcludedMaps`.

</details>

---

## ⚠️ Important Notes & Loot Behavior

<details>
<summary><strong>Click to view native loot behavior, group rolls & emblem notes</strong></summary>

- **Additive by Default (Optional Cleanup):** By default (`RemoveNativeEquipment = 0`), scaled equipment drops, quest rewards, and donor overrides are **added alongside** each creature's original Blizzard loot table (so native low-level weapons/armor remain visible). Enable `GlobalScalingLoot.{Overworld|Dungeon|Raid}.RemoveNativeEquipment = 1` if you want outdated native gear stripped automatically on scaled creatures.
- **Group & Raid Rolls:** Because creature loot is processed right after death (before the corpse is opened), bonus scaled items participate in AzerothCore's native **Group Loot / Need Before Greed / Master Loot** roll windows and 2-hour BoP group trading. For **Chests** with `groupLootRules`, donor items above the group threshold also trigger rolls when the native chest did not already start a roll.
- **Boss Emblems Delivery:** Emblems configured in `BossEmblems.List` are awarded directly to every eligible group/raid member in range (mirroring WotLK's automatic currency looting) so they appear immediately in the Currency tab without cluttering group roll windows.

</details>

---

## 🛠️ In-Game Commands (`.gsloot`)

<details>
<summary><strong>Click to view all <code>.gsloot</code> commands</strong></summary>

| Command | Permission | Description |
| :--- | :--- | :--- |
| `.gsloot info` | Player | Displays module status, active sections, your detected Quest Spec archetype, `RemoveNativeEquipment` toggles, `BossEmblems` & override counts, and RAM pool sizes by quality. |
| `.gsloot status` | Player | Inspects the selected creature's native max level, live level, scaling delta, configured donor overrides, and active `BossEmblems` rules on the current map. |
| `.gsloot test <level> [pool] [quality]` | Admin | Simulates a dynamic equipment roll without killing a mob (e.g., `.gsloot test 40 overworld green`, `.gsloot test 80 raid epic`). |
| `.gsloot rebuild` | Admin | Rebuilds the in-memory Overworld, Dungeon, and Raid equipment pools on the fly. |

</details>

---

## ⚙️ Configuration Examples

<details>
<summary><strong>Click to view configuration examples (Anti-Farm, Raid Tiers, Boss Emblems, Native Cleanup & Overrides)</strong></summary>

### Prevent Lv 80 Farming in Normal Dungeons
```ini
GlobalScalingLoot.Dungeon.Normal.MaxLevel  = 79
GlobalScalingLoot.Dungeon.Normal.MaxIlvl   = 187
GlobalScalingLoot.Dungeon.Normal.AllowEpic = 0
```

### Strip Outdated Native Gear in Scaled Dungeons & Raids
```ini
GlobalScalingLoot.Overworld.RemoveNativeEquipment          = 0
GlobalScalingLoot.Dungeon.RemoveNativeEquipment            = 1
GlobalScalingLoot.Raid.RemoveNativeEquipment               = 1
GlobalScalingLoot.RemoveNativeEquipment.OnlyIfBonusDropped = 0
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

## ⚙️ Installation & Usage

1. Clone this repository into your AzerothCore `modules/` directory:
   ```bash
   cd /path/to/azerothcore-wotlk/modules
   git clone https://github.com/mama128/mod-global-scaling-loot.git mod-global-scaling-loot
   ```
2. Re-run **CMake** (Configure & Generate) — AzerothCore auto-discovers `src/` and `conf/` automatically without requiring a local `CMakeLists.txt`.
3. Compile `worldserver`.
4. Copy `mod_global_scaling_loot.conf.dist` to `mod_global_scaling_loot.conf` in your server's `configs/modules/` directory and customize to your liking.
5. Start `worldserver` and verify the startup log:
   ```text
   mod-global-scaling-loot: Built RAM pools -> Overworld BoE (...) | Dungeon (...) | Raid (...)
   ```

> **Hot-Reloading:** Most configuration options support live `.reload config` in-game. If you edit global pool filters (`Filter.*` or `ExcludedItems`), run `.gsloot rebuild` to refresh the RAM pools without restarting.

---

## Compatibility & License

- **Core:** AzerothCore WotLK 3.3.5a (modern `creature.id` DB schema)
- **Companion:** [`mod-global-scaling`](https://github.com/mama128/mod-global-scaling) (optional but recommended)
- **Compatible with:** `mod-playerbots`, solo play, and native Group / Need Before Greed / Master Loot systems
- **License:** GNU AGPL v3
