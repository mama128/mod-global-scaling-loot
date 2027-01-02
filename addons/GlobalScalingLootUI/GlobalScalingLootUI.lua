--------------------------------------------------------------------------------
-- GlobalScalingLootUI (WoW 3.3.5a Companion Addon for mod-global-scaling-loot v2.1.0)
-- Zero MPQ / Zero SQL - Real-time sync via CHAT_MSG_ADDON (prefix "GSL")
--------------------------------------------------------------------------------

local ADDON_NAME   = "GlobalScalingLootUI"
local ADDON_PREFIX = "GSL"

local SPEC_LIST = {
    { id = 0, key = "auto",      label = "Auto (Active Spec)", short = "Auto (Active)", color = "|cff00ccff" },
    { id = 1, key = "any",       label = "Any (Unfiltered)",   short = "Any Stats",     color = "|cffcccccc" },
    { id = 2, key = "melee_str", label = "Melee (Strength)",   short = "Melee (Str)",   color = "|cffff7d0a" },
    { id = 3, key = "tank_str",  label = "Tank (Strength)",    short = "Tank (Str)",    color = "|cffc79c6e" },
    { id = 4, key = "melee_agi", label = "Melee (Agility)",    short = "Melee (Agi)",   color = "|cfffff569" },
    { id = 5, key = "tank_agi",  label = "Tank (Agility)",     short = "Tank (Agi)",    color = "|cffabd473" },
    { id = 6, key = "ranged",    label = "Ranged (Agility)",   short = "Ranged (Agi)",  color = "|cffabd473" },
    { id = 7, key = "caster",    label = "Caster DPS",         short = "Caster DPS",    color = "|cff69ccf0" },
    { id = 8, key = "healer",    label = "Healer",             short = "Healer",        color = "|cff40ff80" },
}

local CLASS_RECOMMENDED_SPECS = {
    WARRIOR     = { [2] = true, [3] = true },
    PALADIN     = { [2] = true, [3] = true, [8] = true },
    HUNTER      = { [6] = true },
    ROGUE       = { [4] = true },
    PRIEST      = { [7] = true, [8] = true },
    DEATHKNIGHT = { [2] = true, [3] = true },
    SHAMAN      = { [4] = true, [7] = true, [8] = true },
    MAGE        = { [7] = true },
    WARLOCK     = { [7] = true },
    DRUID       = { [4] = true, [5] = true, [7] = true, [8] = true },
}

local ENV_LABELS = {
    [0] = "Overworld",
    [1] = "Dungeon",
    [2] = "Raid",
    [3] = "Battleground / Arena",
}

local POOL_LABELS = {
    [0] = "Disabled",
    [1] = "Overworld BoE",
    [2] = "Dungeon Pool",
    [3] = "Raid Pool",
    [4] = "Dungeon + Raid",
    [5] = "All Pools",
}

local PLOOT_LABELS = {
    [0] = "Shared Corpse Loot",
    [1] = "Personal Loot (On Kill)",
    [2] = "Personal Loot (On Corpse Click)",
}

local ARMOR_FILTER_LABELS = {
    [0] = "Any Armor Type",
    [1] = "All Wearable Armor",
    [2] = "Primary Armor Only",
}

local TIMER_START_LABELS = {
    [0] = "Manual Start Only",
    [1] = "Auto on First Combat",
    [2] = "Auto on Instance Enter",
}

local QUALITY_LABELS = {
    [0] = "Poor (Grey)+",
    [1] = "Common (White)+",
    [2] = "Uncommon (Green)+",
    [3] = "Rare (Blue)+",
    [4] = "Epic Only",
}

local MEDAL_INFO = {
    [0] = { label = "Expired", color = "|cffff4444", r = 0.90, g = 0.25, b = 0.25 },
    [1] = { label = "Bronze",  color = "|cffcd7f32", r = 0.80, g = 0.50, b = 0.20 },
    [2] = { label = "Silver",  color = "|cffd8e2eb", r = 0.82, g = 0.86, b = 0.92 },
    [3] = { label = "Gold",    color = "|cffffd700", r = 1.00, g = 0.84, b = 0.00 },
}

local TOAST_SOURCES = {
    PERSONAL     = { label = "Personal Loot",  cat = "PERSONAL", r = 0.20, g = 0.85, b = 1.00 },
    QUEST        = { label = "Scaled Quest",   cat = "QUEST",    r = 1.00, g = 0.82, b = 0.20 },
    EMBLEM       = { label = "Boss Emblem",    cat = "EMBLEM",   r = 1.00, g = 0.72, b = 0.15 },
    TIMER_GOLD   = { label = "Timer: Gold",    cat = "TIMER",    r = 1.00, g = 0.84, b = 0.00 },
    TIMER_SILVER = { label = "Timer: Silver",  cat = "TIMER",    r = 0.82, g = 0.86, b = 0.92 },
    TIMER_BRONZE = { label = "Timer: Bronze",  cat = "TIMER",    r = 0.80, g = 0.50, b = 0.20 },
    DEMO         = { label = "Preview Toast",  cat = "TIMER",    r = 0.40, g = 1.00, b = 0.60 },
}

local DEFAULT_DB = {
    showMinimap     = true,
    minimapAngle    = 225,
    showToasts      = true,
    playSounds      = true,
    showUnitTooltip = true,
    showEnvBanner   = true,
    autoTargetSync  = true,
    lockTimerHUD    = false,
    timerPoint      = { "TOPRIGHT", "UIParent", "TOPRIGHT", -220, -140 },
    panelPoint      = { "CENTER",   "UIParent", "CENTER",   0,    0    },
    toastPoint      = { "TOP",      "UIParent", "TOP",      0,    -130 },
}

local DEFAULT_CHAR_DB = {
    savedLootSpec = "auto",
}

local GSL = {
    synced  = false,
    isAdmin = false,
    spec = {
        overrideId    = 0,
        overrideLabel = "Auto (Active Spec)",
        detectedLabel = "Unknown",
        blpBonusPct   = 0,
    },
    env = {
        mapId      = 0,
        diff       = 0,
        envType    = 0,
        pMode      = 0,
        minIlvl    = 0,
        maxIlvl    = 200,
        allowEpic  = false,
        embId      = 0,
        embCnt     = 0,
        isExcluded = false,
    },
    cfg = {
        enable       = true,
        owEnable     = true,  owMaxIlvl = 200, owMaxItems = 1,
        remOW        = false, remDun = false, remRaid = false, remOnlyBonus = false, remMinQual = 0,
        questEnable  = true,  questMaxLvl = 79, questMaxIlvl = 200, questSpec = true, questEpic = false,
        embEnable    = true,  embSkip = true, creatureOv = true, chestOv = true,
        dn = { on = true, minI = 0,   maxI = 187, epic = false, bMax = 1 },
        dh = { on = true, minI = 187, maxI = 200, epic = true,  bMax = 1 },
        rn = { on = true, minI = 200, maxI = 226, epic = true,  bMax = 2 },
        rh = { on = true, minI = 213, maxI = 245, epic = true,  bMax = 2 },
        plMode       = 0, plOW = false, plDun = true, plRaid = true, plBossOnly = true, plSolo = false,
        plArmor      = 1, plWeapons = true, plSpec = true, plNoDup = true, plBlp = true, plBlpStep = 10,
        plMult       = 1.0, plMax = 1,
        gqdOn        = false, gqdOW = true, gqdDun = true, gqdRaid = false,
        tmOn         = false, tmStart = 1, tmDun = true, tmRaid = true, tmReqScaled = true,
        tmMult       = 1.0, tmBossPct = 100, tmDeathPen = 0, tmIgnoreBots = true,
        tmGoldEpic   = true, tmUsePLoot = true, tmRewardBots = false,
        tmGoldEmb    = 3, tmGoldGear = 2, tmSilverEmb = 2, tmSilverGear = 1, tmBronzeEmb = 1, tmBronzeGear = 0,
    },
    target = {
        valid      = false,
        entry      = 0,
        isBoss     = false,
        isExcluded = false,
        eligible   = false,
        nativeMax  = 0,
        liveLvl    = 0,
        delta      = 0,
        poolMode   = 0,
        minIlvl    = 0,
        maxIlvl    = 200,
        cU         = 0,
        cR         = 0,
        cE         = 0,
        embId      = 0,
        embCnt     = 0,
        coCnt      = 0,
        name       = "",
    },
    timer = {
        active         = false,
        finished       = false,
        demo           = false,
        mapId          = 0,
        zoneName       = "",
        baseElapsed    = 0,
        syncTimestamp  = 0,
        goldSec        = 0,
        silverSec      = 0,
        bronzeSec      = 0,
        bossKilled     = 0,
        reqBosses      = 1,
        trashKilled    = 0,
        reqTrash       = 0,
        deaths         = 0,
        penaltySec     = 0,
        curTier        = 3,
        endMedal       = 0,
        endElapsed     = 0,
        endEmblems     = 0,
        endGearRolls   = 0,
        endHideAt      = 0,
    },
    history          = {},
    histFilter       = "ALL",
    pendingToasts    = {},
    lastEnvMapId     = -1,
    lastTargetGuid   = "",
    appliedSavedSpec = false,
}

local UI = {}

--------------------------------------------------------------------------------
-- Utility helpers (WoW 3.3.5a Lua 5.1 safe)
--------------------------------------------------------------------------------

local function PrintMsg(msg)
    DEFAULT_CHAT_FRAME:AddMessage("|cff00ccff[Global Scaling Loot]|r " .. tostring(msg))
end

local function SafePlaySound(soundName)
    if GlobalScalingLootUIDB and GlobalScalingLootUIDB.playSounds and soundName then
        pcall(PlaySound, soundName)
    end
end

local function FormatTime(sec)
    sec = math.max(0, math.floor(tonumber(sec) or 0))
    local h = math.floor(sec / 3600)
    local m = math.floor((sec % 3600) / 60)
    local s = sec % 60
    if h > 0 then return string.format("%d:%02d:%02d", h, m, s) end
    return string.format("%02d:%02d", m, s)
end

local function SendServerCmd(cmd)
    if not cmd or cmd == "" then return end
    SendChatMessage(cmd, "SAY")
end

local function ParseInputNumber(editBox, minVal, maxVal, isInt)
    local raw = (editBox and editBox:GetText()) or ""
    raw = string.gsub(raw, ",", ".")
    raw = string.gsub(raw, "^%s*(.-)%s*$", "%1")
    local num = tonumber(raw)
    if not num then return nil end
    if isInt then num = math.floor(num + 0.5) end
    if minVal and num < minVal then num = minVal end
    if maxVal and num > maxVal then num = maxVal end
    return num
end

local function SyncEditBoxText(eb, text)
    if eb and not eb:HasFocus() then
        eb:SetText(tostring(text))
    end
end

local function CreateNumericBox(parent, name, width, maxLetters, onSubmit)
    local eb = CreateFrame("EditBox", name, parent, "InputBoxTemplate")
    eb:SetSize(width, 20)
    eb:SetAutoFocus(false)
    eb:SetMaxLetters(maxLetters or 6)
    eb:SetScript("OnEscapePressed", function(self) self:ClearFocus() end)
    eb:SetScript("OnEnterPressed", function(self)
        self:ClearFocus()
        if onSubmit then onSubmit(self) end
    end)
    return eb
end

local function FormatToggleBtn(btn, label, isOn)
    if not btn then return end
    if isOn then btn:SetText(label .. ": |cff40ff80ON|r")
    else btn:SetText(label .. ": |cff999999OFF|r") end
end

local function GetDiffLabel(envType, diff)
    if envType == 1 then return (diff == 1) and "Heroic" or "Normal"
    elseif envType == 2 then
        if diff == 0 then return "10 Normal"
        elseif diff == 1 then return "25 Normal"
        elseif diff == 2 then return "10 Heroic"
        elseif diff == 3 then return "25 Heroic"
        end
    end
    return ""
end

local function FindSpecById(id)
    for _, sp in ipairs(SPEC_LIST) do
        if sp.id == id then return sp end
    end
    return SPEC_LIST[1]
end

local function ApplyBackdrop(frame, bgAlpha, borderR, borderG, borderB)
    frame:SetBackdrop({
        bgFile   = "Interface\\DialogFrame\\UI-DialogBox-Background",
        edgeFile = "Interface\\Tooltips\\UI-Tooltip-Border",
        tile     = true,
        tileSize = 16,
        edgeSize = 14,
        insets   = { left = 3, right = 3, top = 3, bottom = 3 },
    })
    frame:SetBackdropColor(0.06, 0.08, 0.11, bgAlpha or 0.92)
    frame:SetBackdropBorderColor(borderR or 0.35, borderG or 0.65, borderB or 0.85, 0.90)
end

local scanTooltip = CreateFrame("GameTooltip", "GSL_ItemScanTooltip", UIParent, "GameTooltipTemplate")
scanTooltip:SetOwner(UIParent, "ANCHOR_NONE")

local function RequestItemCache(itemId)
    if itemId and itemId > 0 then
        scanTooltip:ClearLines()
        scanTooltip:SetHyperlink("item:" .. tostring(itemId) .. ":0:0:0:0:0:0:0")
    end
end

-- Forward declarations
local RefreshPanelUI
local RefreshTimerHUD
local RefreshHistoryUI
local ShowEnvBanner
local QueueLootToast
local UpdateMinimapPosition
local RefreshBlizzOptionsPanel
local SelectTab

--------------------------------------------------------------------------------
-- 1. Movable Timed Instance Run HUD (Gold / Silver / Bronze)
--------------------------------------------------------------------------------

local timerHUD = CreateFrame("Frame", "GSL_TimerHUD", UIParent)
timerHUD:SetSize(260, 138)
timerHUD:SetPoint("TOPRIGHT", UIParent, "TOPRIGHT", -220, -140)
timerHUD:SetFrameStrata("MEDIUM")
timerHUD:SetClampedToScreen(true)
timerHUD:EnableMouse(true)
timerHUD:SetMovable(true)
timerHUD:RegisterForDrag("LeftButton")
ApplyBackdrop(timerHUD, 0.90, 1.0, 0.84, 0.0)
timerHUD:Hide()

timerHUD:SetScript("OnDragStart", function(self)
    if GlobalScalingLootUIDB and GlobalScalingLootUIDB.lockTimerHUD then return end
    self:StartMoving()
end)

timerHUD:SetScript("OnDragStop", function(self)
    self:StopMovingOrSizing()
    local pt, _, relPt, x, y = self:GetPoint()
    if GlobalScalingLootUIDB then
        GlobalScalingLootUIDB.timerPoint = { pt, "UIParent", relPt, math.floor(x + 0.5), math.floor(y + 0.5) }
    end
end)

do
    UI.hudTitle = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    UI.hudTitle:SetPoint("TOPLEFT", 10, -8)
    UI.hudTitle:SetPoint("TOPRIGHT", -26, -8)
    UI.hudTitle:SetJustifyH("LEFT")
    UI.hudTitle:SetText("Timed Instance Run")

    local hudCloseBtn = CreateFrame("Button", nil, timerHUD, "UIPanelCloseButton")
    hudCloseBtn:SetSize(20, 20)
    hudCloseBtn:SetPoint("TOPRIGHT", -2, -2)
    hudCloseBtn:SetScript("OnClick", function() timerHUD:Hide() end)

    UI.hudTierText = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontHighlightLarge")
    UI.hudTierText:SetPoint("TOPLEFT", 10, -25)

    UI.hudTimeText = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontHighlightLarge")
    UI.hudTimeText:SetPoint("TOPRIGHT", -10, -25)
    UI.hudTimeText:SetJustifyH("RIGHT")

    local hudBarBG = CreateFrame("Frame", nil, timerHUD)
    hudBarBG:SetPoint("TOPLEFT", 10, -48)
    hudBarBG:SetPoint("TOPRIGHT", -10, -48)
    hudBarBG:SetHeight(15)
    hudBarBG:SetBackdrop({
        bgFile   = "Interface\\Buttons\\WHITE8x8",
        edgeFile = "Interface\\Tooltips\\UI-Tooltip-Border",
        tile     = false,
        edgeSize = 8,
        insets   = { left = 1, right = 1, top = 1, bottom = 1 },
    })
    hudBarBG:SetBackdropColor(0.08, 0.08, 0.08, 0.95)
    hudBarBG:SetBackdropBorderColor(0.35, 0.35, 0.35, 0.90)

    UI.hudBar = CreateFrame("StatusBar", nil, hudBarBG)
    UI.hudBar:SetPoint("TOPLEFT", 2, -2)
    UI.hudBar:SetPoint("BOTTOMRIGHT", -2, 2)
    UI.hudBar:SetStatusBarTexture("Interface\\TargetingFrame\\UI-StatusBar")
    UI.hudBar:SetMinMaxValues(0, 1)
    UI.hudBar:SetValue(1)

    UI.hudBarText = UI.hudBar:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    UI.hudBarText:SetPoint("CENTER", 0, 0)

    UI.hudLimitsText = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontNormalSmall")
    UI.hudLimitsText:SetPoint("TOPLEFT", 10, -68)
    UI.hudLimitsText:SetPoint("TOPRIGHT", -10, -68)
    UI.hudLimitsText:SetJustifyH("LEFT")

    UI.hudProgressText = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    UI.hudProgressText:SetPoint("TOPLEFT", 10, -84)
    UI.hudProgressText:SetPoint("TOPRIGHT", -10, -84)
    UI.hudProgressText:SetJustifyH("LEFT")

    UI.hudDeathsText = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontNormalSmall")
    UI.hudDeathsText:SetPoint("TOPLEFT", 10, -100)
    UI.hudDeathsText:SetPoint("TOPRIGHT", -10, -100)
    UI.hudDeathsText:SetJustifyH("LEFT")

    UI.hudStopBtn = CreateFrame("Button", nil, timerHUD, "UIPanelButtonTemplate")
    UI.hudStopBtn:SetSize(64, 19)
    UI.hudStopBtn:SetPoint("BOTTOMRIGHT", -8, 7)
    UI.hudStopBtn:SetText("Stop")
    UI.hudStopBtn:SetScript("OnClick", function()
        if GSL.timer.demo then
            GSL.timer.active = false; GSL.timer.finished = false; GSL.timer.demo = false
            timerHUD:Hide()
        else
            SendServerCmd(".gsloot timer stop")
        end
    end)

    UI.hudStatusBtn = CreateFrame("Button", nil, timerHUD, "UIPanelButtonTemplate")
    UI.hudStatusBtn:SetSize(64, 19)
    UI.hudStatusBtn:SetPoint("RIGHT", UI.hudStopBtn, "LEFT", -4, 0)
    UI.hudStatusBtn:SetText("Status")
    UI.hudStatusBtn:SetScript("OnClick", function() SendServerCmd(".gsloot timer status") end)
end

local function GetCurrentTimerElapsed()
    if not GSL.timer.active then return GSL.timer.endElapsed or 0 end
    local delta = math.max(0, math.floor(GetTime() - (GSL.timer.syncTimestamp or GetTime())))
    return (GSL.timer.baseElapsed or 0) + delta
end

local function ComputeClientTier(elapsed, gSec, sSec, bSec)
    if gSec > 0 and elapsed <= gSec then
        return 3, (gSec - elapsed), gSec
    elseif sSec > 0 and elapsed <= sSec then
        local span = (gSec > 0 and sSec > gSec) and (sSec - gSec) or sSec
        return 2, (sSec - elapsed), span
    elseif bSec > 0 and elapsed <= bSec then
        local prev = (sSec > 0) and sSec or gSec
        local span = (prev > 0 and bSec > prev) and (bSec - prev) or bSec
        return 1, (bSec - elapsed), span
    end
    return 0, 0, 1
end

RefreshTimerHUD = function()
    local t = GSL.timer
    if not t.active and not t.finished then timerHUD:Hide(); return end

    timerHUD:Show()
    local zone = (t.zoneName and t.zoneName ~= "") and t.zoneName or (GetRealZoneText() or "Instance")
    UI.hudTitle:SetText("|cffffffff" .. zone .. "|r" .. (t.demo and " |cff88ff88(Preview)|r" or ""))

    if t.finished then
        local mInfo = MEDAL_INFO[t.endMedal] or MEDAL_INFO[0]
        timerHUD:SetBackdropBorderColor(mInfo.r, mInfo.g, mInfo.b, 0.95)
        UI.hudTierText:SetText(mInfo.color .. mInfo.label .. "|r")
        UI.hudTimeText:SetText(FormatTime(t.endElapsed))
        UI.hudBar:SetMinMaxValues(0, 1)
        UI.hudBar:SetValue(t.endMedal > 0 and 1 or 0)
        UI.hudBar:SetStatusBarColor(mInfo.r, mInfo.g, mInfo.b)
        UI.hudBarText:SetText(t.endMedal > 0 and "Run Completed!" or "Time Expired")
        UI.hudLimitsText:SetText(string.format("|cffccccccDeaths: %d|r", t.deaths or 0))
        if t.endMedal > 0 then
            UI.hudProgressText:SetText(string.format("|cff40ff80Bonus: +%d Emblem(s), +%d Gear Roll(s)|r", t.endEmblems or 0, t.endGearRolls or 0))
        else
            UI.hudProgressText:SetText("|cffff6666No bonus medal earned.|r")
        end
        UI.hudDeathsText:SetText("|cff999999Click X to dismiss.|r")
        UI.hudStopBtn:Hide(); UI.hudStatusBtn:Hide()
        return
    end

    UI.hudStopBtn:Show(); UI.hudStatusBtn:Show()

    local elapsed = GetCurrentTimerElapsed()
    local tier, remSec, spanSec = ComputeClientTier(elapsed, t.goldSec, t.silverSec, t.bronzeSec)
    local mInfo = MEDAL_INFO[tier] or MEDAL_INFO[0]

    timerHUD:SetBackdropBorderColor(mInfo.r, mInfo.g, mInfo.b, 0.95)
    UI.hudTierText:SetText(mInfo.color .. mInfo.label .. "|r")
    UI.hudTimeText:SetText(FormatTime(elapsed))

    UI.hudBar:SetMinMaxValues(0, math.max(1, spanSec))
    UI.hudBar:SetValue(math.max(0, math.min(spanSec, remSec)))
    UI.hudBar:SetStatusBarColor(mInfo.r, mInfo.g, mInfo.b)
    UI.hudBarText:SetText(tier > 0 and ("-" .. FormatTime(remSec) .. " (" .. mInfo.label .. ")") or "Expired")

    local parts = {}
    if t.goldSec > 0   then table.insert(parts, "|cffffd700Gold "   .. FormatTime(t.goldSec)   .. "|r") end
    if t.silverSec > 0 then table.insert(parts, "|cffd8e2ebSilver " .. FormatTime(t.silverSec) .. "|r") end
    if t.bronzeSec > 0 then table.insert(parts, "|cffcd7f32Bronze " .. FormatTime(t.bronzeSec) .. "|r") end
    UI.hudLimitsText:SetText(table.concat(parts, "  "))

    local prog = string.format("Bosses: |cff00ff88%d / %d|r", t.bossKilled or 0, t.reqBosses or 1)
    if (t.reqTrash or 0) > 0 then
        prog = prog .. string.format("   Trash: |cff66ccff%d / %d|r", t.trashKilled or 0, t.reqTrash or 0)
    end
    UI.hudProgressText:SetText(prog)

    if (t.deaths or 0) > 0 then
        local penStr = (t.penaltySec or 0) > 0 and string.format(" (+%ds)", t.penaltySec) or ""
        UI.hudDeathsText:SetText(string.format("|cffff6666Deaths: %d%s|r", t.deaths, penStr))
    else
        UI.hudDeathsText:SetText("|cff88aa99Deaths: 0|r")
    end
end

--------------------------------------------------------------------------------
-- 2. Clickable Loot Toasts (Personal Loot, Scaled Quests, Boss Emblems, Timer)
--------------------------------------------------------------------------------

local MAX_TOASTS = 3
local TOAST_DURATION = 6.5
local toastAnchor = CreateFrame("Frame", "GSL_ToastAnchor", UIParent)
toastAnchor:SetSize(290, 20)
toastAnchor:SetPoint("TOP", UIParent, "TOP", 0, -130)

local toastFrames = {}

local function LayoutToasts()
    local shown = 0
    for i = 1, MAX_TOASTS do
        local f = toastFrames[i]
        if f and f:IsShown() then
            f:ClearAllPoints()
            f:SetPoint("TOP", toastAnchor, "TOP", 0, -(shown * 60))
            shown = shown + 1
        end
    end
end

for i = 1, MAX_TOASTS do
    local f = CreateFrame("Button", "GSL_LootToast" .. i, UIParent)
    f:SetSize(290, 52)
    f:SetFrameStrata("HIGH")
    f:EnableMouse(true)
    ApplyBackdrop(f, 0.94, 0.4, 0.8, 1.0)
    f:Hide()

    local icon = f:CreateTexture(nil, "ARTWORK")
    icon:SetSize(36, 36)
    icon:SetPoint("LEFT", 8, 0)
    f.icon = icon

    local srcText = f:CreateFontString(nil, "OVERLAY", "GameFontNormalSmall")
    srcText:SetPoint("TOPLEFT", icon, "TOPRIGHT", 8, -2)
    srcText:SetPoint("RIGHT", -8, 0)
    srcText:SetJustifyH("LEFT")
    f.srcText = srcText

    local itemText = f:CreateFontString(nil, "OVERLAY", "GameFontHighlight")
    itemText:SetPoint("BOTTOMLEFT", icon, "BOTTOMRIGHT", 8, 3)
    itemText:SetPoint("RIGHT", -8, 0)
    itemText:SetJustifyH("LEFT")
    f.itemText = itemText

    f:SetScript("OnEnter", function(self)
        if self.itemLink then
            GameTooltip:SetOwner(self, "ANCHOR_RIGHT")
            GameTooltip:SetHyperlink(self.itemLink)
            GameTooltip:Show()
        end
    end)
    f:SetScript("OnLeave", function() GameTooltip:Hide() end)
    f:SetScript("OnClick", function(self, button)
        if button == "LeftButton" and IsShiftKeyDown() and self.itemLink then ChatEdit_InsertLink(self.itemLink)
        elseif button == "RightButton" then self:Hide(); LayoutToasts() end
    end)
    toastFrames[i] = f
end

local function DisplayToastNow(sourceTag, itemId, count, itemName, itemLink, itemQuality, itemTexture)
    local srcInfo = TOAST_SOURCES[sourceTag] or { label = sourceTag or "Bonus Loot", cat = "PERSONAL", r = 0.25, g = 0.85, b = 1.0 }
    local r, g, b = GetItemQualityColor(itemQuality or 1)

    table.insert(GSL.history, 1, {
        time    = date("%H:%M:%S"),
        source  = srcInfo.label,
        cat     = srcInfo.cat or "PERSONAL",
        itemId  = itemId,
        count   = count or 1,
        link    = itemLink,
        name    = itemName,
        texture = itemTexture,
    })
    if #GSL.history > 50 then table.remove(GSL.history) end
    if RefreshHistoryUI then RefreshHistoryUI() end

    if not GlobalScalingLootUIDB or not GlobalScalingLootUIDB.showToasts then return end

    local slot, oldestTime = nil, nil
    for i = 1, MAX_TOASTS do
        local f = toastFrames[i]
        if not f:IsShown() then slot = f; break end
        if not oldestTime or (f.expireAt or 0) < oldestTime then oldestTime = f.expireAt or 0; slot = f end
    end
    if not slot then return end

    slot.itemLink = itemLink
    slot.expireAt = GetTime() + TOAST_DURATION
    slot.icon:SetTexture(itemTexture or "Interface\\Icons\\INV_Misc_QuestionMark")
    slot.srcText:SetText(srcInfo.label)
    slot.srcText:SetTextColor(srcInfo.r, srcInfo.g, srcInfo.b)

    local countSuffix = (count and count > 1) and (" x" .. tostring(count)) or ""
    slot.itemText:SetText((itemName or ("Item #" .. tostring(itemId))) .. countSuffix)
    slot.itemText:SetTextColor(r, g, b)
    slot:SetBackdropBorderColor(r, g, b, 0.95)
    slot:SetAlpha(1.0)
    slot:Show()

    LayoutToasts()
    SafePlaySound("LOOTWINDOWCOINSOUND")
end

QueueLootToast = function(sourceTag, itemId, count)
    itemId = tonumber(itemId) or 0
    count  = tonumber(count) or 1
    if itemId <= 0 then return end

    local name, link, quality, _, _, _, _, _, _, texture = GetItemInfo(itemId)
    if name and link then
        DisplayToastNow(sourceTag, itemId, count, name, link, quality, texture)
    else
        RequestItemCache(itemId)
        table.insert(GSL.pendingToasts, { sourceTag = sourceTag, itemId = itemId, count = count, deadline = GetTime() + 3.0 })
    end
end

--------------------------------------------------------------------------------
-- 3. Discreet Instance Entry Rules Banner
--------------------------------------------------------------------------------

local envBanner = CreateFrame("Frame", "GSL_EnvBanner", UIParent)
envBanner:SetSize(410, 48)
envBanner:SetPoint("TOP", UIParent, "TOP", 0, -68)
envBanner:SetFrameStrata("MEDIUM")
ApplyBackdrop(envBanner, 0.88, 0.25, 0.75, 1.0)
envBanner:Hide()

UI.envBannerTitle = envBanner:CreateFontString(nil, "OVERLAY", "GameFontNormal")
UI.envBannerTitle:SetPoint("TOP", 0, -7)

UI.envBannerSub = envBanner:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
UI.envBannerSub:SetPoint("BOTTOM", 0, 8)

envBanner.hideAt = 0

ShowEnvBanner = function()
    if not GlobalScalingLootUIDB or not GlobalScalingLootUIDB.showEnvBanner then return end
    local e = GSL.env
    if e.envType ~= 1 and e.envType ~= 2 then return end

    local zone = GetRealZoneText() or ("Map #" .. tostring(e.mapId))
    local diffStr = GetDiffLabel(e.envType, e.diff)
    UI.envBannerTitle:SetText("|cff00ccff[Global Scaling Loot]|r " .. zone .. (diffStr ~= "" and (" (" .. diffStr .. ")") or ""))

    local pLabel = PLOOT_LABELS[e.pMode] or "Shared"
    local epicStr = e.allowEpic and "|cffa335eeEpics Allowed|r" or "|cff999999Epics Disabled|r"
    local line = string.format("%s  |  Item Level %d-%d  |  %s", pLabel, e.minIlvl, e.maxIlvl, epicStr)
    if e.embId > 0 and e.embCnt > 0 then
        local embName = GetItemInfo(e.embId) or ("Item #" .. tostring(e.embId))
        line = line .. string.format("  |  |cffffd700+%dx %s|r", e.embCnt, embName)
    end
    UI.envBannerSub:SetText(line)
    envBanner.hideAt = GetTime() + 5.5
    envBanner:SetAlpha(1.0)
    envBanner:Show()
end

--------------------------------------------------------------------------------
-- 4. Main Control Panel (540 x 560 | 7 Full-Name Tabs, Zero Overflow)
--------------------------------------------------------------------------------

local panel = CreateFrame("Frame", "GSL_MainPanel", UIParent)
panel:SetSize(540, 560)
panel:SetPoint("CENTER", UIParent, "CENTER", 0, 0)
panel:SetFrameStrata("DIALOG")
panel:SetClampedToScreen(true)
panel:EnableMouse(true)
panel:SetMovable(true)
panel:RegisterForDrag("LeftButton")
ApplyBackdrop(panel, 0.95, 0.30, 0.65, 0.95)
panel:Hide()
tinsert(UISpecialFrames, "GSL_MainPanel")

panel:SetScript("OnDragStart", function(self) self:StartMoving() end)
panel:SetScript("OnDragStop", function(self)
    self:StopMovingOrSizing()
    local pt, _, relPt, x, y = self:GetPoint()
    if GlobalScalingLootUIDB then
        GlobalScalingLootUIDB.panelPoint = { pt, "UIParent", relPt, math.floor(x + 0.5), math.floor(y + 0.5) }
    end
end)

do
    local panelTitle = panel:CreateFontString(nil, "OVERLAY", "GameFontNormalLarge")
    panelTitle:SetPoint("TOPLEFT", 14, -12)
    panelTitle:SetText("|cff00ccffGlobal Scaling Loot Control Panel|r  |cff888888v2.1.0|r")

    UI.panelSyncLabel = panel:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    UI.panelSyncLabel:SetPoint("TOPRIGHT", -34, -15)
    UI.panelSyncLabel:SetText("|cffffaa00Syncing...|r")

    local panelCloseBtn = CreateFrame("Button", nil, panel, "UIPanelCloseButton")
    panelCloseBtn:SetPoint("TOPRIGHT", -4, -4)
end

local activeTab   = 1
local tabContents = {}
local tabButtons  = {}

SelectTab = function(idx)
    activeTab = idx
    for i = 1, 7 do
        if tabContents[i] then
            if i == idx then tabContents[i]:Show() else tabContents[i]:Hide() end
        end
        if tabButtons[i] then
            if i == idx then tabButtons[i]:Disable() else tabButtons[i]:Enable() end
        end
    end
    if idx == 6 and RefreshHistoryUI then RefreshHistoryUI() end
    if RefreshPanelUI then RefreshPanelUI() end
end

do
    local tabNames = { "Overview", "Drops", "Personal", "Timers", "Target", "Loot Log", "Options" }
    for i = 1, 7 do
        local tb = CreateFrame("Button", nil, panel, "UIPanelButtonTemplate")
        tb:SetSize(71, 22)
        tb:SetPoint("TOPLEFT", 10 + (i - 1) * 75, -36)
        tb:SetText(tabNames[i])
        tb:SetScript("OnClick", function() SelectTab(i) end)
        tabButtons[i] = tb

        local content = CreateFrame("Frame", nil, panel)
        content:SetPoint("TOPLEFT", 12, -64)
        content:SetPoint("BOTTOMRIGHT", -12, 12)
        content:Hide()
        tabContents[i] = content
    end
end

local _, playerClassToken = UnitClass("player")
local recSpecs = CLASS_RECOMMENDED_SPECS[playerClassToken or ""] or {}

local function ChooseLootSpec(specKey)
    if GlobalScalingLootUICharDB then GlobalScalingLootUICharDB.savedLootSpec = specKey end
    SendServerCmd(".gsloot lootspec " .. specKey)
    SafePlaySound("igMainMenuOptionCheckBoxOn")
end

--- TAB 1: Overview (Zone Rules + 6 Loot Presets + LootSpec Selector + Global Actions) ---
do
    local tab1 = tabContents[1]

    local envBox = CreateFrame("Frame", nil, tab1)
    envBox:SetPoint("TOPLEFT", 2, -2)
    envBox:SetPoint("TOPRIGHT", -2, -2)
    envBox:SetHeight(88)
    ApplyBackdrop(envBox, 0.72, 0.25, 0.55, 0.80)

    UI.envZoneLine = envBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    UI.envZoneLine:SetPoint("TOPLEFT", 10, -8)
    UI.envZoneLine:SetPoint("TOPRIGHT", -10, -8)
    UI.envZoneLine:SetJustifyH("LEFT")

    UI.envLootLine = envBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    UI.envLootLine:SetPoint("TOPLEFT", 10, -25)
    UI.envLootLine:SetPoint("TOPRIGHT", -10, -25)
    UI.envLootLine:SetJustifyH("LEFT")

    UI.envIlvlLine = envBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    UI.envIlvlLine:SetPoint("TOPLEFT", 10, -42)
    UI.envIlvlLine:SetPoint("TOPRIGHT", -10, -42)
    UI.envIlvlLine:SetJustifyH("LEFT")

    UI.envEmblemIcon = envBox:CreateTexture(nil, "ARTWORK")
    UI.envEmblemIcon:SetSize(16, 16)
    UI.envEmblemIcon:SetPoint("TOPLEFT", 10, -61)
    UI.envEmblemIcon:Hide()

    UI.envEmblemLine = envBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    UI.envEmblemLine:SetPoint("TOPLEFT", 10, -62)
    UI.envEmblemLine:SetPoint("TOPRIGHT", -10, -62)
    UI.envEmblemLine:SetJustifyH("LEFT")

    -- 6 One-Click Loot Presets
    local preHdr = tab1:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    preHdr:SetPoint("TOPLEFT", 4, -98)
    preHdr:SetText("Quick Loot Presets (Applies Live in RAM — Zero .conf Edits)")

    local lootPresets = {
        { lbl = "Classic Shared Loot",   cmd = "classic_shared", tip = "Native corpse loot with Group/Raid Need/Greed rolls + additive scaled gear." },
        { lbl = "Solo Personal Loot",    cmd = "solo_personal",  tip = "Personal Loot On Kill across Overworld/Dungeons/Raids + Bad-Luck Protection + No Duplicates." },
        { lbl = "Group Personal Boss",   cmd = "group_personal", tip = "Personal Boss Loot On Kill + Shared Group Quest Drops + Boss Emblems + Bad-Luck Protection." },
        { lbl = "Corpse-Click Personal", cmd = "click_personal", tip = "Personal Boss Loot triggers individually when each player clicks the boss corpse." },
        { lbl = "Timed Speedrun Mode",   cmd = "speedrun_timer", tip = "Enables Timed Runs (Auto First Combat) + Gold Guaranteed Epic + Emblems." },
        { lbl = "Clean Upgrade Filter",  cmd = "clean_upgrade",  tip = "Removes low-level Green+ native gear on scaled mobs while keeping fun Grey/White items." },
    }
    for idx, pr in ipairs(lootPresets) do
        local col = (idx - 1) % 3
        local row = math.floor((idx - 1) / 3)
        local b = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
        b:SetSize(166, 22)
        b:SetPoint("TOPLEFT", 4 + col * 172, -116 - row * 26)
        b:SetText(pr.lbl)
        b:SetScript("OnClick", function() SendServerCmd(".gsloot preset " .. pr.cmd) end)
        b:SetScript("OnEnter", function(self)
            GameTooltip:SetOwner(self, "ANCHOR_TOP")
            GameTooltip:AddLine(pr.lbl, 0.20, 0.85, 1.0)
            GameTooltip:AddLine(pr.tip, 1, 1, 1, true)
            GameTooltip:Show()
        end)
        b:SetScript("OnLeave", function() GameTooltip:Hide() end)
    end

    -- LootSpec Selector (3 x 3 Full Readable Grid)
    local specHdr = tab1:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    specHdr:SetPoint("TOPLEFT", 4, -176)
    specHdr:SetText("Personal Loot & Quest Stat Spec (.gsloot lootspec — Saved Per Character)")

    UI.specCurrentText = tab1:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    UI.specCurrentText:SetPoint("TOPLEFT", 4, -193)
    UI.specCurrentText:SetPoint("TOPRIGHT", -4, -193)
    UI.specCurrentText:SetJustifyH("LEFT")

    UI.specButtons = {}
    for idx, sp in ipairs(SPEC_LIST) do
        local col = (idx - 1) % 3
        local row = math.floor((idx - 1) / 3)
        local btn = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
        btn:SetSize(166, 23)
        btn:SetPoint("TOPLEFT", 4 + col * 172, -212 - row * 27)
        btn:SetText(sp.short .. (recSpecs[sp.id] and " *" or ""))
        btn.specData = sp
        btn:SetScript("OnClick", function() ChooseLootSpec(sp.key) end)
        btn:SetScript("OnEnter", function(self)
            GameTooltip:SetOwner(self, "ANCHOR_RIGHT")
            GameTooltip:AddLine(sp.color .. sp.label .. "|r")
            GameTooltip:AddLine("Click to set your LootSpec (saved per character across sessions).", 1, 1, 1, true)
            if recSpecs[sp.id] then GameTooltip:AddLine("* Recommended role for your class.", 0.3, 1.0, 0.5, true) end
            GameTooltip:Show()
        end)
        btn:SetScript("OnLeave", function() GameTooltip:Hide() end)
        UI.specButtons[idx] = btn
    end

    -- Quick Global Actions
    local actHdr = tab1:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    actHdr:SetPoint("TOPLEFT", 4, -304)
    actHdr:SetText("Quick Module Controls")

    UI.btnModToggle1 = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
    UI.btnModToggle1:SetSize(166, 22)
    UI.btnModToggle1:SetPoint("TOPLEFT", 4, -322)
    UI.btnModToggle1:SetScript("OnClick", function() SendServerCmd(".gsloot toggle") end)

    UI.btnExclMap1 = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
    UI.btnExclMap1:SetSize(166, 22)
    UI.btnExclMap1:SetPoint("LEFT", UI.btnModToggle1, "RIGHT", 6, 0)
    UI.btnExclMap1:SetScript("OnClick", function() SendServerCmd(".gsloot set excludemap") end)

    local btnRebuild1 = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
    btnRebuild1:SetSize(166, 22)
    btnRebuild1:SetPoint("LEFT", UI.btnExclMap1, "RIGHT", 6, 0)
    btnRebuild1:SetText("Rebuild RAM Pools")
    btnRebuild1:SetScript("OnClick", function() SendServerCmd(".gsloot rebuild") end)

    local btnInfo1 = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
    btnInfo1:SetSize(166, 22)
    btnInfo1:SetPoint("TOPLEFT", 4, -350)
    btnInfo1:SetText("Print Module Info")
    btnInfo1:SetScript("OnClick", function() SendServerCmd(".gsloot info") end)

    local btnSync1 = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
    btnSync1:SetSize(166, 22)
    btnSync1:SetPoint("LEFT", btnInfo1, "RIGHT", 6, 0)
    btnSync1:SetText("Resync Server State")
    btnSync1:SetScript("OnClick", function() SendServerCmd(".gsloot sync"); PrintMsg("Requested fresh sync.") end)

    local btnReload1 = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
    btnReload1:SetSize(166, 22)
    btnReload1:SetPoint("LEFT", btnSync1, "RIGHT", 6, 0)
    btnReload1:SetText("Restore .conf Defaults")
    btnReload1:SetScript("OnClick", function() SendServerCmd(".reload config") end)
end

--- TAB 2: Drops (Dungeons/Raids iLvl & Epics + Overworld & Quests + Cleanup + Current Map Emblem/Override) ---
do
    local tab2 = tabContents[2]

    local instHdr = tab2:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    instHdr:SetPoint("TOPLEFT", 4, -2)
    instHdr:SetText("Dungeon & Raid Dynamic Loot Tiers (Live RAM Tuning)")

    local colHdrs = { { x = 8, t = "Difficulty" }, { x = 136, t = "Min iLvl" }, { x = 232, t = "Max iLvl" }, { x = 328, t = "Epics" }, { x = 414, t = "Boss Max" } }
    for _, ch in ipairs(colHdrs) do
        local fs = tab2:CreateFontString(nil, "OVERLAY", "GameFontNormalSmall")
        fs:SetPoint("TOPLEFT", ch.x, -20)
        fs:SetText(ch.t)
    end

    UI.instRows = {}
    local diffRows = {
        { key = "dn", lbl = "Dungeon Normal", cmd = "dn" },
        { key = "dh", lbl = "Dungeon Heroic", cmd = "dh" },
        { key = "rn", lbl = "Raid Normal",    cmd = "rn" },
        { key = "rh", lbl = "Raid Heroic",    cmd = "rh" },
    }
    for idx, dr in ipairs(diffRows) do
        local yOff = -40 - (idx - 1) * 26
        local strip = tab2:CreateTexture(nil, "BACKGROUND")
        strip:SetPoint("TOPLEFT", 2, yOff + 5)
        strip:SetPoint("TOPRIGHT", -2, yOff + 5)
        strip:SetHeight(23)
        if (idx % 2) == 0 then strip:SetTexture(0.12, 0.16, 0.22, 0.34)
        else strip:SetTexture(0.08, 0.10, 0.14, 0.18) end

        local bEn = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
        bEn:SetSize(124, 19)
        bEn:SetPoint("TOPLEFT", 4, yOff + 3)
        bEn:SetScript("OnClick", function() SendServerCmd(".gsloot set " .. dr.cmd) end)

        local function SubMin()
            local v = ParseInputNumber(UI.instRows[dr.key].minBox, 0, 300, true)
            if v ~= nil then SendServerCmd(".gsloot set " .. dr.cmd .. "minilvl " .. tostring(v)) end
        end
        local minBox = CreateNumericBox(tab2, "GSL_MinI_" .. dr.key, 42, 3, SubMin)
        minBox:SetPoint("TOPLEFT", 136, yOff + 3)
        local bMin = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
        bMin:SetSize(40, 18); bMin:SetPoint("LEFT", minBox, "RIGHT", 3, 0); bMin:SetText("Set")
        bMin:SetScript("OnClick", SubMin)

        local function SubMax()
            local v = ParseInputNumber(UI.instRows[dr.key].maxBox, 0, 300, true)
            if v ~= nil then SendServerCmd(".gsloot set " .. dr.cmd .. "maxilvl " .. tostring(v)) end
        end
        local maxBox = CreateNumericBox(tab2, "GSL_MaxI_" .. dr.key, 42, 3, SubMax)
        maxBox:SetPoint("TOPLEFT", 232, yOff + 3)
        local bMax = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
        bMax:SetSize(40, 18); bMax:SetPoint("LEFT", maxBox, "RIGHT", 3, 0); bMax:SetText("Set")
        bMax:SetScript("OnClick", SubMax)

        local bEpic = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
        bEpic:SetSize(78, 19)
        bEpic:SetPoint("TOPLEFT", 326, yOff + 3)
        bEpic:SetScript("OnClick", function() SendServerCmd(".gsloot set " .. dr.cmd .. "epic") end)

        local function SubBMax()
            local v = ParseInputNumber(UI.instRows[dr.key].bMaxBox, 0, 8, true)
            if v ~= nil then SendServerCmd(".gsloot set " .. dr.cmd .. "bossmax " .. tostring(v)) end
        end
        local bMaxBox = CreateNumericBox(tab2, "GSL_BMax_" .. dr.key, 32, 1, SubBMax)
        bMaxBox:SetPoint("TOPLEFT", 418, yOff + 3)
        local bBMax = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
        bBMax:SetSize(44, 18); bBMax:SetPoint("LEFT", bMaxBox, "RIGHT", 3, 0); bBMax:SetText("Apply")
        bBMax:SetScript("OnClick", SubBMax)

        UI.instRows[dr.key] = { enBtn = bEn, lbl = dr.lbl, minBox = minBox, maxBox = maxBox, epicBtn = bEpic, bMaxBox = bMaxBox }
    end

    -- Overworld & Quest Equipment Scaling
    local owHdr = tab2:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    owHdr:SetPoint("TOPLEFT", 4, -150)
    owHdr:SetText("Overworld Drops, Quest Gear & Overrides")

    UI.btnOwOn = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    UI.btnOwOn:SetSize(148, 21); UI.btnOwOn:SetPoint("TOPLEFT", 4, -168)
    UI.btnOwOn:SetScript("OnClick", function() SendServerCmd(".gsloot set ow") end)

    local owILbl = tab2:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    owILbl:SetPoint("LEFT", UI.btnOwOn, "RIGHT", 10, 0); owILbl:SetText("Max iLvl:")
    local function SubOwI()
        local v = ParseInputNumber(UI.owMaxIlvlBox, 0, 300, true)
        if v ~= nil then SendServerCmd(".gsloot set owmaxilvl " .. tostring(v)) end
    end
    UI.owMaxIlvlBox = CreateNumericBox(tab2, "GSL_OwMaxI", 44, 3, SubOwI)
    UI.owMaxIlvlBox:SetPoint("LEFT", owILbl, "RIGHT", 6, 0)
    local bOwI = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    bOwI:SetSize(44, 19); bOwI:SetPoint("LEFT", UI.owMaxIlvlBox, "RIGHT", 4, 0); bOwI:SetText("Apply")
    bOwI:SetScript("OnClick", SubOwI)

    local owMLbl = tab2:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    owMLbl:SetPoint("LEFT", bOwI, "RIGHT", 12, 0); owMLbl:SetText("Max Items:")
    local function SubOwM()
        local v = ParseInputNumber(UI.owMaxItemsBox, 0, 8, true)
        if v ~= nil then SendServerCmd(".gsloot set owmaxitems " .. tostring(v)) end
    end
    UI.owMaxItemsBox = CreateNumericBox(tab2, "GSL_OwMaxM", 32, 1, SubOwM)
    UI.owMaxItemsBox:SetPoint("LEFT", owMLbl, "RIGHT", 6, 0)
    local bOwM = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    bOwM:SetSize(44, 19); bOwM:SetPoint("LEFT", UI.owMaxItemsBox, "RIGHT", 4, 0); bOwM:SetText("Apply")
    bOwM:SetScript("OnClick", SubOwM)

    UI.btnQuestOn = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    UI.btnQuestOn:SetSize(148, 21); UI.btnQuestOn:SetPoint("TOPLEFT", 4, -195)
    UI.btnQuestOn:SetScript("OnClick", function() SendServerCmd(".gsloot set quest") end)

    UI.btnQuestSpec = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    UI.btnQuestSpec:SetSize(128, 21); UI.btnQuestSpec:SetPoint("LEFT", UI.btnQuestOn, "RIGHT", 6, 0)
    UI.btnQuestSpec:SetScript("OnClick", function() SendServerCmd(".gsloot set questspec") end)

    UI.btnQuestEpic = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    UI.btnQuestEpic:SetSize(116, 21); UI.btnQuestEpic:SetPoint("LEFT", UI.btnQuestSpec, "RIGHT", 6, 0)
    UI.btnQuestEpic:SetScript("OnClick", function() SendServerCmd(".gsloot set questepic") end)

    local qLvlLbl = tab2:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    qLvlLbl:SetPoint("LEFT", UI.btnQuestEpic, "RIGHT", 6, 0); qLvlLbl:SetText("MaxLv:")
    local function SubQLvl()
        local v = ParseInputNumber(UI.qMaxLvlBox, 1, 80, true)
        if v then SendServerCmd(".gsloot set questmaxlvl " .. tostring(v)) end
    end
    UI.qMaxLvlBox = CreateNumericBox(tab2, "GSL_QMaxLv", 32, 2, SubQLvl)
    UI.qMaxLvlBox:SetPoint("LEFT", qLvlLbl, "RIGHT", 4, 0)

    -- Native Low-Level Equipment Cleanup
    local remHdr = tab2:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    remHdr:SetPoint("TOPLEFT", 4, -226)
    remHdr:SetText("Remove Native Low-Level Equipment (Anti-Clutter)")

    UI.btnRemOW = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    UI.btnRemOW:SetSize(166, 21); UI.btnRemOW:SetPoint("TOPLEFT", 4, -244)
    UI.btnRemOW:SetScript("OnClick", function() SendServerCmd(".gsloot set remow") end)

    UI.btnRemDun = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    UI.btnRemDun:SetSize(166, 21); UI.btnRemDun:SetPoint("LEFT", UI.btnRemOW, "RIGHT", 6, 0)
    UI.btnRemDun:SetScript("OnClick", function() SendServerCmd(".gsloot set remdun") end)

    UI.btnRemRaid = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    UI.btnRemRaid:SetSize(166, 21); UI.btnRemRaid:SetPoint("LEFT", UI.btnRemDun, "RIGHT", 6, 0)
    UI.btnRemRaid:SetScript("OnClick", function() SendServerCmd(".gsloot set remraid") end)

    UI.btnRemOnlyB = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    UI.btnRemOnlyB:SetSize(248, 21); UI.btnRemOnlyB:SetPoint("TOPLEFT", 4, -270)
    UI.btnRemOnlyB:SetScript("OnClick", function() SendServerCmd(".gsloot set remonlybonus") end)

    UI.btnRemMinQ = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    UI.btnRemMinQ:SetSize(252, 21); UI.btnRemMinQ:SetPoint("LEFT", UI.btnRemOnlyB, "RIGHT", 8, 0)
    UI.btnRemMinQ:SetScript("OnClick", function()
        local nxt = ((GSL.cfg.remMinQual or 0) + 1) % 5
        SendServerCmd(".gsloot set remminqual " .. tostring(nxt))
    end)

    -- Current Map Boss Emblem & Map iLvl Override Box
    local embBox = CreateFrame("Frame", nil, tab2)
    embBox:SetPoint("TOPLEFT", 2, -300)
    embBox:SetPoint("TOPRIGHT", -2, -300)
    embBox:SetHeight(124)
    ApplyBackdrop(embBox, 0.72, 0.85, 0.65, 0.20)

    UI.embBoxHdr = embBox:CreateFontString(nil, "OVERLAY", "GameFontNormalSmall")
    UI.embBoxHdr:SetPoint("TOPLEFT", 10, -8)
    UI.embBoxHdr:SetText("Current Map Boss Emblem & iLvl Override (Live RAM)")

    local embPresets = {
        { lbl = "Badge (TBC)", id = 29434 },
        { lbl = "Heroism",     id = 40752 },
        { lbl = "Valor",       id = 40753 },
        { lbl = "Conquest",    id = 45624 },
        { lbl = "Triumph",     id = 47241 },
        { lbl = "Frost",       id = 49426 },
        { lbl = "Clear",       id = 0     },
    }
    for i, ep in ipairs(embPresets) do
        local b = CreateFrame("Button", nil, embBox, "UIPanelButtonTemplate")
        b:SetSize(68, 19)
        b:SetPoint("TOPLEFT", 8 + (i - 1) * 71, -26)
        b:SetText(ep.lbl)
        b:SetScript("OnClick", function()
            if ep.id == 0 then SendServerCmd(".gsloot emblem clear")
            else
                local cnt = ParseInputNumber(UI.embCntBox, 1, 100, true) or 2
                SendServerCmd(string.format(".gsloot emblem %d %d", ep.id, cnt))
            end
        end)
    end

    local ecLbl = embBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    ecLbl:SetPoint("TOPLEFT", 10, -56); ecLbl:SetText("Emblem Count:")
    UI.embCntBox = CreateNumericBox(embBox, "GSL_EmbCntBox", 36, 2)
    UI.embCntBox:SetPoint("LEFT", ecLbl, "RIGHT", 6, 0); UI.embCntBox:SetText("2")

    UI.btnEmbOn = CreateFrame("Button", nil, embBox, "UIPanelButtonTemplate")
    UI.btnEmbOn:SetSize(166, 20); UI.btnEmbOn:SetPoint("LEFT", UI.embCntBox, "RIGHT", 12, 0)
    UI.btnEmbOn:SetScript("OnClick", function() SendServerCmd(".gsloot set emblems") end)

    UI.btnEmbSkip = CreateFrame("Button", nil, embBox, "UIPanelButtonTemplate")
    UI.btnEmbSkip:SetSize(166, 20); UI.btnEmbSkip:SetPoint("LEFT", UI.btnEmbOn, "RIGHT", 6, 0)
    UI.btnEmbSkip:SetScript("OnClick", function() SendServerCmd(".gsloot set emblemsskip") end)

    -- Map iLvl Override row
    local moLbl = embBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    moLbl:SetPoint("TOPLEFT", 10, -90); moLbl:SetText("Map Boss iLvl:")
    UI.moMinBox = CreateNumericBox(embBox, "GSL_MoMinBox", 42, 3)
    UI.moMinBox:SetPoint("LEFT", moLbl, "RIGHT", 6, 0); UI.moMinBox:SetText("200")
    local moTo = embBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    moTo:SetPoint("LEFT", UI.moMinBox, "RIGHT", 4, 0); moTo:SetText("to")
    UI.moMaxBox = CreateNumericBox(embBox, "GSL_MoMaxBox", 42, 3)
    UI.moMaxBox:SetPoint("LEFT", moTo, "RIGHT", 4, 0); UI.moMaxBox:SetText("226")

    local bMoApply = CreateFrame("Button", nil, embBox, "UIPanelButtonTemplate")
    bMoApply:SetSize(156, 20); bMoApply:SetPoint("LEFT", UI.moMaxBox, "RIGHT", 10, 0)
    bMoApply:SetText("Override Current Map")
    bMoApply:SetScript("OnClick", function()
        local mn = ParseInputNumber(UI.moMinBox, 0, 300, true) or 200
        local mx = ParseInputNumber(UI.moMaxBox, mn, 300, true) or 226
        SendServerCmd(string.format(".gsloot mapoverride %d %d 3 2", mn, mx))
    end)

    local bMoClear = CreateFrame("Button", nil, embBox, "UIPanelButtonTemplate")
    bMoClear:SetSize(112, 20); bMoClear:SetPoint("LEFT", bMoApply, "RIGHT", 6, 0)
    bMoClear:SetText("Clear Map Ov.")
    bMoClear:SetScript("OnClick", function() SendServerCmd(".gsloot mapoverride clear") end)

    local bDropRestore = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
    bDropRestore:SetSize(144, 22); bDropRestore:SetPoint("TOPRIGHT", -4, -434)
    bDropRestore:SetText("Restore .conf")
    bDropRestore:SetScript("OnClick", function() SendServerCmd(".reload config") end)
end

--- TAB 3: Personal Loot, Bad-Luck Protection & Shared Group Quest Drops ---
do
    local tab3 = tabContents[3]

    local plHdr = tab3:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    plHdr:SetPoint("TOPLEFT", 4, -2)
    plHdr:SetText("Personal Loot Delivery Mode (Replaces Shared Corpse Rolls)")

    UI.plModeBtns = {}
    local modeDefs = {
        { id = 0, lbl = "Disabled (Shared Corpse)" },
        { id = 1, lbl = "Instant On Kill" },
        { id = 2, lbl = "On Corpse Click" },
    }
    for i, md in ipairs(modeDefs) do
        local b = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
        b:SetSize(166, 23)
        b:SetPoint("TOPLEFT", 4 + (i - 1) * 172, -20)
        b:SetText(md.lbl)
        b:SetScript("OnClick", function() SendServerCmd(".gsloot set plootmode " .. tostring(md.id)) end)
        UI.plModeBtns[md.id] = { btn = b, lbl = md.lbl }
    end

    local scHdr = tab3:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    scHdr:SetPoint("TOPLEFT", 4, -52)
    scHdr:SetText("Personal Loot Scope & Smart Filtering")

    UI.btnPlOW   = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnPlOW:SetSize(166, 22); UI.btnPlOW:SetPoint("TOPLEFT", 4, -70)
    UI.btnPlOW:SetScript("OnClick", function() SendServerCmd(".gsloot set plootow") end)

    UI.btnPlDun  = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnPlDun:SetSize(166, 22); UI.btnPlDun:SetPoint("LEFT", UI.btnPlOW, "RIGHT", 6, 0)
    UI.btnPlDun:SetScript("OnClick", function() SendServerCmd(".gsloot set plootdun") end)

    UI.btnPlRaid = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnPlRaid:SetSize(166, 22); UI.btnPlRaid:SetPoint("LEFT", UI.btnPlDun, "RIGHT", 6, 0)
    UI.btnPlRaid:SetScript("OnClick", function() SendServerCmd(".gsloot set plootraid") end)

    UI.btnPlBossOnly = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnPlBossOnly:SetSize(166, 22); UI.btnPlBossOnly:SetPoint("TOPLEFT", 4, -96)
    UI.btnPlBossOnly:SetScript("OnClick", function() SendServerCmd(".gsloot set plootbossonly") end)

    UI.btnPlSolo = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnPlSolo:SetSize(166, 22); UI.btnPlSolo:SetPoint("LEFT", UI.btnPlBossOnly, "RIGHT", 6, 0)
    UI.btnPlSolo:SetScript("OnClick", function() SendServerCmd(".gsloot set plootsolo") end)

    UI.btnPlArmor = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnPlArmor:SetSize(166, 22); UI.btnPlArmor:SetPoint("LEFT", UI.btnPlSolo, "RIGHT", 6, 0)
    UI.btnPlArmor:SetScript("OnClick", function()
        local nxt = ((GSL.cfg.plArmor or 1) + 1) % 3
        SendServerCmd(".gsloot set plootarmor " .. tostring(nxt))
    end)

    UI.btnPlWeapons = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnPlWeapons:SetSize(166, 22); UI.btnPlWeapons:SetPoint("TOPLEFT", 4, -122)
    UI.btnPlWeapons:SetScript("OnClick", function() SendServerCmd(".gsloot set plootweapons") end)

    UI.btnPlSpec = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnPlSpec:SetSize(166, 22); UI.btnPlSpec:SetPoint("LEFT", UI.btnPlWeapons, "RIGHT", 6, 0)
    UI.btnPlSpec:SetScript("OnClick", function() SendServerCmd(".gsloot set plootspec") end)

    UI.btnPlNoDup = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnPlNoDup:SetSize(166, 22); UI.btnPlNoDup:SetPoint("LEFT", UI.btnPlSpec, "RIGHT", 6, 0)
    UI.btnPlNoDup:SetScript("OnClick", function() SendServerCmd(".gsloot set plootnodup") end)

    -- Bad-Luck Protection & Chance Scaling Box
    local blpBox = CreateFrame("Frame", nil, tab3)
    blpBox:SetPoint("TOPLEFT", 2, -154)
    blpBox:SetPoint("TOPRIGHT", -2, -154)
    blpBox:SetHeight(112)
    ApplyBackdrop(blpBox, 0.72, 0.25, 0.75, 0.85)

    local blpHdr = blpBox:CreateFontString(nil, "OVERLAY", "GameFontNormalSmall")
    blpHdr:SetPoint("TOPLEFT", 10, -8)
    blpHdr:SetText("Bad-Luck Protection & Personal Drop Multipliers")

    UI.btnPlBlp = CreateFrame("Button", nil, blpBox, "UIPanelButtonTemplate")
    UI.btnPlBlp:SetSize(232, 21); UI.btnPlBlp:SetPoint("TOPLEFT", 10, -27)
    UI.btnPlBlp:SetScript("OnClick", function() SendServerCmd(".gsloot set plootblp") end)

    UI.blpReadout = blpBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    UI.blpReadout:SetPoint("LEFT", UI.btnPlBlp, "RIGHT", 12, 0)
    UI.blpReadout:SetText("Your Current Bonus: +0%")

    local bsLbl = blpBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    bsLbl:SetPoint("TOPLEFT", 10, -58); bsLbl:SetText("Bonus % Per Missed Boss:")
    local function SubBlpStep()
        local v = ParseInputNumber(UI.plBlpStepBox, 1, 50, true)
        if v then SendServerCmd(".gsloot set plootblpstep " .. tostring(v)) end
    end
    UI.plBlpStepBox = CreateNumericBox(blpBox, "GSL_PlBlpStep", 42, 2, SubBlpStep)
    UI.plBlpStepBox:SetPoint("LEFT", bsLbl, "RIGHT", 8, 0)
    local bBlpS = CreateFrame("Button", nil, blpBox, "UIPanelButtonTemplate")
    bBlpS:SetSize(48, 19); bBlpS:SetPoint("LEFT", UI.plBlpStepBox, "RIGHT", 4, 0); bBlpS:SetText("Apply")
    bBlpS:SetScript("OnClick", SubBlpStep)

    local pmLbl = blpBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    pmLbl:SetPoint("TOPLEFT", 10, -86); pmLbl:SetText("Chance Multiplier:")
    local function SubPlMult()
        local v = ParseInputNumber(UI.plMultBox, 0.05, 10.0, false)
        if v then SendServerCmd(string.format(".gsloot set plootmult %.2f", v)) end
    end
    UI.plMultBox = CreateNumericBox(blpBox, "GSL_PlMult", 46, 5, SubPlMult)
    UI.plMultBox:SetPoint("LEFT", pmLbl, "RIGHT", 8, 0)
    local bPlM = CreateFrame("Button", nil, blpBox, "UIPanelButtonTemplate")
    bPlM:SetSize(48, 19); bPlM:SetPoint("LEFT", UI.plMultBox, "RIGHT", 4, 0); bPlM:SetText("Apply")
    bPlM:SetScript("OnClick", SubPlMult)

    local pxLbl = blpBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    pxLbl:SetPoint("TOPLEFT", 268, -86); pxLbl:SetText("Max Items / Player:")
    local function SubPlMax()
        local v = ParseInputNumber(UI.plMaxBox, 1, 4, true)
        if v then SendServerCmd(".gsloot set plootmax " .. tostring(v)) end
    end
    UI.plMaxBox = CreateNumericBox(blpBox, "GSL_PlMax", 36, 1, SubPlMax)
    UI.plMaxBox:SetPoint("LEFT", pxLbl, "RIGHT", 8, 0)
    local bPlX = CreateFrame("Button", nil, blpBox, "UIPanelButtonTemplate")
    bPlX:SetSize(48, 19); bPlX:SetPoint("LEFT", UI.plMaxBox, "RIGHT", 4, 0); bPlX:SetText("Apply")
    bPlX:SetScript("OnClick", SubPlMax)

    -- Shared Group Quest Drops Box
    local gqdHdr = tab3:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    gqdHdr:SetPoint("TOPLEFT", 4, -278)
    gqdHdr:SetText("Shared Group Quest Drops (Legacy Multi-Member Quest Collection)")

    UI.btnGqdOn = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnGqdOn:SetSize(124, 22); UI.btnGqdOn:SetPoint("TOPLEFT", 4, -296)
    UI.btnGqdOn:SetScript("OnClick", function() SendServerCmd(".gsloot set gqd") end)

    UI.btnGqdOW = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnGqdOW:SetSize(124, 22); UI.btnGqdOW:SetPoint("LEFT", UI.btnGqdOn, "RIGHT", 4, 0)
    UI.btnGqdOW:SetScript("OnClick", function() SendServerCmd(".gsloot set gqdow") end)

    UI.btnGqdDun = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnGqdDun:SetSize(124, 22); UI.btnGqdDun:SetPoint("LEFT", UI.btnGqdOW, "RIGHT", 4, 0)
    UI.btnGqdDun:SetScript("OnClick", function() SendServerCmd(".gsloot set gqddun") end)

    UI.btnGqdRaid = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    UI.btnGqdRaid:SetSize(124, 22); UI.btnGqdRaid:SetPoint("LEFT", UI.btnGqdDun, "RIGHT", 4, 0)
    UI.btnGqdRaid:SetScript("OnClick", function() SendServerCmd(".gsloot set gqdraid") end)

    local plTip = tab3:CreateFontString(nil, "OVERLAY", "GameFontDisableSmall")
    plTip:SetPoint("TOPLEFT", 4, -334)
    plTip:SetWidth(356)
    plTip:SetJustifyH("LEFT")
    plTip:SetText("Avoid Equipped Duplicates skips items you already wear/own whenever other valid items exist in the pool. Bad-Luck Protection adds +Bonus% per missed boss roll (up to +60%).")

    local bPlRestore = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
    bPlRestore:SetSize(134, 22); bPlRestore:SetPoint("TOPRIGHT", -4, -334)
    bPlRestore:SetText("Restore .conf")
    bPlRestore:SetScript("OnClick", function() SendServerCmd(".reload config") end)
end

--- TAB 4: Timed Instance Runs (Live Controls + Full RAM Configuration & Medal Rewards) ---
do
    local tab4 = tabContents[4]

    local tmHdr = tab4:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    tmHdr:SetPoint("TOPLEFT", 4, -2)
    tmHdr:SetText("Timed Instance Runs (Gold / Silver / Bronze)")

    local stBox = CreateFrame("Frame", nil, tab4)
    stBox:SetPoint("TOPLEFT", 2, -20)
    stBox:SetPoint("TOPRIGHT", -2, -20)
    stBox:SetHeight(64)
    ApplyBackdrop(stBox, 0.72, 0.90, 0.75, 0.20)

    UI.timerSummaryText = stBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    UI.timerSummaryText:SetPoint("TOPLEFT", 10, -8)
    UI.timerSummaryText:SetPoint("TOPRIGHT", -10, -8)
    UI.timerSummaryText:SetJustifyH("LEFT")

    local bTmStart = CreateFrame("Button", nil, stBox, "UIPanelButtonTemplate")
    bTmStart:SetSize(118, 22); bTmStart:SetPoint("TOPLEFT", 10, -32); bTmStart:SetText("Start Run")
    bTmStart:SetScript("OnClick", function() SendServerCmd(".gsloot timer start") end)

    local bTmStop = CreateFrame("Button", nil, stBox, "UIPanelButtonTemplate")
    bTmStop:SetSize(118, 22); bTmStop:SetPoint("LEFT", bTmStart, "RIGHT", 6, 0); bTmStop:SetText("Stop Run")
    bTmStop:SetScript("OnClick", function() SendServerCmd(".gsloot timer stop") end)

    local bTmStatus = CreateFrame("Button", nil, stBox, "UIPanelButtonTemplate")
    bTmStatus:SetSize(118, 22); bTmStatus:SetPoint("LEFT", bTmStop, "RIGHT", 6, 0); bTmStatus:SetText("Print Status")
    bTmStatus:SetScript("OnClick", function() SendServerCmd(".gsloot timer status") end)

    local bTmHud = CreateFrame("Button", nil, stBox, "UIPanelButtonTemplate")
    bTmHud:SetSize(118, 22); bTmHud:SetPoint("LEFT", bTmStatus, "RIGHT", 6, 0); bTmHud:SetText("Show / Hide HUD")
    bTmHud:SetScript("OnClick", function()
        if timerHUD:IsShown() then timerHUD:Hide()
        elseif GSL.timer.active or GSL.timer.finished then RefreshTimerHUD()
        else PrintMsg("No active timed run. Use '/gsl demo' to preview the HUD.") end
    end)

    -- Engine Toggles
    local cfgHdr = tab4:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    cfgHdr:SetPoint("TOPLEFT", 4, -94)
    cfgHdr:SetText("Timed Run Engine & Rules (Live RAM)")

    UI.btnTmOn = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
    UI.btnTmOn:SetSize(166, 22); UI.btnTmOn:SetPoint("TOPLEFT", 4, -112)
    UI.btnTmOn:SetScript("OnClick", function() SendServerCmd(".gsloot set timer") end)

    UI.btnTmStartMode = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
    UI.btnTmStartMode:SetSize(214, 22); UI.btnTmStartMode:SetPoint("LEFT", UI.btnTmOn, "RIGHT", 6, 0)
    UI.btnTmStartMode:SetScript("OnClick", function()
        local nxt = ((GSL.cfg.tmStart or 1) + 1) % 3
        SendServerCmd(".gsloot set timerstart " .. tostring(nxt))
    end)

    UI.btnTmReqScaled = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
    UI.btnTmReqScaled:SetSize(118, 22); UI.btnTmReqScaled:SetPoint("LEFT", UI.btnTmStartMode, "RIGHT", 6, 0)
    UI.btnTmReqScaled:SetScript("OnClick", function() SendServerCmd(".gsloot set timerreqscaled") end)

    UI.btnTmDun = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
    UI.btnTmDun:SetSize(166, 22); UI.btnTmDun:SetPoint("TOPLEFT", 4, -138)
    UI.btnTmDun:SetScript("OnClick", function() SendServerCmd(".gsloot set timerdun") end)

    UI.btnTmRaid = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
    UI.btnTmRaid:SetSize(166, 22); UI.btnTmRaid:SetPoint("LEFT", UI.btnTmDun, "RIGHT", 6, 0)
    UI.btnTmRaid:SetScript("OnClick", function() SendServerCmd(".gsloot set timerraid") end)

    UI.btnTmIgnBots = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
    UI.btnTmIgnBots:SetSize(166, 22); UI.btnTmIgnBots:SetPoint("LEFT", UI.btnTmRaid, "RIGHT", 6, 0)
    UI.btnTmIgnBots:SetScript("OnClick", function() SendServerCmd(".gsloot set timerignorebots") end)

    UI.btnTmGoldEpic = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
    UI.btnTmGoldEpic:SetSize(166, 22); UI.btnTmGoldEpic:SetPoint("TOPLEFT", 4, -164)
    UI.btnTmGoldEpic:SetScript("OnClick", function() SendServerCmd(".gsloot set timergoldepic") end)

    UI.btnTmPLoot = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
    UI.btnTmPLoot:SetSize(166, 22); UI.btnTmPLoot:SetPoint("LEFT", UI.btnTmGoldEpic, "RIGHT", 6, 0)
    UI.btnTmPLoot:SetScript("OnClick", function() SendServerCmd(".gsloot set timerploot") end)

    UI.btnTmBots = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
    UI.btnTmBots:SetSize(166, 22); UI.btnTmBots:SetPoint("LEFT", UI.btnTmPLoot, "RIGHT", 6, 0)
    UI.btnTmBots:SetScript("OnClick", function() SendServerCmd(".gsloot set timerbots") end)

    -- Numeric Timing & Medal Rewards
    local numHdr = tab4:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    numHdr:SetPoint("TOPLEFT", 4, -198)
    numHdr:SetText("Timing & Medal Completion Rewards")

    UI.tmBoxes = {}
    local function AddTmPair(rowIdx, yOff, l1, k1, cmd1, min1, max1, isF1, l2, k2, cmd2, min2, max2)
        local strip = tab4:CreateTexture(nil, "BACKGROUND")
        strip:SetPoint("TOPLEFT", 2, yOff + 5); strip:SetPoint("TOPRIGHT", -2, yOff + 5); strip:SetHeight(24)
        if (rowIdx % 2) == 0 then strip:SetTexture(0.12, 0.16, 0.22, 0.34) else strip:SetTexture(0.08, 0.10, 0.14, 0.18) end

        local fs1 = tab4:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
        fs1:SetPoint("TOPLEFT", 8, yOff); fs1:SetText(l1)
        local function Sub1()
            local v = ParseInputNumber(UI.tmBoxes[k1], min1, max1, not isF1)
            if v ~= nil then SendServerCmd(isF1 and string.format(".gsloot set %s %.2f", cmd1, v) or (".gsloot set " .. cmd1 .. " " .. tostring(v))) end
        end
        local eb1 = CreateNumericBox(tab4, "GSL_Tm_" .. k1, 46, 5, Sub1)
        eb1:SetPoint("TOPLEFT", 156, yOff + 4); UI.tmBoxes[k1] = eb1
        local b1 = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
        b1:SetSize(46, 18); b1:SetPoint("LEFT", eb1, "RIGHT", 4, 0); b1:SetText("Apply"); b1:SetScript("OnClick", Sub1)

        if l2 then
            local fs2 = tab4:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
            fs2:SetPoint("TOPLEFT", 268, yOff); fs2:SetText(l2)
            local function Sub2()
                local v = ParseInputNumber(UI.tmBoxes[k2], min2, max2, true)
                if v ~= nil then SendServerCmd(".gsloot set " .. cmd2 .. " " .. tostring(v)) end
            end
            local eb2 = CreateNumericBox(tab4, "GSL_Tm_" .. k2, 46, 5, Sub2)
            eb2:SetPoint("TOPLEFT", 412, yOff + 4); UI.tmBoxes[k2] = eb2
            local b2 = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
            b2:SetSize(46, 18); b2:SetPoint("LEFT", eb2, "RIGHT", 4, 0); b2:SetText("Apply"); b2:SetScript("OnClick", Sub2)
        end
    end

    AddTmPair(1, -222, "Time Multiplier:",       "tmMult",       "timermult",       0.1, 10.0, true,  "Required Bosses (%):", "tmBossPct",    "timerbosspct",    1, 100)
    AddTmPair(2, -250, "Death Penalty (sec):",   "tmDeathPen",   "timerdeathpen",   0,   300,  false, nil,                    nil,            nil,               0, 0)
    AddTmPair(3, -278, "|cffffd700Gold Emblems:|r",   "tmGoldEmb",    "timergoldemb",    0,   100,  false, "|cffffd700Gold Gear Rolls:|r",   "tmGoldGear",   "timergoldgear",   0, 8)
    AddTmPair(4, -306, "|cffd8e2ebSilver Emblems:|r", "tmSilverEmb",  "timersilveremb",  0,   100,  false, "|cffd8e2ebSilver Gear Rolls:|r", "tmSilverGear", "timersilvergear", 0, 8)
    AddTmPair(5, -334, "|cffcd7f32Bronze Emblems:|r", "tmBronzeEmb",  "timerbronzeemb",  0,   100,  false, "|cffcd7f32Bronze Gear Rolls:|r", "tmBronzeGear", "timerbronzegear", 0, 8)

    local bTmRestore = CreateFrame("Button", nil, tab4, "UIPanelButtonTemplate")
    bTmRestore:SetSize(144, 22); bTmRestore:SetPoint("TOPRIGHT", -4, -374)
    bTmRestore:SetText("Restore .conf")
    bTmRestore:SetScript("OnClick", function() SendServerCmd(".reload config") end)
end

--- TAB 5: Live Target Loot Inspector & GM Roll Simulator ---
do
    local tab5 = tabContents[5]

    local tHdr = tab5:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    tHdr:SetPoint("TOPLEFT", 4, -2)
    tHdr:SetText("Live Target Loot Inspector")

    local bTgtSync = CreateFrame("Button", nil, tab5, "UIPanelButtonTemplate")
    bTgtSync:SetSize(124, 18); bTgtSync:SetPoint("TOPRIGHT", -114, 0); bTgtSync:SetText("Inspect Target")
    bTgtSync:SetScript("OnClick", function() SendServerCmd(".gsloot sync target") end)

    local bTgtStat = CreateFrame("Button", nil, tab5, "UIPanelButtonTemplate")
    bTgtStat:SetSize(104, 18); bTgtStat:SetPoint("TOPRIGHT", -4, 0); bTgtStat:SetText("Print Status")
    bTgtStat:SetScript("OnClick", function() SendServerCmd(".gsloot status") end)

    local tgtBox = CreateFrame("Frame", nil, tab5)
    tgtBox:SetPoint("TOPLEFT", 2, -20)
    tgtBox:SetPoint("TOPRIGHT", -2, -20)
    tgtBox:SetHeight(146)
    ApplyBackdrop(tgtBox, 0.72, 0.25, 0.65, 0.85)

    UI.tgtLines = {}
    for i = 1, 8 do
        local fs = tgtBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
        fs:SetPoint("TOPLEFT", 10, -8 - (i - 1) * 16)
        fs:SetPoint("TOPRIGHT", -10, -8 - (i - 1) * 16)
        fs:SetJustifyH("LEFT")
        UI.tgtLines[i] = fs
    end

    UI.btnTgtExcl = CreateFrame("Button", nil, tab5, "UIPanelButtonTemplate")
    UI.btnTgtExcl:SetSize(250, 22); UI.btnTgtExcl:SetPoint("TOPLEFT", 4, -174)
    UI.btnTgtExcl:SetScript("OnClick", function() SendServerCmd(".gsloot target exclude") end)

    UI.btnTgtExclMap = CreateFrame("Button", nil, tab5, "UIPanelButtonTemplate")
    UI.btnTgtExclMap:SetSize(250, 22); UI.btnTgtExclMap:SetPoint("LEFT", UI.btnTgtExcl, "RIGHT", 8, 0)
    UI.btnTgtExclMap:SetScript("OnClick", function() SendServerCmd(".gsloot set excludemap") end)

    -- GM Loot Roll Simulator
    local gmHdr = tab5:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    gmHdr:SetPoint("TOPLEFT", 4, -214)
    gmHdr:SetText("GM Loot Pool Simulator (.gsloot test & rebuild)")

    local gmBox = CreateFrame("Frame", nil, tab5)
    gmBox:SetPoint("TOPLEFT", 2, -232)
    gmBox:SetPoint("TOPRIGHT", -2, -232)
    gmBox:SetHeight(88)
    ApplyBackdrop(gmBox, 0.72, 0.45, 0.45, 0.75)

    local gmLevelLabel = gmBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    gmLevelLabel:SetPoint("TOPLEFT", 10, -14); gmLevelLabel:SetText("Target Level:")

    UI.gmLevelBox = CreateNumericBox(gmBox, "GSL_GMLevelBox", 42, 2)
    UI.gmLevelBox:SetPoint("LEFT", gmLevelLabel, "RIGHT", 8, 0); UI.gmLevelBox:SetText("80")

    local gmPools = { "overworld", "dungeon", "raid", "all" }
    local gmPoolIdx = 2
    local gmPoolBtn = CreateFrame("Button", nil, gmBox, "UIPanelButtonTemplate")
    gmPoolBtn:SetSize(156, 22); gmPoolBtn:SetPoint("LEFT", UI.gmLevelBox, "RIGHT", 10, 0)
    gmPoolBtn:SetText("Pool: dungeon")
    gmPoolBtn:SetScript("OnClick", function(self) gmPoolIdx = (gmPoolIdx % #gmPools) + 1; self:SetText("Pool: " .. gmPools[gmPoolIdx]) end)

    local gmQuals = { "uncommon", "rare", "epic", "common", "poor" }
    local gmQualIdx = 3
    local gmQualBtn = CreateFrame("Button", nil, gmBox, "UIPanelButtonTemplate")
    gmQualBtn:SetSize(166, 22); gmQualBtn:SetPoint("LEFT", gmPoolBtn, "RIGHT", 8, 0)
    gmQualBtn:SetText("Quality: epic")
    gmQualBtn:SetScript("OnClick", function(self) gmQualIdx = (gmQualIdx % #gmQuals) + 1; self:SetText("Quality: " .. gmQuals[gmQualIdx]) end)

    local btnGmTest = CreateFrame("Button", nil, gmBox, "UIPanelButtonTemplate")
    btnGmTest:SetSize(240, 22); btnGmTest:SetPoint("TOPLEFT", 10, -52); btnGmTest:SetText("Run Test Roll (.gsloot test)")
    btnGmTest:SetScript("OnClick", function()
        local lvl = ParseInputNumber(UI.gmLevelBox, 1, 80, true) or UnitLevel("player") or 80
        SendServerCmd(string.format(".gsloot test %d %s %s", lvl, gmPools[gmPoolIdx], gmQuals[gmQualIdx]))
    end)

    local btnGmRebuild = CreateFrame("Button", nil, gmBox, "UIPanelButtonTemplate")
    btnGmRebuild:SetSize(240, 22); btnGmRebuild:SetPoint("LEFT", btnGmTest, "RIGHT", 10, 0); btnGmRebuild:SetText("Rebuild RAM Item Pools")
    btnGmRebuild:SetScript("OnClick", function() SendServerCmd(".gsloot rebuild") end)
end

--- TAB 6: Session Loot Log (Filterable, 14 Rows, Shift-Click to Link) ---
do
    local tab6 = tabContents[6]

    local histHeader = tab6:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    histHeader:SetPoint("TOPLEFT", 4, -2)
    histHeader:SetText("Session Bonus Loot Log (Shift-Click to Link in Chat)")

    local histClearBtn = CreateFrame("Button", nil, tab6, "UIPanelButtonTemplate")
    histClearBtn:SetSize(84, 20); histClearBtn:SetPoint("TOPRIGHT", -4, 0); histClearBtn:SetText("Clear Log")
    histClearBtn:SetScript("OnClick", function() GSL.history = {}; RefreshHistoryUI() end)

    local filters = {
        { key = "ALL",      lbl = "All Drops" },
        { key = "PERSONAL", lbl = "Personal Loot" },
        { key = "QUEST",    lbl = "Scaled Quests" },
        { key = "EMBLEM",   lbl = "Boss Emblems" },
        { key = "TIMER",    lbl = "Timed Runs" },
    }
    UI.histFilterBtns = {}
    for i, fl in ipairs(filters) do
        local fb = CreateFrame("Button", nil, tab6, "UIPanelButtonTemplate")
        fb:SetSize(98, 20)
        fb:SetPoint("TOPLEFT", 4 + (i - 1) * 102, -24)
        fb:SetText(fl.lbl)
        fb:SetScript("OnClick", function() GSL.histFilter = fl.key; RefreshHistoryUI() end)
        UI.histFilterBtns[fl.key] = { btn = fb, lbl = fl.lbl }
    end

    UI.histRows = {}
    for i = 1, 14 do
        local row = CreateFrame("Button", nil, tab6)
        row:SetSize(506, 24)
        row:SetPoint("TOPLEFT", 4, -52 - (i - 1) * 26)
        row:EnableMouse(true)

        local hl = row:CreateTexture(nil, "HIGHLIGHT")
        hl:SetAllPoints()
        hl:SetTexture("Interface\\QuestFrame\\UI-QuestTitleHighlight")
        hl:SetBlendMode("ADD")

        local icon = row:CreateTexture(nil, "ARTWORK")
        icon:SetSize(20, 20); icon:SetPoint("LEFT", 2, 0)
        row.icon = icon

        local txt = row:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
        txt:SetPoint("LEFT", icon, "RIGHT", 6, 0)
        txt:SetPoint("RIGHT", -4, 0)
        txt:SetJustifyH("LEFT")
        row.txt = txt

        row:SetScript("OnEnter", function(self)
            if self.itemLink then GameTooltip:SetOwner(self, "ANCHOR_RIGHT"); GameTooltip:SetHyperlink(self.itemLink); GameTooltip:Show() end
        end)
        row:SetScript("OnLeave", function() GameTooltip:Hide() end)
        row:SetScript("OnClick", function(self)
            if IsShiftKeyDown() and self.itemLink then ChatEdit_InsertLink(self.itemLink) end
        end)
        row:Hide()
        UI.histRows[i] = row
    end

    UI.histEmptyText = tab6:CreateFontString(nil, "OVERLAY", "GameFontDisableSmall")
    UI.histEmptyText:SetPoint("CENTER", 0, -10)
    UI.histEmptyText:SetText("No bonus drops recorded for this filter in the current session.")
end

RefreshHistoryUI = function()
    if UI.histFilterBtns then
        for k, entry in pairs(UI.histFilterBtns) do
            if GSL.histFilter == k then entry.btn:SetText("|cff40ff80" .. entry.lbl .. "|r")
            else entry.btn:SetText(entry.lbl) end
        end
    end

    local filtered = {}
    for _, entry in ipairs(GSL.history) do
        if GSL.histFilter == "ALL" or entry.cat == GSL.histFilter then
            table.insert(filtered, entry)
        end
    end

    if #filtered == 0 then UI.histEmptyText:Show() else UI.histEmptyText:Hide() end
    for i = 1, 14 do
        local row = UI.histRows[i]
        local entry = filtered[i]
        if entry then
            row.itemLink = entry.link
            row.icon:SetTexture(entry.texture or "Interface\\Icons\\INV_Misc_QuestionMark")
            local cntStr = (entry.count and entry.count > 1) and (" x" .. tostring(entry.count)) or ""
            row.txt:SetText(string.format("|cff888888[%s]|r %s%s  |cff99ccff(%s)|r",
                entry.time, entry.link or entry.name or ("Item #" .. tostring(entry.itemId)), cntStr, entry.source))
            row:Show()
        else
            row.itemLink = nil
            row:Hide()
        end
    end
end

--- TAB 7: Options ---
do
    local tab7 = tabContents[7]

    local optHeader = tab7:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    optHeader:SetPoint("TOPLEFT", 4, -2)
    optHeader:SetText("Display & Addon Options")

    local function CreateOptCB(yOff, label, dbKey, onToggle)
        local cb = CreateFrame("CheckButton", nil, tab7, "UICheckButtonTemplate")
        cb:SetSize(22, 22); cb:SetPoint("TOPLEFT", 2, yOff)
        local text = cb:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
        text:SetPoint("LEFT", cb, "RIGHT", 4, 0); text:SetText(label)
        cb.dbKey = dbKey
        cb:SetScript("OnClick", function(self)
            local val = self:GetChecked() and true or false
            if GlobalScalingLootUIDB then GlobalScalingLootUIDB[dbKey] = val end
            if onToggle then onToggle(val) end
            if UI.blizzPanel and UI.blizzPanel:IsShown() and RefreshBlizzOptionsPanel then RefreshBlizzOptionsPanel() end
        end)
        return cb
    end

    UI.optCBs = {
        CreateOptCB(-24,  "Show Loot Toast notifications (Personal / Quest / Boss Emblems / Timer)", "showToasts"),
        CreateOptCB(-48,  "Show Instance Rules Banner upon entering dungeons or raids", "showEnvBanner"),
        CreateOptCB(-72,  "Show scaling loot details on hostile creature tooltips", "showUnitTooltip"),
        CreateOptCB(-96,  "Auto-inspect targeted creatures in real time", "autoTargetSync"),
        CreateOptCB(-120, "Play subtle sound on loot toasts and medal changes", "playSounds"),
        CreateOptCB(-144, "Lock Timed Run HUD position", "lockTimerHUD"),
        CreateOptCB(-168, "Show Minimap button", "showMinimap", function(val)
            if GSL_MinimapButton then
                if val then GSL_MinimapButton:Show() else GSL_MinimapButton:Hide() end
            end
        end),
    }

    UI.btnDemo = CreateFrame("Button", nil, tab7, "UIPanelButtonTemplate")
    UI.btnDemo:SetSize(250, 24); UI.btnDemo:SetPoint("TOPLEFT", 4, -208); UI.btnDemo:SetText("Preview Timed Run HUD & Loot Toast")
    UI.btnDemo:SetScript("OnClick", function()
        GSL.timer.active = true; GSL.timer.finished = false; GSL.timer.demo = true
        GSL.timer.zoneName = GetRealZoneText() or "Demo Dungeon"
        GSL.timer.baseElapsed = 325; GSL.timer.syncTimestamp = GetTime()
        GSL.timer.goldSec = 1200; GSL.timer.silverSec = 1800; GSL.timer.bronzeSec = 2400
        GSL.timer.bossKilled = 2; GSL.timer.reqBosses = 4
        GSL.timer.trashKilled = 18; GSL.timer.reqTrash = 25
        GSL.timer.deaths = 1; GSL.timer.penaltySec = 30
        RefreshTimerHUD()
        QueueLootToast("DEMO", 47241, 3)
    end)

    UI.btnResetPos = CreateFrame("Button", nil, tab7, "UIPanelButtonTemplate")
    UI.btnResetPos:SetSize(250, 24); UI.btnResetPos:SetPoint("LEFT", UI.btnDemo, "RIGHT", 8, 0); UI.btnResetPos:SetText("Reset All Window Positions")
    UI.btnResetPos:SetScript("OnClick", function()
        timerHUD:ClearAllPoints(); timerHUD:SetPoint("TOPRIGHT", UIParent, "TOPRIGHT", -220, -140)
        panel:ClearAllPoints(); panel:SetPoint("CENTER", UIParent, "CENTER", 0, 0)
        if GlobalScalingLootUIDB then
            GlobalScalingLootUIDB.timerPoint = { "TOPRIGHT", "UIParent", "TOPRIGHT", -220, -140 }
            GlobalScalingLootUIDB.panelPoint = { "CENTER",   "UIParent", "CENTER",   0,    0    }
        end
        PrintMsg("Window positions reset.")
    end)

    local cmdNote = tab7:CreateFontString(nil, "OVERLAY", "GameFontDisableSmall")
    cmdNote:SetPoint("TOPLEFT", 4, -248); cmdNote:SetWidth(506); cmdNote:SetJustifyH("LEFT")
    cmdNote:SetText("Slash commands: /gsl (or /gsloot) | drops | personal | timer [start|stop|status] | target | log | options | spec <role> | sync | demo | minimap")
end

RefreshPanelUI = function()
    if GSL.synced then
        UI.panelSyncLabel:SetText("|cff40ff80Synced|r" .. (GSL.isAdmin and " |cffffd700(Admin)|r" or ""))
    else
        UI.panelSyncLabel:SetText("|cffffaa00Waiting sync...|r")
    end

    local e = GSL.env
    local c = GSL.cfg

    -- Tab 1: Overview
    local zone = GetRealZoneText() or ("Map #" .. tostring(e.mapId))
    local envName = ENV_LABELS[e.envType] or "Unknown"
    local diffStr = GetDiffLabel(e.envType, e.diff)
    UI.envZoneLine:SetText(string.format("Module: %s  |  Zone: |cffffffff%s|r (%s%s)%s",
        c.enable and "|cff40ff80ENABLED|r" or "|cffff4444DISABLED|r",
        zone, envName, diffStr ~= "" and (" - " .. diffStr) or "",
        e.isExcluded and " |cffff5555[EXCLUDED MAP]|r" or ""))
    UI.envLootLine:SetText(string.format("Loot Mode: |cff40ff80%s|r  |  Bad-Luck Protection: %s (+%d%%)",
        PLOOT_LABELS[e.pMode] or "Shared", c.plBlp and "|cff66eeffON|r" or "OFF", GSL.spec.blpBonusPct or 0))
    UI.envIlvlLine:SetText(string.format("Zone Item Level: |cffffd700%d - %d|r  |  Epics: %s  |  Timed Runs: %s",
        e.minIlvl, e.maxIlvl, e.allowEpic and "|cffa335eeAllowed|r" or "|cff999999Disabled|r",
        c.tmOn and "|cff40ff80ON|r" or "|cff888888OFF|r"))

    UI.envEmblemLine:ClearAllPoints()
    if e.embId > 0 and e.embCnt > 0 then
        local embName, _, _, _, _, _, _, _, _, embTex = GetItemInfo(e.embId)
        if not embName then RequestItemCache(e.embId); embName = "Item #" .. tostring(e.embId) end
        if embTex then UI.envEmblemIcon:SetTexture(embTex); UI.envEmblemIcon:Show(); UI.envEmblemLine:SetPoint("TOPLEFT", 30, -62)
        else UI.envEmblemIcon:Hide(); UI.envEmblemLine:SetPoint("TOPLEFT", 10, -62) end
        UI.envEmblemLine:SetPoint("TOPRIGHT", -10, -62)
        UI.envEmblemLine:SetText(string.format("Map Boss Emblem: |cffffd700%dx %s|r", e.embCnt, embName))
    else
        UI.envEmblemIcon:Hide()
        UI.envEmblemLine:SetPoint("TOPLEFT", 10, -62); UI.envEmblemLine:SetPoint("TOPRIGHT", -10, -62)
        UI.envEmblemLine:SetText("Map Boss Emblem: |cff888888None configured for this map|r")
    end

    local activeSp = FindSpecById(GSL.spec.overrideId)
    UI.specCurrentText:SetText(string.format("Active Spec: %s%s|r  |  Detected Spec: |cffffffff%s|r",
        activeSp.color, GSL.spec.overrideLabel or activeSp.label, GSL.spec.detectedLabel or "Unknown"))
    for _, btn in ipairs(UI.specButtons) do
        if btn.specData.id == GSL.spec.overrideId then btn:LockHighlight() else btn:UnlockHighlight() end
    end

    FormatToggleBtn(UI.btnModToggle1, "Module", c.enable)
    UI.btnExclMap1:SetText(e.isExcluded and "|cff40ff80Unexclude This Map|r" or "Exclude This Map")

    -- Tab 2: Drops
    for _, k in ipairs({ "dn", "dh", "rn", "rh" }) do
        local row = UI.instRows[k]
        local d   = c[k]
        FormatToggleBtn(row.enBtn, row.lbl, d.on)
        SyncEditBoxText(row.minBox, tostring(d.minI or 0))
        SyncEditBoxText(row.maxBox, tostring(d.maxI or 200))
        FormatToggleBtn(row.epicBtn, "Epic", d.epic)
        SyncEditBoxText(row.bMaxBox, tostring(d.bMax or 1))
    end
    FormatToggleBtn(UI.btnOwOn, "Overworld Drops", c.owEnable)
    SyncEditBoxText(UI.owMaxIlvlBox, tostring(c.owMaxIlvl or 200))
    SyncEditBoxText(UI.owMaxItemsBox, tostring(c.owMaxItems or 1))
    FormatToggleBtn(UI.btnQuestOn,   "Quest Gear", c.questEnable)
    FormatToggleBtn(UI.btnQuestSpec, "Spec Stats", c.questSpec)
    FormatToggleBtn(UI.btnQuestEpic, "Quest Epic", c.questEpic)
    SyncEditBoxText(UI.qMaxLvlBox, tostring(c.questMaxLvl or 79))
    FormatToggleBtn(UI.btnRemOW,    "Overworld Cleanup", c.remOW)
    FormatToggleBtn(UI.btnRemDun,   "Dungeon Cleanup",   c.remDun)
    FormatToggleBtn(UI.btnRemRaid,  "Raid Cleanup",      c.remRaid)
    FormatToggleBtn(UI.btnRemOnlyB, "Only If Scaled Bonus Dropped", c.remOnlyBonus)
    UI.btnRemMinQ:SetText("Minimum Quality: |cffffd700" .. (QUALITY_LABELS[c.remMinQual or 0] or "Poor+") .. "|r")
    FormatToggleBtn(UI.btnEmbOn,   "Boss Emblems",      c.embEnable)
    FormatToggleBtn(UI.btnEmbSkip, "Skip Duplicates",   c.embSkip)
    UI.embBoxHdr:SetText(string.format("Current Map (%s — ID %d) Boss Emblem & iLvl Override", zone, e.mapId or 0))

    -- Tab 3: Personal Loot
    for id, entry in pairs(UI.plModeBtns) do
        if c.plMode == id then entry.btn:SetText("|cff40ff80" .. entry.lbl .. "|r")
        else entry.btn:SetText("|cff999999" .. entry.lbl .. "|r") end
    end
    FormatToggleBtn(UI.btnPlOW,       "Overworld",        c.plOW)
    FormatToggleBtn(UI.btnPlDun,      "Dungeons",         c.plDun)
    FormatToggleBtn(UI.btnPlRaid,     "Raids",            c.plRaid)
    FormatToggleBtn(UI.btnPlBossOnly, "Bosses Only",      c.plBossOnly)
    FormatToggleBtn(UI.btnPlSolo,     "Allow Solo",       c.plSolo)
    UI.btnPlArmor:SetText("Armor: |cff66eeff" .. (ARMOR_FILTER_LABELS[c.plArmor or 1] or "Wearable") .. "|r")
    FormatToggleBtn(UI.btnPlWeapons,  "Class Weapons",    c.plWeapons)
    FormatToggleBtn(UI.btnPlSpec,     "Prefer Spec Stats",c.plSpec)
    FormatToggleBtn(UI.btnPlNoDup,    "Avoid Duplicates", c.plNoDup)
    FormatToggleBtn(UI.btnPlBlp,      "Bad-Luck Protection", c.plBlp)
    UI.blpReadout:SetText(string.format("Your Current Boss Bonus: |cff40ff80+%d%%|r", GSL.spec.blpBonusPct or 0))
    SyncEditBoxText(UI.plBlpStepBox, tostring(c.plBlpStep or 10))
    SyncEditBoxText(UI.plMultBox, string.format("%.2f", c.plMult or 1.0))
    SyncEditBoxText(UI.plMaxBox, tostring(c.plMax or 1))
    FormatToggleBtn(UI.btnGqdOn,   "Quest Drops", c.gqdOn)
    FormatToggleBtn(UI.btnGqdOW,   "Overworld",   c.gqdOW)
    FormatToggleBtn(UI.btnGqdDun,  "Dungeons",    c.gqdDun)
    FormatToggleBtn(UI.btnGqdRaid, "Raids",       c.gqdRaid)

    -- Tab 4: Timed Runs
    local t = GSL.timer
    if t.active then
        local elapsed = GetCurrentTimerElapsed()
        local tier = ComputeClientTier(elapsed, t.goldSec, t.silverSec, t.bronzeSec)
        local mInfo = MEDAL_INFO[tier] or MEDAL_INFO[0]
        UI.timerSummaryText:SetText(string.format("Active Run: %s%s|r (%s)  |  Bosses: %d / %d  |  Deaths: %d",
            mInfo.color, mInfo.label, FormatTime(elapsed), t.bossKilled, t.reqBosses, t.deaths))
    elseif t.finished then
        local mInfo = MEDAL_INFO[t.endMedal] or MEDAL_INFO[0]
        UI.timerSummaryText:SetText(string.format("Last Completed Run: %s%s|r in %s (+%d Emblems, +%d Gear Rolls)",
            mInfo.color, mInfo.label, FormatTime(t.endElapsed), t.endEmblems, t.endGearRolls))
    else
        UI.timerSummaryText:SetText("Status: |cff888888No active timed run in current instance.|r")
    end
    FormatToggleBtn(UI.btnTmOn, "Timed Runs", c.tmOn)
    UI.btnTmStartMode:SetText("Start: |cff66eeff" .. (TIMER_START_LABELS[c.tmStart or 1] or "First Combat") .. "|r")
    FormatToggleBtn(UI.btnTmReqScaled, "Req. Scaled",   c.tmReqScaled)
    FormatToggleBtn(UI.btnTmDun,       "Dungeons",      c.tmDun)
    FormatToggleBtn(UI.btnTmRaid,      "Raids",         c.tmRaid)
    FormatToggleBtn(UI.btnTmIgnBots,   "Ignore Bot Deaths", c.tmIgnoreBots)
    FormatToggleBtn(UI.btnTmGoldEpic,  "Gold = Epic",   c.tmGoldEpic)
    FormatToggleBtn(UI.btnTmPLoot,     "Use Personal Loot", c.tmUsePLoot)
    FormatToggleBtn(UI.btnTmBots,      "Reward Bots",   c.tmRewardBots)
    for k, eb in pairs(UI.tmBoxes) do
        if k == "tmMult" then SyncEditBoxText(eb, string.format("%.2f", c.tmMult or 1.0))
        else SyncEditBoxText(eb, tostring(c[k] or 0)) end
    end

    -- Tab 5: Target Loot Inspector
    local tg = GSL.target
    if not tg.valid then
        UI.tgtLines[1]:SetText("|cffaaaaaaNo creature currently inspected.|r")
        UI.tgtLines[2]:SetText("|cff888888Target any creature (auto-inspect) or click 'Inspect Target'.|r")
        for i = 3, 8 do UI.tgtLines[i]:SetText("") end
        FormatToggleBtn(UI.btnTgtExcl, "Exclude Creature", false)
    else
        UI.tgtLines[1]:SetText(string.format("|cffffffff%s|r  |  Entry: %d  |  %s",
            tg.name, tg.entry, tg.isBoss and "|cffff5555[BOSS]|r" or "|cffaaaaaa[Non-Boss]|r"))
        UI.tgtLines[2]:SetText(string.format("Level: Native Max %d  ->  Live %d (Delta: %+d)", tg.nativeMax, tg.liveLvl, tg.delta))
        UI.tgtLines[3]:SetText(string.format("Scaled Loot Eligible: %s  |  Excluded: %s",
            tg.eligible and "|cff40ff80YES|r" or "|cffff6666NO|r",
            tg.isExcluded and "|cffff4444YES|r" or "NO"))
        UI.tgtLines[4]:SetText(string.format("Active Loot Pool: |cff66eeff%s|r  |  Item Level Range: |cffffd700%d - %d|r",
            POOL_LABELS[tg.poolMode] or "Disabled", tg.minIlvl, tg.maxIlvl))
        UI.tgtLines[5]:SetText(string.format("Drop Chances: |cff1eff00Uncommon %.1f%%|r  |  |cff0070ddRare %.1f%%|r  |  |cffa335eeEpic %.1f%%|r",
            tg.cU, tg.cR, tg.cE))
        if tg.embId > 0 and tg.embCnt > 0 then
            local en = GetItemInfo(tg.embId) or ("Item #" .. tostring(tg.embId))
            UI.tgtLines[6]:SetText(string.format("Boss Emblem Rule: |cffffd700+%dx %s|r", tg.embCnt, en))
        else
            UI.tgtLines[6]:SetText("Boss Emblem Rule: |cff888888None|r")
        end
        UI.tgtLines[7]:SetText(string.format("Creature Donor Overrides: |cffcccccc%d rule(s)|r", tg.coCnt or 0))
        UI.tgtLines[8]:SetText("Personal Loot Mode Here: |cff40ff80" .. (PLOOT_LABELS[e.pMode] or "Shared") .. "|r")
        FormatToggleBtn(UI.btnTgtExcl, "Exclude Creature", tg.isExcluded)
    end
    UI.btnTgtExclMap:SetText(e.isExcluded and "|cff40ff80Unexclude Current Map|r" or "Exclude Current Map")

    -- Tab 7: Options
    if GlobalScalingLootUIDB then
        for _, cb in ipairs(UI.optCBs) do cb:SetChecked(GlobalScalingLootUIDB[cb.dbKey] and true or false) end
    end
end

--------------------------------------------------------------------------------
-- 5. Draggable Minimap Button + Right-Click Quick LootSpec & Preset Menu
--------------------------------------------------------------------------------

local specDropdown = CreateFrame("Frame", "GSL_SpecDropDown", UIParent, "UIDropDownMenuTemplate")

local function InitSpecDropdown(self, level)
    local info = UIDropDownMenu_CreateInfo()
    info.isTitle = true; info.notCheckable = true
    info.text = "|cff00ccffGlobal Scaling Loot — LootSpec|r"
    UIDropDownMenu_AddButton(info, level)

    for _, sp in ipairs(SPEC_LIST) do
        local item = UIDropDownMenu_CreateInfo()
        item.text = sp.color .. sp.label .. "|r" .. (recSpecs[sp.id] and " *" or "")
        item.checked = (GSL.spec.overrideId == sp.id)
        item.func = function() ChooseLootSpec(sp.key) end
        UIDropDownMenu_AddButton(item, level)
    end
end

UIDropDownMenu_Initialize(specDropdown, InitSpecDropdown, "MENU")

local minimapBtn = CreateFrame("Button", "GSL_MinimapButton", Minimap)
minimapBtn:SetSize(31, 31)
minimapBtn:SetFrameStrata("MEDIUM")
minimapBtn:SetFrameLevel(8)
minimapBtn:RegisterForClicks("LeftButtonUp", "RightButtonUp")
minimapBtn:RegisterForDrag("LeftButton")
minimapBtn:SetHighlightTexture("Interface\\Minimap\\UI-Minimap-ZoomButton-Highlight")

do
    local mmBg = minimapBtn:CreateTexture(nil, "BACKGROUND")
    mmBg:SetTexture("Interface\\Icons\\INV_Misc_PocketWatch_01")
    mmBg:SetSize(20, 20); mmBg:SetPoint("CENTER", 0, 1)

    local mmBorder = minimapBtn:CreateTexture(nil, "OVERLAY")
    mmBorder:SetTexture("Interface\\Minimap\\MiniMap-TrackingBorder")
    mmBorder:SetSize(52, 52); mmBorder:SetPoint("TOPLEFT", 0, 0)
end

UpdateMinimapPosition = function()
    local angle = math.rad((GlobalScalingLootUIDB and GlobalScalingLootUIDB.minimapAngle) or 225)
    minimapBtn:ClearAllPoints()
    minimapBtn:SetPoint("CENTER", Minimap, "CENTER", math.cos(angle) * 80, math.sin(angle) * 80)
end

minimapBtn:SetScript("OnDragStart", function(self)
    self:SetScript("OnUpdate", function()
        local mx, my = Minimap:GetCenter()
        local cx, cy = GetCursorPosition()
        local scale  = Minimap:GetEffectiveScale()
        if GlobalScalingLootUIDB then GlobalScalingLootUIDB.minimapAngle = math.deg(math.atan2(cy / scale - my, cx / scale - mx)) end
        UpdateMinimapPosition()
    end)
end)
minimapBtn:SetScript("OnDragStop", function(self) self:SetScript("OnUpdate", nil) end)

minimapBtn:SetScript("OnClick", function(self, button)
    if button == "RightButton" then ToggleDropDownMenu(1, nil, specDropdown, self, 0, 0)
    else
        if panel:IsShown() then panel:Hide() else RefreshPanelUI(); SelectTab(activeTab); panel:Show() end
    end
end)

minimapBtn:SetScript("OnEnter", function(self)
    GameTooltip:SetOwner(self, "ANCHOR_LEFT")
    GameTooltip:AddLine("|cff00ccffGlobal Scaling Loot|r  |cff888888v2.1.0|r")
    local sp = FindSpecById(GSL.spec.overrideId)
    GameTooltip:AddLine("LootSpec: " .. sp.color .. (GSL.spec.overrideLabel or sp.label) .. "|r", 1, 1, 1)
    GameTooltip:AddLine("Detected: |cffffffff" .. (GSL.spec.detectedLabel or "Unknown") .. "|r", 0.8, 0.8, 0.8)
    GameTooltip:AddLine(string.format("Zone Item Level: %d-%d (%s)", GSL.env.minIlvl, GSL.env.maxIlvl, PLOOT_LABELS[GSL.env.pMode] or "Shared"), 0.7, 0.9, 1.0)
    if GSL.spec.blpBonusPct > 0 then
        GameTooltip:AddLine(string.format("Bad-Luck Protection Bonus: |cff40ff80+%d%%|r", GSL.spec.blpBonusPct), 0.5, 1.0, 0.6)
    end
    GameTooltip:AddLine(" ")
    GameTooltip:AddLine("|cff00ff00Left-Click:|r Open Control Panel", 0.8, 0.8, 0.8)
    GameTooltip:AddLine("|cff00ff00Right-Click:|r Quick LootSpec Menu", 0.8, 0.8, 0.8)
    GameTooltip:Show()
end)
minimapBtn:SetScript("OnLeave", function() GameTooltip:Hide() end)

--------------------------------------------------------------------------------
-- 6. Subtle Creature Tooltip Integration
--------------------------------------------------------------------------------

GameTooltip:HookScript("OnTooltipCleared", function(self) self._gslStamped = nil end)

GameTooltip:HookScript("OnTooltipSetUnit", function(self)
    if self._gslStamped or not GlobalScalingLootUIDB or not GlobalScalingLootUIDB.showUnitTooltip or not GSL.synced then return end
    local _, unit = self:GetUnit()
    if not unit or UnitIsPlayer(unit) or not UnitCanAttack("player", unit) then return end

    local e = GSL.env
    if e.envType == 3 then return end

    local classif = UnitClassification(unit) or "normal"
    local isBossLike = (classif == "worldboss") or (UnitLevel(unit) == -1) or (e.envType >= 1 and classif == "rareelite")

    if e.envType == 1 or e.envType == 2 then
        self._gslStamped = true
        self:AddLine(string.format("|cff00ccff[Global Scaling Loot]|r Item Level %d-%d  |  %s", e.minIlvl, e.maxIlvl, PLOOT_LABELS[e.pMode] or "Shared"), 0.75, 0.90, 1.0)
        if isBossLike and e.embId > 0 and e.embCnt > 0 then
            local embName = GetItemInfo(e.embId) or ("Item #" .. tostring(e.embId))
            self:AddLine(string.format("  Boss Emblem: |cffffd700%dx %s|r", e.embCnt, embName), 1.0, 0.85, 0.25)
        end
        self:Show()
    elseif e.envType == 0 and (classif == "elite" or classif == "rare" or classif == "rareelite") then
        self._gslStamped = true
        self:AddLine(string.format("|cff00ccff[Global Scaling Loot]|r Overworld Scaled Cap: Item Level <= %d", e.maxIlvl), 0.75, 0.90, 1.0)
        self:Show()
    end
end)

--------------------------------------------------------------------------------
-- 7. Protocol Parser (CHAT_MSG_ADDON prefix "GSL") & Event Loop
--------------------------------------------------------------------------------

local function RefreshVisiblePanels()
    if panel:IsShown() then RefreshPanelUI() end
    if UI.blizzPanel and UI.blizzPanel:IsShown() and RefreshBlizzOptionsPanel then RefreshBlizzOptionsPanel() end
end

local function HandleAddonMessage(msg)
    if not msg or msg == "" then return end
    local p = { strsplit("|", msg) }
    local tag = p[1]

    if tag == "SPEC" then
        GSL.synced             = true
        GSL.spec.overrideId    = tonumber(p[2]) or 0
        GSL.spec.overrideLabel = p[3] or "Auto (Active Spec)"
        GSL.spec.detectedLabel = p[4] or "Unknown"
        GSL.spec.blpBonusPct   = tonumber(p[5]) or 0
        RefreshVisiblePanels()

    elseif tag == "ENV" then
        GSL.synced         = true
        local newMapId     = tonumber(p[2]) or 0
        GSL.env.mapId      = newMapId
        GSL.env.diff       = tonumber(p[3]) or 0
        GSL.env.envType    = tonumber(p[4]) or 0
        GSL.env.pMode      = tonumber(p[5]) or 0
        GSL.env.minIlvl    = tonumber(p[6]) or 0
        GSL.env.maxIlvl    = tonumber(p[7]) or 200
        GSL.env.allowEpic  = (tonumber(p[8]) == 1)
        GSL.env.embId      = tonumber(p[9]) or 0
        GSL.env.embCnt     = tonumber(p[10]) or 0
        GSL.env.isExcluded = (tonumber(p[11]) == 1)
        if GSL.env.embId > 0 then RequestItemCache(GSL.env.embId) end
        if newMapId ~= GSL.lastEnvMapId then
            GSL.lastEnvMapId = newMapId
            if GSL.env.envType == 1 or GSL.env.envType == 2 then ShowEnvBanner() end
        end
        RefreshVisiblePanels()

    elseif tag == "CFG1" then
        GSL.synced           = true
        GSL.cfg.enable       = (tonumber(p[2]) == 1)
        GSL.isAdmin          = (tonumber(p[3]) == 1)
        GSL.cfg.owEnable     = (tonumber(p[4]) == 1)
        GSL.cfg.owMaxIlvl    = tonumber(p[5]) or 200
        GSL.cfg.owMaxItems   = tonumber(p[6]) or 1
        GSL.cfg.remOW        = (tonumber(p[7]) == 1)
        GSL.cfg.remDun       = (tonumber(p[8]) == 1)
        GSL.cfg.remRaid      = (tonumber(p[9]) == 1)
        GSL.cfg.remOnlyBonus = (tonumber(p[10]) == 1)
        GSL.cfg.remMinQual   = tonumber(p[11]) or 0
        GSL.cfg.questEnable  = (tonumber(p[12]) == 1)
        GSL.cfg.questMaxLvl  = tonumber(p[13]) or 79
        GSL.cfg.questMaxIlvl = tonumber(p[14]) or 200
        GSL.cfg.questSpec    = (tonumber(p[15]) == 1)
        GSL.cfg.questEpic    = (tonumber(p[16]) == 1)
        GSL.cfg.embEnable    = (tonumber(p[17]) == 1)
        GSL.cfg.embSkip      = (tonumber(p[18]) == 1)
        GSL.cfg.creatureOv   = (tonumber(p[19]) == 1)
        GSL.cfg.chestOv      = (tonumber(p[20]) == 1)
        RefreshVisiblePanels()

    elseif tag == "CFG2" then
        local keys = { "dn", "dh", "rn", "rh" }
        for i, k in ipairs(keys) do
            local b = 2 + (i - 1) * 5
            GSL.cfg[k] = {
                on   = (tonumber(p[b]) == 1),
                minI = tonumber(p[b + 1]) or 0,
                maxI = tonumber(p[b + 2]) or 200,
                epic = (tonumber(p[b + 3]) == 1),
                bMax = tonumber(p[b + 4]) or 1,
            }
        end
        RefreshVisiblePanels()

    elseif tag == "CFG3" then
        GSL.cfg.plMode       = tonumber(p[2]) or 0
        GSL.cfg.plOW         = (tonumber(p[3]) == 1)
        GSL.cfg.plDun        = (tonumber(p[4]) == 1)
        GSL.cfg.plRaid       = (tonumber(p[5]) == 1)
        GSL.cfg.plBossOnly   = (tonumber(p[6]) == 1)
        GSL.cfg.plSolo       = (tonumber(p[7]) == 1)
        GSL.cfg.plArmor      = tonumber(p[8]) or 1
        GSL.cfg.plWeapons    = (tonumber(p[9]) == 1)
        GSL.cfg.plSpec       = (tonumber(p[10]) == 1)
        GSL.cfg.plNoDup      = (tonumber(p[11]) == 1)
        GSL.cfg.plBlp        = (tonumber(p[12]) == 1)
        GSL.cfg.plBlpStep    = tonumber(p[13]) or 10
        GSL.cfg.plMult       = tonumber(p[14]) or 1.0
        GSL.cfg.plMax        = tonumber(p[15]) or 1
        GSL.cfg.gqdOn        = (tonumber(p[16]) == 1)
        GSL.cfg.gqdOW        = (tonumber(p[17]) == 1)
        GSL.cfg.gqdDun       = (tonumber(p[18]) == 1)
        GSL.cfg.gqdRaid      = (tonumber(p[19]) == 1)
        GSL.cfg.tmOn         = (tonumber(p[20]) == 1)
        GSL.cfg.tmStart      = tonumber(p[21]) or 1
        GSL.cfg.tmDun        = (tonumber(p[22]) == 1)
        GSL.cfg.tmRaid       = (tonumber(p[23]) == 1)
        GSL.cfg.tmReqScaled  = (tonumber(p[24]) == 1)
        GSL.cfg.tmMult       = tonumber(p[25]) or 1.0
        GSL.cfg.tmBossPct    = tonumber(p[26]) or 100
        GSL.cfg.tmDeathPen   = tonumber(p[27]) or 0
        GSL.cfg.tmIgnoreBots = (tonumber(p[28]) == 1)
        GSL.cfg.tmGoldEpic   = (tonumber(p[29]) == 1)
        GSL.cfg.tmUsePLoot   = (tonumber(p[30]) == 1)
        GSL.cfg.tmRewardBots = (tonumber(p[31]) == 1)
        GSL.cfg.tmGoldEmb    = tonumber(p[32]) or 3
        GSL.cfg.tmGoldGear   = tonumber(p[33]) or 2
        GSL.cfg.tmSilverEmb  = tonumber(p[34]) or 2
        GSL.cfg.tmSilverGear = tonumber(p[35]) or 1
        GSL.cfg.tmBronzeEmb  = tonumber(p[36]) or 1
        GSL.cfg.tmBronzeGear = tonumber(p[37]) or 0
        RefreshVisiblePanels()

    elseif tag == "TARGET" and p[2] == "NONE" then
        GSL.target.valid = false
        RefreshVisiblePanels()

    elseif tag == "TGT" then
        GSL.target.valid      = true
        GSL.target.entry      = tonumber(p[2]) or 0
        GSL.target.isBoss     = (tonumber(p[3]) == 1)
        GSL.target.isExcluded = (tonumber(p[4]) == 1)
        GSL.target.eligible   = (tonumber(p[5]) == 1)
        GSL.target.nativeMax  = tonumber(p[6]) or 0
        GSL.target.liveLvl    = tonumber(p[7]) or 0
        GSL.target.delta      = tonumber(p[8]) or 0
        GSL.target.poolMode   = tonumber(p[9]) or 0
        GSL.target.minIlvl    = tonumber(p[10]) or 0
        GSL.target.maxIlvl    = tonumber(p[11]) or 200
        GSL.target.cU         = tonumber(p[12]) or 0
        GSL.target.cR         = tonumber(p[13]) or 0
        GSL.target.cE         = tonumber(p[14]) or 0
        GSL.target.embId      = tonumber(p[15]) or 0
        GSL.target.embCnt     = tonumber(p[16]) or 0
        GSL.target.coCnt      = tonumber(p[17]) or 0
        GSL.target.name       = p[18] or "Unknown"
        if GSL.target.embId > 0 then RequestItemCache(GSL.target.embId) end
        RefreshVisiblePanels()

    elseif tag == "LOOT" then
        QueueLootToast(p[2] or "PERSONAL", tonumber(p[3]) or 0, tonumber(p[4]) or 1)

    elseif tag == "TIMER" then
        if p[2] == "START" then
            GSL.timer.active = true; GSL.timer.finished = false; GSL.timer.demo = false
            GSL.timer.mapId = tonumber(p[3]) or 0
            GSL.timer.zoneName = GetRealZoneText() or ("Map #" .. tostring(GSL.timer.mapId))
            GSL.timer.baseElapsed = tonumber(p[4]) or 0
            GSL.timer.syncTimestamp = GetTime()
            GSL.timer.goldSec = tonumber(p[5]) or 0
            GSL.timer.silverSec = tonumber(p[6]) or 0
            GSL.timer.bronzeSec = tonumber(p[7]) or 0
            GSL.timer.bossKilled = tonumber(p[8]) or 0
            GSL.timer.reqBosses = tonumber(p[9]) or 1
            GSL.timer.trashKilled = tonumber(p[10]) or 0
            GSL.timer.reqTrash = tonumber(p[11]) or 0
            GSL.timer.deaths = tonumber(p[12]) or 0
            GSL.timer.penaltySec = tonumber(p[13]) or 0
            GSL.timer.curTier = tonumber(p[14]) or 3
            RefreshTimerHUD(); RefreshVisiblePanels()

        elseif p[2] == "UPD" and GSL.timer.active and not GSL.timer.demo then
            local prevTier = GSL.timer.curTier
            GSL.timer.baseElapsed = tonumber(p[3]) or GSL.timer.baseElapsed
            GSL.timer.syncTimestamp = GetTime()
            GSL.timer.bossKilled = tonumber(p[4]) or GSL.timer.bossKilled
            GSL.timer.reqBosses = tonumber(p[5]) or GSL.timer.reqBosses
            GSL.timer.trashKilled = tonumber(p[6]) or GSL.timer.trashKilled
            GSL.timer.reqTrash = tonumber(p[7]) or GSL.timer.reqTrash
            GSL.timer.deaths = tonumber(p[8]) or GSL.timer.deaths
            GSL.timer.penaltySec = tonumber(p[9]) or GSL.timer.penaltySec
            GSL.timer.curTier = tonumber(p[10]) or GSL.timer.curTier
            if prevTier and GSL.timer.curTier < prevTier then SafePlaySound("RaidWarning") end
            RefreshTimerHUD(); RefreshVisiblePanels()

        elseif p[2] == "END" then
            GSL.timer.active = false; GSL.timer.finished = true; GSL.timer.demo = false
            GSL.timer.endMedal = tonumber(p[3]) or 0
            GSL.timer.endElapsed = tonumber(p[4]) or 0
            GSL.timer.deaths = tonumber(p[5]) or GSL.timer.deaths
            GSL.timer.endEmblems = tonumber(p[6]) or 0
            GSL.timer.endGearRolls = tonumber(p[7]) or 0
            GSL.timer.endHideAt = GetTime() + 18.0
            RefreshTimerHUD(); RefreshVisiblePanels()
            SafePlaySound(GSL.timer.endMedal > 0 and "QUESTCOMPLETED" or "igQuestFailed")

        elseif p[2] == "STOP" and not GSL.timer.demo then
            GSL.timer.active = false; GSL.timer.finished = false
            timerHUD:Hide(); RefreshVisiblePanels()
        end
    end
end

local eventFrame = CreateFrame("Frame")
eventFrame:RegisterEvent("ADDON_LOADED")
eventFrame:RegisterEvent("PLAYER_ENTERING_WORLD")
eventFrame:RegisterEvent("ZONE_CHANGED_NEW_AREA")
eventFrame:RegisterEvent("ACTIVE_TALENT_GROUP_CHANGED")
eventFrame:RegisterEvent("PLAYER_TARGET_CHANGED")
eventFrame:RegisterEvent("CHAT_MSG_ADDON")

local pendingSyncAt = 0
local pendingTargetSyncAt = 0
local pendingRestoreSpecAt = 0
local uiTickAccum = 0

local function InitSavedVariables()
    if type(GlobalScalingLootUIDB) ~= "table" then GlobalScalingLootUIDB = {} end
    for k, v in pairs(DEFAULT_DB) do if GlobalScalingLootUIDB[k] == nil then GlobalScalingLootUIDB[k] = v end end
    if type(GlobalScalingLootUICharDB) ~= "table" then GlobalScalingLootUICharDB = {} end
    for k, v in pairs(DEFAULT_CHAR_DB) do if GlobalScalingLootUICharDB[k] == nil then GlobalScalingLootUICharDB[k] = v end end

    if type(GlobalScalingLootUIDB.timerPoint) == "table" then
        local tp = GlobalScalingLootUIDB.timerPoint
        timerHUD:ClearAllPoints()
        timerHUD:SetPoint(tp[1] or "TOPRIGHT", UIParent, tp[3] or "TOPRIGHT", tp[4] or -220, tp[5] or -140)
    end
    if type(GlobalScalingLootUIDB.panelPoint) == "table" then
        local pp = GlobalScalingLootUIDB.panelPoint
        panel:ClearAllPoints()
        panel:SetPoint(pp[1] or "CENTER", UIParent, pp[3] or "CENTER", pp[4] or 0, pp[5] or 0)
    end

    UpdateMinimapPosition()
    if GlobalScalingLootUIDB.showMinimap then minimapBtn:Show() else minimapBtn:Hide() end
end

eventFrame:SetScript("OnEvent", function(self, event, arg1, arg2)
    if event == "ADDON_LOADED" and arg1 == ADDON_NAME then
        InitSavedVariables()
        SelectTab(1)
        if UI.gmLevelBox then UI.gmLevelBox:SetText(tostring(UnitLevel("player") or 80)) end

    elseif event == "PLAYER_ENTERING_WORLD" then
        pendingSyncAt = GetTime() + 1.5
        if not GSL.appliedSavedSpec and GlobalScalingLootUICharDB then
            local saved = GlobalScalingLootUICharDB.savedLootSpec
            if saved and saved ~= "" and saved ~= "auto" then pendingRestoreSpecAt = GetTime() + 2.2
            else GSL.appliedSavedSpec = true end
        end

    elseif event == "ZONE_CHANGED_NEW_AREA" or event == "ACTIVE_TALENT_GROUP_CHANGED" then
        pendingSyncAt = GetTime() + 1.0

    elseif event == "PLAYER_TARGET_CHANGED" then
        if not UnitExists("target") or UnitIsPlayer("target") then
            GSL.target.valid = false; GSL.lastTargetGuid = ""
            RefreshVisiblePanels()
        elseif GlobalScalingLootUIDB and GlobalScalingLootUIDB.autoTargetSync and GSL.synced then
            local g = UnitGUID("target") or ""
            if g ~= "" and g ~= GSL.lastTargetGuid then
                GSL.lastTargetGuid = g
                pendingTargetSyncAt = GetTime() + 0.30
            end
        end

    elseif event == "CHAT_MSG_ADDON" and arg1 == ADDON_PREFIX then
        HandleAddonMessage(arg2)
    end
end)

eventFrame:SetScript("OnUpdate", function(self, elapsed)
    local now = GetTime()
    if pendingSyncAt > 0 and now >= pendingSyncAt then
        pendingSyncAt = 0; SendServerCmd(".gsloot sync")
    end
    if pendingTargetSyncAt > 0 and now >= pendingTargetSyncAt then
        pendingTargetSyncAt = 0
        if UnitExists("target") and not UnitIsPlayer("target") then SendServerCmd(".gsloot sync target") end
    end
    if pendingRestoreSpecAt > 0 and now >= pendingRestoreSpecAt then
        pendingRestoreSpecAt = 0; GSL.appliedSavedSpec = true
        local saved = GlobalScalingLootUICharDB and GlobalScalingLootUICharDB.savedLootSpec
        if saved and saved ~= "" and saved ~= "auto" then SendServerCmd(".gsloot lootspec " .. saved) end
    end

    if #GSL.pendingToasts > 0 then
        for i = #GSL.pendingToasts, 1, -1 do
            local p = GSL.pendingToasts[i]
            local name, link, quality, _, _, _, _, _, _, texture = GetItemInfo(p.itemId)
            if name and link then
                table.remove(GSL.pendingToasts, i)
                DisplayToastNow(p.sourceTag, p.itemId, p.count, name, link, quality, texture)
            elseif now >= p.deadline then
                table.remove(GSL.pendingToasts, i)
                DisplayToastNow(p.sourceTag, p.itemId, p.count, "Item #" .. tostring(p.itemId), nil, 1, nil)
            end
        end
    end

    local needToastLayout = false
    for i = 1, MAX_TOASTS do
        local f = toastFrames[i]
        if f and f:IsShown() and f.expireAt then
            local rem = f.expireAt - now
            if rem <= 0 then f:Hide(); needToastLayout = true elseif rem < 1.0 then f:SetAlpha(rem) end
        end
    end
    if needToastLayout then LayoutToasts() end

    if envBanner:IsShown() and envBanner.hideAt > 0 then
        local rem = envBanner.hideAt - now
        if rem <= 0 then envBanner:Hide() elseif rem < 1.0 then envBanner:SetAlpha(rem) end
    end

    uiTickAccum = uiTickAccum + elapsed
    if uiTickAccum >= 0.5 then
        uiTickAccum = 0
        if GSL.timer.active then
            RefreshTimerHUD()
            if panel:IsShown() and activeTab == 4 then RefreshPanelUI() end
        elseif GSL.timer.finished and GSL.timer.endHideAt > 0 and now >= GSL.timer.endHideAt then
            GSL.timer.finished = false; timerHUD:Hide()
        end
    end
end)

--------------------------------------------------------------------------------
-- 8. Blizzard Interface -> AddOns Options Panel (355px safe width)
--------------------------------------------------------------------------------

do
    local blizzPanel = CreateFrame("Frame", "GSL_InterfaceOptionsPanel", UIParent)
    blizzPanel.name = "Global Scaling Loot"
    UI.blizzPanel = blizzPanel

    local bpTitle = blizzPanel:CreateFontString(nil, "ARTWORK", "GameFontNormalLarge")
    bpTitle:SetPoint("TOPLEFT", 16, -16)
    bpTitle:SetText("|cff00ccffGlobal Scaling Loot UI|r  |cff888888v2.1.0|r")

    local bpSub = blizzPanel:CreateFontString(nil, "ARTWORK", "GameFontHighlightSmall")
    bpSub:SetPoint("TOPLEFT", bpTitle, "BOTTOMLEFT", 0, -6)
    bpSub:SetWidth(355); bpSub:SetJustifyH("LEFT")
    bpSub:SetText("Companion UI for mod-global-scaling-loot: 6 Loot Presets, Live RAM Drop/iLvl/Emblem/Cleanup Tuning, Personal Loot & Bad-Luck Protection, Timed Runs HUD, Target Inspector, and Loot Log.")

    UI.bpStatus = blizzPanel:CreateFontString(nil, "ARTWORK", "GameFontHighlightSmall")
    UI.bpStatus:SetPoint("TOPLEFT", bpSub, "BOTTOMLEFT", 0, -10)
    UI.bpStatus:SetWidth(355); UI.bpStatus:SetJustifyH("LEFT")

    local bpOpenBtn = CreateFrame("Button", nil, blizzPanel, "UIPanelButtonTemplate")
    bpOpenBtn:SetSize(175, 22); bpOpenBtn:SetPoint("TOPLEFT", UI.bpStatus, "BOTTOMLEFT", 0, -10)
    bpOpenBtn:SetText("Open Control Panel (/gsl)")
    bpOpenBtn:SetScript("OnClick", function()
        if InterfaceOptionsFrame and InterfaceOptionsFrame:IsShown() then InterfaceOptionsFrame:Hide() end
        RefreshPanelUI(); SelectTab(activeTab); panel:Show()
    end)

    local bpSyncBtn = CreateFrame("Button", nil, blizzPanel, "UIPanelButtonTemplate")
    bpSyncBtn:SetSize(145, 22); bpSyncBtn:SetPoint("LEFT", bpOpenBtn, "RIGHT", 8, 0)
    bpSyncBtn:SetText("Resync (.gsloot)")
    bpSyncBtn:SetScript("OnClick", function() SendServerCmd(".gsloot sync"); PrintMsg("Requested fresh sync.") end)

    local bpOptHeader = blizzPanel:CreateFontString(nil, "ARTWORK", "GameFontNormal")
    bpOptHeader:SetPoint("TOPLEFT", bpOpenBtn, "BOTTOMLEFT", 0, -14)
    bpOptHeader:SetText("Display & Tracking Options")

    UI.bpCheckboxes = {}
    local bpCheckboxDefs = {
        { label = "Show Loot Toast notifications",                  dbKey = "showToasts" },
        { label = "Show Instance Rules Banner on entry",            dbKey = "showEnvBanner" },
        { label = "Show scaling loot details on creature tooltips", dbKey = "showUnitTooltip" },
        { label = "Auto-inspect targeted creatures in real time",   dbKey = "autoTargetSync" },
        { label = "Play subtle sound on loot toasts & alerts",      dbKey = "playSounds" },
        { label = "Lock Timed Run HUD position",                    dbKey = "lockTimerHUD" },
        { label = "Show Minimap button",                            dbKey = "showMinimap", isMinimap = true },
    }
    for idx, def in ipairs(bpCheckboxDefs) do
        local cb = CreateFrame("CheckButton", "GSL_BlizzOptCB" .. idx, blizzPanel, "UICheckButtonTemplate")
        cb:SetSize(20, 20); cb:SetPoint("TOPLEFT", bpOptHeader, "BOTTOMLEFT", 0, -4 - (idx - 1) * 22)
        local lbl = cb:CreateFontString(nil, "ARTWORK", "GameFontHighlightSmall")
        lbl:SetPoint("LEFT", cb, "RIGHT", 4, 0); lbl:SetText(def.label)
        cb.dbKey = def.dbKey
        cb:SetScript("OnClick", function(self)
            local val = self:GetChecked() and true or false
            if GlobalScalingLootUIDB then GlobalScalingLootUIDB[def.dbKey] = val end
            if def.isMinimap and GSL_MinimapButton then
                if val then GSL_MinimapButton:Show() else GSL_MinimapButton:Hide() end
            end
            if panel:IsShown() then RefreshPanelUI() end
        end)
        UI.bpCheckboxes[idx] = cb
    end

    local bpDemoBtn = CreateFrame("Button", nil, blizzPanel, "UIPanelButtonTemplate")
    bpDemoBtn:SetSize(165, 22); bpDemoBtn:SetPoint("TOPLEFT", bpOptHeader, "BOTTOMLEFT", 0, -168); bpDemoBtn:SetText("Preview HUD & Toast")
    bpDemoBtn:SetScript("OnClick", function() UI.btnDemo:Click() end)

    local bpResetBtn = CreateFrame("Button", nil, blizzPanel, "UIPanelButtonTemplate")
    bpResetBtn:SetSize(170, 22); bpResetBtn:SetPoint("LEFT", bpDemoBtn, "RIGHT", 8, 0); bpResetBtn:SetText("Reset Window Positions")
    bpResetBtn:SetScript("OnClick", function() UI.btnResetPos:Click() end)

    RefreshBlizzOptionsPanel = function()
        local syncStr = GSL.synced and "|cff40ff80Synced|r" or "|cffffaa00Waiting sync...|r"
        local sp = FindSpecById(GSL.spec.overrideId)
        UI.bpStatus:SetText(string.format("Server: %s   |   LootSpec: %s%s|r\nDetected active spec: |cffffffff%s|r   |   Bad-Luck Bonus: +%d%%",
            syncStr, sp.color, GSL.spec.overrideLabel or sp.label, GSL.spec.detectedLabel or "Unknown", GSL.spec.blpBonusPct or 0))
        if GlobalScalingLootUIDB then
            for _, cb in ipairs(UI.bpCheckboxes) do cb:SetChecked(GlobalScalingLootUIDB[cb.dbKey] and true or false) end
        end
    end

    blizzPanel:SetScript("OnShow", RefreshBlizzOptionsPanel)
    blizzPanel.refresh = RefreshBlizzOptionsPanel
    InterfaceOptions_AddCategory(blizzPanel)
end

--------------------------------------------------------------------------------
-- 9. Slash Commands (/gsl | /gsloot)
--------------------------------------------------------------------------------

SLASH_GSLUI1 = "/gsl"
SLASH_GSLUI2 = "/gsloot"
SlashCmdList["GSLUI"] = function(msg)
    msg = string.lower(string.gsub(msg or "", "^%s*(.-)%s*$", "%1"))
    local cmd, arg = string.match(msg, "^(%S+)%s*(.*)$")
    cmd = cmd or ""

    if cmd == "" or cmd == "ui" or cmd == "config" or cmd == "overview" then
        if panel:IsShown() and cmd == "" then panel:Hide() else RefreshPanelUI(); SelectTab(1); panel:Show() end
    elseif cmd == "drops" or cmd == "tiers" or cmd == "emblems" then
        SelectTab(2); panel:Show()
    elseif cmd == "personal" or cmd == "ploot" then
        SelectTab(3); panel:Show()
    elseif cmd == "timer" or cmd == "timers" then
        if arg and arg ~= "" then SendServerCmd(".gsloot timer " .. arg)
        else SelectTab(4); panel:Show() end
    elseif cmd == "target" or cmd == "inspect" or cmd == "test" then
        SendServerCmd(".gsloot sync target")
        SelectTab(5); panel:Show()
    elseif cmd == "log" or cmd == "history" then
        SelectTab(6); panel:Show()
    elseif cmd == "options" or cmd == "opt" then
        SelectTab(7); panel:Show()
    elseif cmd == "sync" then
        SendServerCmd(".gsloot sync"); PrintMsg("Sync requested.")
    elseif cmd == "spec" or cmd == "lootspec" then
        if arg and arg ~= "" then ChooseLootSpec(arg)
        else ToggleDropDownMenu(1, nil, specDropdown, minimapBtn, 0, 0) end
    elseif cmd == "demo" then
        UI.btnDemo:Click()
    elseif cmd == "minimap" then
        GlobalScalingLootUIDB.showMinimap = not GlobalScalingLootUIDB.showMinimap
        if GlobalScalingLootUIDB.showMinimap then minimapBtn:Show() else minimapBtn:Hide() end
        PrintMsg("Minimap button " .. (GlobalScalingLootUIDB.showMinimap and "shown." or "hidden."))
    else
        PrintMsg("Commands: /gsl | drops | personal | timer [start|stop|status] | target | log | options | spec <role> | sync | demo | minimap")
    end
end
