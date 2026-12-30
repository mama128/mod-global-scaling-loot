--------------------------------------------------------------------------------
-- GlobalScalingLootUI (WoW 3.3.5a Companion Addon for mod-global-scaling-loot)
-- Zero MPQ / Zero SQL - Real-time sync via CHAT_MSG_ADDON (prefix "GSL")
--------------------------------------------------------------------------------

local ADDON_NAME   = "GlobalScalingLootUI"
local ADDON_PREFIX = "GSL"

-- Spec definitions matching server LootSpecOverride enum (0..8)
local SPEC_LIST = {
    { id = 0, key = "auto",      label = "Auto (Active Spec)", short = "Auto",      color = "|cff00ccff" },
    { id = 1, key = "any",       label = "Any (Unfiltered)",   short = "Any",       color = "|cffcccccc" },
    { id = 2, key = "melee_str", label = "Melee (Str)",        short = "Melee Str", color = "|cffff7d0a" },
    { id = 3, key = "tank_str",  label = "Tank (Str)",         short = "Tank Str",  color = "|cffc79c6e" },
    { id = 4, key = "melee_agi", label = "Melee (Agi)",        short = "Melee Agi", color = "|cfffff569" },
    { id = 5, key = "tank_agi",  label = "Tank (Agi)",         short = "Tank Agi",  color = "|cffabd473" },
    { id = 6, key = "ranged",    label = "Ranged (Agi)",       short = "Ranged",    color = "|cffabd473" },
    { id = 7, key = "caster",    label = "Caster DPS",         short = "Caster",    color = "|cff69ccf0" },
    { id = 8, key = "healer",    label = "Healer",             short = "Healer",    color = "|cff40ff80" },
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

local PLOOT_LABELS = {
    [0] = "Shared Corpse Loot",
    [1] = "Personal Loot (On Kill)",
    [2] = "Personal Loot (On Click)",
}

local MEDAL_INFO = {
    [0] = { label = "Expired", color = "|cffff4444", r = 0.90, g = 0.25, b = 0.25 },
    [1] = { label = "Bronze",  color = "|cffcd7f32", r = 0.80, g = 0.50, b = 0.20 },
    [2] = { label = "Silver",  color = "|cffd8e2eb", r = 0.82, g = 0.86, b = 0.92 },
    [3] = { label = "Gold",    color = "|cffffd700", r = 1.00, g = 0.84, b = 0.00 },
}

local TOAST_SOURCES = {
    PERSONAL     = { label = "Personal Loot",  r = 0.20, g = 0.85, b = 1.00 },
    QUEST        = { label = "Scaled Quest",   r = 1.00, g = 0.82, b = 0.20 },
    TIMER_GOLD   = { label = "Timer: Gold",    r = 1.00, g = 0.84, b = 0.00 },
    TIMER_SILVER = { label = "Timer: Silver",  r = 0.82, g = 0.86, b = 0.92 },
    TIMER_BRONZE = { label = "Timer: Bronze",  r = 0.80, g = 0.50, b = 0.20 },
    DEMO         = { label = "Preview Toast",  r = 0.40, g = 1.00, b = 0.60 },
}

local DEFAULT_DB = {
    showMinimap      = true,
    minimapAngle     = 225,
    showToasts       = true,
    playSounds       = true,
    showUnitTooltip  = true,
    showEnvBanner    = true,
    lockTimerHUD     = false,
    timerPoint       = { "TOPRIGHT", "UIParent", "TOPRIGHT", -220, -140 },
    panelPoint       = { "CENTER",   "UIParent", "CENTER",   0,    0    },
    toastPoint       = { "TOP",      "UIParent", "TOP",      0,    -130 },
}

local DEFAULT_CHAR_DB = {
    savedLootSpec = "auto",
}

local GSL = {
    synced = false,
    spec = {
        overrideId    = 0,
        overrideLabel = "Auto (Active Spec)",
        detectedLabel = "Unknown",
    },
    env = {
        mapId     = 0,
        diff      = 0,
        envType   = 0,
        pMode     = 0,
        minIlvl   = 0,
        maxIlvl   = 200,
        allowEpic = false,
        embId     = 0,
        embCnt    = 0,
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
    pendingToasts    = {},
    lastEnvMapId     = -1,
    appliedSavedSpec = false,
}

--------------------------------------------------------------------------------
-- Utility helpers (WoW 3.3.5a Lua 5.1 safe)
--------------------------------------------------------------------------------

local function PrintMsg(msg)
    DEFAULT_CHAT_FRAME:AddMessage("|cff00ccff[GSL]|r " .. tostring(msg))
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
    if h > 0 then
        return string.format("%d:%02d:%02d", h, m, s)
    end
    return string.format("%02d:%02d", m, s)
end

local function SendServerCmd(cmd)
    if not cmd or cmd == "" then
        return
    end
    SendChatMessage(cmd, "SAY")
end

local function GetDiffLabel(envType, diff)
    if envType == 1 then
        return (diff == 1) and "Heroic" or "Normal"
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
        if sp.id == id then
            return sp
        end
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

-- Hidden tooltip to warm up uncached items on WoW 3.3.5a clients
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
local blizzPanel
local RefreshBlizzOptionsPanel

--------------------------------------------------------------------------------
-- 1. Movable Timed Instance Run HUD (Gold / Silver / Bronze)
--------------------------------------------------------------------------------

local timerHUD = CreateFrame("Frame", "GSL_TimerHUD", UIParent)
timerHUD:SetSize(244, 134)
timerHUD:SetPoint("TOPRIGHT", UIParent, "TOPRIGHT", -220, -140)
timerHUD:SetFrameStrata("MEDIUM")
timerHUD:SetClampedToScreen(true)
timerHUD:EnableMouse(true)
timerHUD:SetMovable(true)
timerHUD:RegisterForDrag("LeftButton")
ApplyBackdrop(timerHUD, 0.90, 1.0, 0.84, 0.0)
timerHUD:Hide()

timerHUD:SetScript("OnDragStart", function(self)
    if GlobalScalingLootUIDB and GlobalScalingLootUIDB.lockTimerHUD then
        return
    end
    self:StartMoving()
end)

timerHUD:SetScript("OnDragStop", function(self)
    self:StopMovingOrSizing()
    local pt, _, relPt, x, y = self:GetPoint()
    if GlobalScalingLootUIDB then
        GlobalScalingLootUIDB.timerPoint = { pt, "UIParent", relPt, math.floor(x + 0.5), math.floor(y + 0.5) }
    end
end)

local hudTitle = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontNormal")
hudTitle:SetPoint("TOPLEFT", 10, -8)
hudTitle:SetPoint("TOPRIGHT", -26, -8)
hudTitle:SetJustifyH("LEFT")
hudTitle:SetText("Timed Instance Run")

local hudCloseBtn = CreateFrame("Button", nil, timerHUD, "UIPanelCloseButton")
hudCloseBtn:SetSize(20, 20)
hudCloseBtn:SetPoint("TOPRIGHT", -2, -2)
hudCloseBtn:SetScript("OnClick", function()
    timerHUD:Hide()
end)

local hudTierText = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontHighlightLarge")
hudTierText:SetPoint("TOPLEFT", 10, -25)
hudTierText:SetText("|cffffd700Gold|r")

local hudTimeText = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontHighlightLarge")
hudTimeText:SetPoint("TOPRIGHT", -10, -25)
hudTimeText:SetJustifyH("RIGHT")
hudTimeText:SetText("00:00")

local hudBarBG = CreateFrame("Frame", nil, timerHUD)
hudBarBG:SetPoint("TOPLEFT", 10, -48)
hudBarBG:SetPoint("TOPRIGHT", -10, -48)
hudBarBG:SetHeight(14)
hudBarBG:SetBackdrop({
    bgFile   = "Interface\\Buttons\\WHITE8x8",
    edgeFile = "Interface\\Tooltips\\UI-Tooltip-Border",
    tile     = false,
    edgeSize = 8,
    insets   = { left = 1, right = 1, top = 1, bottom = 1 },
})
hudBarBG:SetBackdropColor(0.08, 0.08, 0.08, 0.95)
hudBarBG:SetBackdropBorderColor(0.35, 0.35, 0.35, 0.90)

local hudBar = CreateFrame("StatusBar", nil, hudBarBG)
hudBar:SetPoint("TOPLEFT", 2, -2)
hudBar:SetPoint("BOTTOMRIGHT", -2, 2)
hudBar:SetStatusBarTexture("Interface\\TargetingFrame\\UI-StatusBar")
hudBar:SetMinMaxValues(0, 1)
hudBar:SetValue(1)

local hudBarText = hudBar:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
hudBarText:SetPoint("CENTER", 0, 0)
hudBarText:SetText("Remaining: 20:00")

local hudLimitsText = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontNormalSmall")
hudLimitsText:SetPoint("TOPLEFT", 10, -67)
hudLimitsText:SetPoint("TOPRIGHT", -10, -67)
hudLimitsText:SetJustifyH("LEFT")
hudLimitsText:SetText("")

local hudProgressText = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
hudProgressText:SetPoint("TOPLEFT", 10, -83)
hudProgressText:SetPoint("TOPRIGHT", -10, -83)
hudProgressText:SetJustifyH("LEFT")
hudProgressText:SetText("Bosses: 0/1")

local hudDeathsText = timerHUD:CreateFontString(nil, "OVERLAY", "GameFontNormalSmall")
hudDeathsText:SetPoint("TOPLEFT", 10, -98)
hudDeathsText:SetPoint("TOPRIGHT", -10, -98)
hudDeathsText:SetJustifyH("LEFT")
hudDeathsText:SetText("")

local hudStopBtn = CreateFrame("Button", nil, timerHUD, "UIPanelButtonTemplate")
hudStopBtn:SetSize(62, 18)
hudStopBtn:SetPoint("BOTTOMRIGHT", -8, 7)
hudStopBtn:SetText("Stop")
hudStopBtn:SetScript("OnClick", function()
    if GSL.timer.demo then
        GSL.timer.active   = false
        GSL.timer.finished = false
        GSL.timer.demo     = false
        timerHUD:Hide()
    else
        SendServerCmd(".gsloot timer stop")
    end
end)

local hudStatusBtn = CreateFrame("Button", nil, timerHUD, "UIPanelButtonTemplate")
hudStatusBtn:SetSize(62, 18)
hudStatusBtn:SetPoint("RIGHT", hudStopBtn, "LEFT", -4, 0)
hudStatusBtn:SetText("Status")
hudStatusBtn:SetScript("OnClick", function()
    SendServerCmd(".gsloot timer status")
end)

local function GetCurrentTimerElapsed()
    if not GSL.timer.active then
        return GSL.timer.endElapsed or 0
    end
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
    if not t.active and not t.finished then
        timerHUD:Hide()
        return
    end

    timerHUD:Show()
    local zone = (t.zoneName and t.zoneName ~= "") and t.zoneName or (GetRealZoneText() or "Instance")
    hudTitle:SetText("|cffffffff" .. zone .. "|r" .. (t.demo and " |cff88ff88(Demo)|r" or ""))

    if t.finished then
        local mInfo = MEDAL_INFO[t.endMedal] or MEDAL_INFO[0]
        timerHUD:SetBackdropBorderColor(mInfo.r, mInfo.g, mInfo.b, 0.95)
        hudTierText:SetText(mInfo.color .. mInfo.label .. "|r")
        hudTimeText:SetText(FormatTime(t.endElapsed))
        hudBar:SetMinMaxValues(0, 1)
        hudBar:SetValue(t.endMedal > 0 and 1 or 0)
        hudBar:SetStatusBarColor(mInfo.r, mInfo.g, mInfo.b)
        hudBarText:SetText(t.endMedal > 0 and "Run Completed!" or "Time Expired")
        hudLimitsText:SetText(string.format("|cffccccccDeaths: %d|r", t.deaths or 0))
        if t.endMedal > 0 then
            hudProgressText:SetText(string.format("|cff40ff80Bonus: +%d Emblem(s), +%d Gear Roll(s)|r", t.endEmblems or 0, t.endGearRolls or 0))
        else
            hudProgressText:SetText("|cffff6666No bonus medal earned.|r")
        end
        hudDeathsText:SetText("|cff999999Click X to dismiss.|r")
        hudStopBtn:Hide()
        hudStatusBtn:Hide()
        return
    end

    hudStopBtn:Show()
    hudStatusBtn:Show()

    local elapsed = GetCurrentTimerElapsed()
    local tier, remSec, spanSec = ComputeClientTier(elapsed, t.goldSec, t.silverSec, t.bronzeSec)
    local mInfo = MEDAL_INFO[tier] or MEDAL_INFO[0]

    timerHUD:SetBackdropBorderColor(mInfo.r, mInfo.g, mInfo.b, 0.95)
    hudTierText:SetText(mInfo.color .. mInfo.label .. "|r")
    hudTimeText:SetText(FormatTime(elapsed))

    hudBar:SetMinMaxValues(0, math.max(1, spanSec))
    hudBar:SetValue(math.max(0, math.min(spanSec, remSec)))
    hudBar:SetStatusBarColor(mInfo.r, mInfo.g, mInfo.b)
    hudBarText:SetText(tier > 0 and ("-" .. FormatTime(remSec) .. " (" .. mInfo.label .. ")") or "Expired")

    local parts = {}
    if t.goldSec > 0 then table.insert(parts, "|cffffd700G:" .. FormatTime(t.goldSec) .. "|r") end
    if t.silverSec > 0 then table.insert(parts, "|cffd8e2ebS:" .. FormatTime(t.silverSec) .. "|r") end
    if t.bronzeSec > 0 then table.insert(parts, "|cffcd7f32B:" .. FormatTime(t.bronzeSec) .. "|r") end
    hudLimitsText:SetText(table.concat(parts, "  "))

    local prog = string.format("Bosses: |cff00ff88%d / %d|r", t.bossKilled or 0, t.reqBosses or 1)
    if (t.reqTrash or 0) > 0 then
        prog = prog .. string.format("   Trash: |cff66ccff%d / %d|r", t.trashKilled or 0, t.reqTrash or 0)
    end
    hudProgressText:SetText(prog)

    if (t.deaths or 0) > 0 then
        local penStr = (t.penaltySec or 0) > 0 and string.format(" (+%ds)", t.penaltySec) or ""
        hudDeathsText:SetText(string.format("|cffff6666Deaths: %d%s|r", t.deaths, penStr))
    else
        hudDeathsText:SetText("|cff88aa99Deaths: 0|r")
    end
end

--------------------------------------------------------------------------------
-- 2. Clickable Loot Toasts (Personal Loot, Scaled Quests, Timer Bonuses)
--------------------------------------------------------------------------------

local MAX_TOASTS = 3
local TOAST_DURATION = 6.5
local toastAnchor = CreateFrame("Frame", "GSL_ToastAnchor", UIParent)
toastAnchor:SetSize(270, 20)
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

local function CreateToastFrame(index)
    local f = CreateFrame("Button", "GSL_LootToast" .. index, UIParent)
    f:SetSize(270, 52)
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

    f:SetScript("OnLeave", function()
        GameTooltip:Hide()
    end)

    f:SetScript("OnClick", function(self, button)
        if button == "LeftButton" and IsShiftKeyDown() and self.itemLink then
            ChatEdit_InsertLink(self.itemLink)
        elseif button == "RightButton" then
            self:Hide()
            LayoutToasts()
        end
    end)

    return f
end

for i = 1, MAX_TOASTS do
    toastFrames[i] = CreateToastFrame(i)
end

local function DisplayToastNow(sourceTag, itemId, count, itemName, itemLink, itemQuality, itemTexture)
    local srcInfo = TOAST_SOURCES[sourceTag] or { label = sourceTag or "Bonus Loot", r = 0.25, g = 0.85, b = 1.0 }
    local r, g, b = GetItemQualityColor(itemQuality or 1)

    -- Record in session loot history (newest first, max 40 entries)
    table.insert(GSL.history, 1, {
        time    = date("%H:%M:%S"),
        source  = srcInfo.label,
        sr      = srcInfo.r,
        sg      = srcInfo.g,
        sb      = srcInfo.b,
        itemId  = itemId,
        count   = count or 1,
        link    = itemLink,
        name    = itemName,
        texture = itemTexture,
    })
    if #GSL.history > 40 then
        table.remove(GSL.history)
    end
    if RefreshHistoryUI then
        RefreshHistoryUI()
    end

    if not GlobalScalingLootUIDB or not GlobalScalingLootUIDB.showToasts then
        return
    end

    local slot = nil
    local oldestTime = nil
    for i = 1, MAX_TOASTS do
        local f = toastFrames[i]
        if not f:IsShown() then
            slot = f
            break
        end
        if not oldestTime or (f.expireAt or 0) < oldestTime then
            oldestTime = f.expireAt or 0
            slot = f
        end
    end

    if not slot then
        return
    end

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
    if itemId <= 0 then
        return
    end

    local name, link, quality, _, _, _, _, _, _, texture = GetItemInfo(itemId)
    if name and link then
        DisplayToastNow(sourceTag, itemId, count, name, link, quality, texture)
    else
        RequestItemCache(itemId)
        table.insert(GSL.pendingToasts, {
            sourceTag = sourceTag,
            itemId    = itemId,
            count     = count,
            deadline  = GetTime() + 3.0,
        })
    end
end

--------------------------------------------------------------------------------
-- 3. Discreet Instance Entry Rules Banner
--------------------------------------------------------------------------------

local envBanner = CreateFrame("Frame", "GSL_EnvBanner", UIParent)
envBanner:SetSize(380, 44)
envBanner:SetPoint("TOP", UIParent, "TOP", 0, -68)
envBanner:SetFrameStrata("MEDIUM")
ApplyBackdrop(envBanner, 0.88, 0.25, 0.75, 1.0)
envBanner:Hide()

local envBannerTitle = envBanner:CreateFontString(nil, "OVERLAY", "GameFontNormal")
envBannerTitle:SetPoint("TOP", 0, -6)

local envBannerSub = envBanner:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
envBannerSub:SetPoint("BOTTOM", 0, 7)

envBanner.hideAt = 0

ShowEnvBanner = function()
    if not GlobalScalingLootUIDB or not GlobalScalingLootUIDB.showEnvBanner then
        return
    end
    local e = GSL.env
    if e.envType ~= 1 and e.envType ~= 2 then
        return
    end

    local zone = GetRealZoneText() or ("Map #" .. tostring(e.mapId))
    local diffStr = GetDiffLabel(e.envType, e.diff)
    envBannerTitle:SetText("|cff00ccff[Global Scaling Loot]|r " .. zone .. (diffStr ~= "" and (" (" .. diffStr .. ")") or ""))

    local pLabel = PLOOT_LABELS[e.pMode] or "Shared"
    local epicStr = e.allowEpic and "|cffa335eeEpics ON|r" or "|cff999999Epics OFF|r"
    local line = string.format("%s  |  iLvl %d-%d  |  %s", pLabel, e.minIlvl, e.maxIlvl, epicStr)
    if e.embId > 0 and e.embCnt > 0 then
        local embName = GetItemInfo(e.embId) or ("Item #" .. tostring(e.embId))
        line = line .. string.format("  |  |cffffd700+%dx %s|r", e.embCnt, embName)
    end
    envBannerSub:SetText(line)
    envBanner.hideAt = GetTime() + 5.5
    envBanner:SetAlpha(1.0)
    envBanner:Show()
end

--------------------------------------------------------------------------------
-- 4. Main Control Panel (LootSpec, Instance Rules, Timer Controls, History, GM)
--------------------------------------------------------------------------------

local panel = CreateFrame("Frame", "GSL_MainPanel", UIParent)
panel:SetSize(356, 430)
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

local panelTitle = panel:CreateFontString(nil, "OVERLAY", "GameFontNormalLarge")
panelTitle:SetPoint("TOPLEFT", 14, -12)
panelTitle:SetText("|cff00ccffGlobal Scaling Loot|r")

local panelSyncLabel = panel:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
panelSyncLabel:SetPoint("TOPRIGHT", -34, -15)
panelSyncLabel:SetText("|cffffaa00Syncing...|r")

local panelCloseBtn = CreateFrame("Button", nil, panel, "UIPanelCloseButton")
panelCloseBtn:SetPoint("TOPRIGHT", -4, -4)

-- Tab Bar (Overview | Loot Log | Tools / GM)
local activeTab = 1
local tabContents = {}
local tabButtons  = {}

local function SelectTab(idx)
    activeTab = idx
    for i = 1, 3 do
        if tabContents[i] then
            if i == idx then tabContents[i]:Show() else tabContents[i]:Hide() end
        end
        if tabButtons[i] then
            if i == idx then tabButtons[i]:Disable() else tabButtons[i]:Enable() end
        end
    end
    if idx == 2 and RefreshHistoryUI then
        RefreshHistoryUI()
    elseif idx == 1 and RefreshPanelUI then
        RefreshPanelUI()
    end
end

local tabNames = { "Overview", "Loot Log", "Tools / GM" }
for i = 1, 3 do
    local tb = CreateFrame("Button", nil, panel, "UIPanelButtonTemplate")
    tb:SetSize(106, 22)
    tb:SetPoint("TOPLEFT", 14 + (i - 1) * 110, -36)
    tb:SetText(tabNames[i])
    tb:SetScript("OnClick", function() SelectTab(i) end)
    tabButtons[i] = tb

    local content = CreateFrame("Frame", nil, panel)
    content:SetPoint("TOPLEFT", 12, -64)
    content:SetPoint("BOTTOMRIGHT", -12, 12)
    content:Hide()
    tabContents[i] = content
end

--- TAB 1: Overview (LootSpec Selector + Active Zone Rules + Timed Run Controls) ---
local tab1 = tabContents[1]

local specHeader = tab1:CreateFontString(nil, "OVERLAY", "GameFontNormal")
specHeader:SetPoint("TOPLEFT", 4, -2)
specHeader:SetText("Personal Loot & Quest Stat Spec (.gsloot lootspec)")

local specCurrentText = tab1:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
specCurrentText:SetPoint("TOPLEFT", 4, -18)
specCurrentText:SetPoint("TOPRIGHT", -4, -18)
specCurrentText:SetJustifyH("LEFT")
specCurrentText:SetText("Active: Auto | Detected: Unknown")

local specButtons = {}
local _, playerClassToken = UnitClass("player")
local recSpecs = CLASS_RECOMMENDED_SPECS[playerClassToken or ""] or {}

local function ChooseLootSpec(specKey)
    if GlobalScalingLootUICharDB then
        GlobalScalingLootUICharDB.savedLootSpec = specKey
    end
    SendServerCmd(".gsloot lootspec " .. specKey)
    SafePlaySound("igMainMenuOptionCheckBoxOn")
end

for idx, sp in ipairs(SPEC_LIST) do
    local col = (idx - 1) % 3
    local row = math.floor((idx - 1) / 3)
    local btn = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
    btn:SetSize(105, 22)
    btn:SetPoint("TOPLEFT", 4 + col * 109, -36 - row * 25)
    local suffix = recSpecs[sp.id] and " *" or ""
    btn:SetText(sp.short .. suffix)
    btn.specData = sp
    btn:SetScript("OnClick", function()
        ChooseLootSpec(sp.key)
    end)
    btn:SetScript("OnEnter", function(self)
        GameTooltip:SetOwner(self, "ANCHOR_RIGHT")
        GameTooltip:AddLine(sp.color .. sp.label .. "|r")
        GameTooltip:AddLine("Click to set your LootSpec (saved per character).", 1, 1, 1, true)
        if recSpecs[sp.id] then
            GameTooltip:AddLine("* Matches a standard role for your class.", 0.3, 1.0, 0.5, true)
        end
        GameTooltip:Show()
    end)
    btn:SetScript("OnLeave", function() GameTooltip:Hide() end)
    specButtons[idx] = btn
end

local envHeader = tab1:CreateFontString(nil, "OVERLAY", "GameFontNormal")
envHeader:SetPoint("TOPLEFT", 4, -120)
envHeader:SetText("Current Zone / Instance Rules")

local envBox = CreateFrame("Frame", nil, tab1)
envBox:SetPoint("TOPLEFT", 2, -136)
envBox:SetPoint("TOPRIGHT", -2, -136)
envBox:SetHeight(82)
ApplyBackdrop(envBox, 0.70, 0.25, 0.45, 0.65)

local envZoneLine = envBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
envZoneLine:SetPoint("TOPLEFT", 8, -8)
envZoneLine:SetPoint("TOPRIGHT", -8, -8)
envZoneLine:SetJustifyH("LEFT")

local envLootLine = envBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
envLootLine:SetPoint("TOPLEFT", 8, -26)
envLootLine:SetPoint("TOPRIGHT", -8, -26)
envLootLine:SetJustifyH("LEFT")

local envIlvlLine = envBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
envIlvlLine:SetPoint("TOPLEFT", 8, -44)
envIlvlLine:SetPoint("TOPRIGHT", -8, -44)
envIlvlLine:SetJustifyH("LEFT")

local envEmblemIcon = envBox:CreateTexture(nil, "ARTWORK")
envEmblemIcon:SetSize(16, 16)
envEmblemIcon:SetPoint("TOPLEFT", 8, -60)
envEmblemIcon:Hide()

local envEmblemLine = envBox:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
envEmblemLine:SetPoint("TOPLEFT", 8, -62)
envEmblemLine:SetPoint("TOPRIGHT", -8, -62)
envEmblemLine:SetJustifyH("LEFT")

local timerHeader = tab1:CreateFontString(nil, "OVERLAY", "GameFontNormal")
timerHeader:SetPoint("TOPLEFT", 4, -228)
timerHeader:SetText("Timed Instance Run (.gsloot timer)")

local timerSummaryText = tab1:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
timerSummaryText:SetPoint("TOPLEFT", 4, -244)
timerSummaryText:SetPoint("TOPRIGHT", -4, -244)
timerSummaryText:SetJustifyH("LEFT")
timerSummaryText:SetText("No active timed run.")

local btnTimerStart = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
btnTimerStart:SetSize(78, 22)
btnTimerStart:SetPoint("TOPLEFT", 4, -264)
btnTimerStart:SetText("Start")
btnTimerStart:SetScript("OnClick", function() SendServerCmd(".gsloot timer start") end)

local btnTimerStop = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
btnTimerStop:SetSize(78, 22)
btnTimerStop:SetPoint("LEFT", btnTimerStart, "RIGHT", 6, 0)
btnTimerStop:SetText("Stop")
btnTimerStop:SetScript("OnClick", function() SendServerCmd(".gsloot timer stop") end)

local btnTimerStatus = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
btnTimerStatus:SetSize(78, 22)
btnTimerStatus:SetPoint("LEFT", btnTimerStop, "RIGHT", 6, 0)
btnTimerStatus:SetText("Status")
btnTimerStatus:SetScript("OnClick", function() SendServerCmd(".gsloot timer status") end)

local btnToggleHUD = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
btnToggleHUD:SetSize(78, 22)
btnToggleHUD:SetPoint("LEFT", btnTimerStatus, "RIGHT", 6, 0)
btnToggleHUD:SetText("Show HUD")
btnToggleHUD:SetScript("OnClick", function()
    if timerHUD:IsShown() then
        timerHUD:Hide()
    elseif GSL.timer.active or GSL.timer.finished then
        RefreshTimerHUD()
    else
        PrintMsg("No active timed run. Use '/gsl demo' to preview the Timer HUD.")
    end
end)

local quickHeader = tab1:CreateFontString(nil, "OVERLAY", "GameFontNormal")
quickHeader:SetPoint("TOPLEFT", 4, -298)
quickHeader:SetText("Quick Module Actions")

local btnTargetStatus = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
btnTargetStatus:SetSize(105, 22)
btnTargetStatus:SetPoint("TOPLEFT", 4, -316)
btnTargetStatus:SetText("Target Status")
btnTargetStatus:SetScript("OnClick", function() SendServerCmd(".gsloot status") end)

local btnServerInfo = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
btnServerInfo:SetSize(105, 22)
btnServerInfo:SetPoint("LEFT", btnTargetStatus, "RIGHT", 6, 0)
btnServerInfo:SetText("Module Info")
btnServerInfo:SetScript("OnClick", function() SendServerCmd(".gsloot info") end)

local btnSyncNow = CreateFrame("Button", nil, tab1, "UIPanelButtonTemplate")
btnSyncNow:SetSize(105, 22)
btnSyncNow:SetPoint("LEFT", btnServerInfo, "RIGHT", 6, 0)
btnSyncNow:SetText("Resync Now")
btnSyncNow:SetScript("OnClick", function()
    SendServerCmd(".gsloot sync")
    PrintMsg("Requested fresh sync from server.")
end)

--- TAB 2: Session Loot History ---
local tab2 = tabContents[2]

local histHeader = tab2:CreateFontString(nil, "OVERLAY", "GameFontNormal")
histHeader:SetPoint("TOPLEFT", 4, -2)
histHeader:SetText("Session Bonus Loot Log (Personal / Quest / Timer)")

local histClearBtn = CreateFrame("Button", nil, tab2, "UIPanelButtonTemplate")
histClearBtn:SetSize(64, 20)
histClearBtn:SetPoint("TOPRIGHT", -2, 0)
histClearBtn:SetText("Clear")
histClearBtn:SetScript("OnClick", function()
    GSL.history = {}
    RefreshHistoryUI()
end)

local HIST_ROWS = 12
local histRows = {}
for i = 1, HIST_ROWS do
    local row = CreateFrame("Button", nil, tab2)
    row:SetSize(324, 24)
    row:SetPoint("TOPLEFT", 2, -26 - (i - 1) * 26)
    row:EnableMouse(true)

    local hl = row:CreateTexture(nil, "HIGHLIGHT")
    hl:SetAllPoints()
    hl:SetTexture("Interface\\QuestFrame\\UI-QuestTitleHighlight")
    hl:SetBlendMode("ADD")

    local icon = row:CreateTexture(nil, "ARTWORK")
    icon:SetSize(20, 20)
    icon:SetPoint("LEFT", 2, 0)
    row.icon = icon

    local txt = row:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    txt:SetPoint("LEFT", icon, "RIGHT", 6, 0)
    txt:SetPoint("RIGHT", -4, 0)
    txt:SetJustifyH("LEFT")
    row.txt = txt

    row:SetScript("OnEnter", function(self)
        if self.itemLink then
            GameTooltip:SetOwner(self, "ANCHOR_RIGHT")
            GameTooltip:SetHyperlink(self.itemLink)
            GameTooltip:Show()
        end
    end)
    row:SetScript("OnLeave", function() GameTooltip:Hide() end)
    row:SetScript("OnClick", function(self)
        if IsShiftKeyDown() and self.itemLink then
            ChatEdit_InsertLink(self.itemLink)
        end
    end)
    row:Hide()
    histRows[i] = row
end

local histEmptyText = tab2:CreateFontString(nil, "OVERLAY", "GameFontDisableSmall")
histEmptyText:SetPoint("CENTER", 0, 10)
histEmptyText:SetText("No bonus drops recorded in this session yet.\n(Personal Loot, Scaled Quests, and Timer rewards appear here.)")

RefreshHistoryUI = function()
    if #GSL.history == 0 then
        histEmptyText:Show()
    else
        histEmptyText:Hide()
    end

    for i = 1, HIST_ROWS do
        local row = histRows[i]
        local entry = GSL.history[i]
        if entry then
            row.itemLink = entry.link
            row.icon:SetTexture(entry.texture or "Interface\\Icons\\INV_Misc_QuestionMark")
            local cntStr = (entry.count and entry.count > 1) and (" x" .. tostring(entry.count)) or ""
            row.txt:SetText(string.format("|cff888888[%s]|r %s%s |cff99ccff(%s)|r",
                entry.time, entry.link or entry.name or ("Item #" .. tostring(entry.itemId)), cntStr, entry.source))
            row:Show()
        else
            row.itemLink = nil
            row:Hide()
        end
    end
end

--- TAB 3: Options & GM Tools ---
local tab3 = tabContents[3]

local optHeader = tab3:CreateFontString(nil, "OVERLAY", "GameFontNormal")
optHeader:SetPoint("TOPLEFT", 4, -2)
optHeader:SetText("Display & Addon Options")

local function CreateOptionCheckbox(parent, yOffset, label, dbKey, onToggle)
    local cb = CreateFrame("CheckButton", nil, parent, "UICheckButtonTemplate")
    cb:SetSize(22, 22)
    cb:SetPoint("TOPLEFT", 2, yOffset)
    local text = cb:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    text:SetPoint("LEFT", cb, "RIGHT", 4, 0)
    text:SetText(label)
    cb.dbKey = dbKey
    cb:SetScript("OnClick", function(self)
        local val = self:GetChecked() and true or false
        if GlobalScalingLootUIDB then
            GlobalScalingLootUIDB[dbKey] = val
        end
        if onToggle then
            onToggle(val)
        end
    end)
    return cb
end

local optCheckboxes = {}
optCheckboxes[1] = CreateOptionCheckbox(tab3, -22, "Show Loot Toast notifications (Personal / Quest / Timer)", "showToasts")
optCheckboxes[2] = CreateOptionCheckbox(tab3, -44, "Show Instance Rules Banner on dungeon/raid entry", "showEnvBanner")
optCheckboxes[3] = CreateOptionCheckbox(tab3, -66, "Show scaling loot hints on hostile creature tooltips", "showUnitTooltip")
optCheckboxes[4] = CreateOptionCheckbox(tab3, -88, "Play subtle sound on loot toasts & medal changes", "playSounds")
optCheckboxes[5] = CreateOptionCheckbox(tab3, -110, "Lock Timed Run HUD position", "lockTimerHUD")
optCheckboxes[6] = CreateOptionCheckbox(tab3, -132, "Show Minimap button", "showMinimap", function(val)
    if GSL_MinimapButton then
        if val then GSL_MinimapButton:Show() else GSL_MinimapButton:Hide() end
    end
end)

local btnDemo = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
btnDemo:SetSize(156, 22)
btnDemo:SetPoint("TOPLEFT", 4, -162)
btnDemo:SetText("Preview HUD & Toast")
btnDemo:SetScript("OnClick", function()
    GSL.timer.active        = true
    GSL.timer.finished      = false
    GSL.timer.demo          = true
    GSL.timer.zoneName      = GetRealZoneText() or "Demo Dungeon"
    GSL.timer.baseElapsed   = 325
    GSL.timer.syncTimestamp = GetTime()
    GSL.timer.goldSec       = 1200
    GSL.timer.silverSec     = 1800
    GSL.timer.bronzeSec     = 2400
    GSL.timer.bossKilled    = 2
    GSL.timer.reqBosses     = 4
    GSL.timer.trashKilled   = 18
    GSL.timer.reqTrash      = 25
    GSL.timer.deaths        = 1
    GSL.timer.penaltySec    = 30
    RefreshTimerHUD()
    QueueLootToast("DEMO", 47241, 3)
end)

local btnResetPos = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
btnResetPos:SetSize(156, 22)
btnResetPos:SetPoint("LEFT", btnDemo, "RIGHT", 8, 0)
btnResetPos:SetText("Reset Window Positions")
btnResetPos:SetScript("OnClick", function()
    timerHUD:ClearAllPoints()
    timerHUD:SetPoint("TOPRIGHT", UIParent, "TOPRIGHT", -220, -140)
    panel:ClearAllPoints()
    panel:SetPoint("CENTER", UIParent, "CENTER", 0, 0)
    if GlobalScalingLootUIDB then
        GlobalScalingLootUIDB.timerPoint = { "TOPRIGHT", "UIParent", "TOPRIGHT", -220, -140 }
        GlobalScalingLootUIDB.panelPoint = { "CENTER",   "UIParent", "CENTER",   0,    0    }
    end
    PrintMsg("Window positions reset.")
end)

local gmHeader = tab3:CreateFontString(nil, "OVERLAY", "GameFontNormal")
gmHeader:SetPoint("TOPLEFT", 4, -198)
gmHeader:SetText("GM / Admin Testing Tools (.gsloot test & rebuild)")

local gmLevelLabel = tab3:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
gmLevelLabel:SetPoint("TOPLEFT", 4, -220)
gmLevelLabel:SetText("Level:")

local gmLevelBox = CreateFrame("EditBox", "GSL_GMLevelBox", tab3, "InputBoxTemplate")
gmLevelBox:SetSize(40, 20)
gmLevelBox:SetPoint("LEFT", gmLevelLabel, "RIGHT", 8, 0)
gmLevelBox:SetAutoFocus(false)
gmLevelBox:SetNumeric(true)
gmLevelBox:SetMaxLetters(2)
gmLevelBox:SetText("80")

local gmPools = { "overworld", "dungeon", "raid", "all" }
local gmPoolIdx = 2
local gmPoolBtn = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
gmPoolBtn:SetSize(102, 22)
gmPoolBtn:SetPoint("LEFT", gmLevelBox, "RIGHT", 8, 0)
gmPoolBtn:SetText("Pool: dungeon")
gmPoolBtn:SetScript("OnClick", function(self)
    gmPoolIdx = (gmPoolIdx % #gmPools) + 1
    self:SetText("Pool: " .. gmPools[gmPoolIdx])
end)

local gmQuals = { "uncommon", "rare", "epic", "common", "poor" }
local gmQualIdx = 3
local gmQualBtn = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
gmQualBtn:SetSize(116, 22)
gmQualBtn:SetPoint("LEFT", gmPoolBtn, "RIGHT", 6, 0)
gmQualBtn:SetText("Qual: epic")
gmQualBtn:SetScript("OnClick", function(self)
    gmQualIdx = (gmQualIdx % #gmQuals) + 1
    self:SetText("Qual: " .. gmQuals[gmQualIdx])
end)

local btnGmTest = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
btnGmTest:SetSize(156, 22)
btnGmTest:SetPoint("TOPLEFT", 4, -248)
btnGmTest:SetText("Run .gsloot test")
btnGmTest:SetScript("OnClick", function()
    local lvl = tonumber(gmLevelBox:GetText()) or UnitLevel("player") or 80
    if lvl < 1 then lvl = 1 elseif lvl > 80 then lvl = 80 end
    SendServerCmd(string.format(".gsloot test %d %s %s", lvl, gmPools[gmPoolIdx], gmQuals[gmQualIdx]))
end)

local btnGmRebuild = CreateFrame("Button", nil, tab3, "UIPanelButtonTemplate")
btnGmRebuild:SetSize(156, 22)
btnGmRebuild:SetPoint("LEFT", btnGmTest, "RIGHT", 8, 0)
btnGmRebuild:SetText("Rebuild RAM Pools")
btnGmRebuild:SetScript("OnClick", function()
    SendServerCmd(".gsloot rebuild")
end)

local gmNote = tab3:CreateFontString(nil, "OVERLAY", "GameFontDisableSmall")
gmNote:SetPoint("TOPLEFT", 4, -278)
gmNote:SetPoint("TOPRIGHT", -4, -278)
gmNote:SetJustifyH("LEFT")
gmNote:SetText("Tip: '.gsloot test' and '.gsloot rebuild' require Administrator rank on AzerothCore.")

RefreshPanelUI = function()
    if GSL.synced then
        panelSyncLabel:SetText("|cff40ff80Synced|r")
    else
        panelSyncLabel:SetText("|cffffaa00Waiting sync...|r")
    end

    local activeSp = FindSpecById(GSL.spec.overrideId)
    specCurrentText:SetText(string.format("Active: %s%s|r  |  Detected: |cffffffff%s|r",
        activeSp.color, GSL.spec.overrideLabel or activeSp.label, GSL.spec.detectedLabel or "Unknown"))

    for _, btn in ipairs(specButtons) do
        if btn.specData.id == GSL.spec.overrideId then
            btn:LockHighlight()
        else
            btn:UnlockHighlight()
        end
    end

    local e = GSL.env
    local zone = GetRealZoneText() or ("Map #" .. tostring(e.mapId))
    local envName = ENV_LABELS[e.envType] or "Unknown"
    local diffStr = GetDiffLabel(e.envType, e.diff)
    envZoneLine:SetText(string.format("Zone: |cffffffff%s|r  (|cff99ccff%s%s|r)",
        zone, envName, diffStr ~= "" and (" - " .. diffStr) or ""))
    envLootLine:SetText("Mode: |cff40ff80" .. (PLOOT_LABELS[e.pMode] or "Shared") .. "|r")
    envIlvlLine:SetText(string.format("Gear iLvl: |cffffd700%d - %d|r   |   Epics: %s",
        e.minIlvl, e.maxIlvl, e.allowEpic and "|cffa335eeAllowed|r" or "|cff999999Disabled|r"))

    envEmblemLine:ClearAllPoints()
    if e.embId > 0 and e.embCnt > 0 then
        local embName, _, _, _, _, _, _, _, _, embTex = GetItemInfo(e.embId)
        if not embName then
            RequestItemCache(e.embId)
            embName = "Item #" .. tostring(e.embId)
        end
        if embTex then
            envEmblemIcon:SetTexture(embTex)
            envEmblemIcon:Show()
            envEmblemLine:SetPoint("TOPLEFT", 28, -62)
        else
            envEmblemIcon:Hide()
            envEmblemLine:SetPoint("TOPLEFT", 8, -62)
        end
        envEmblemLine:SetPoint("TOPRIGHT", -8, -62)
        envEmblemLine:SetText(string.format("Boss Emblem: |cffffd700%dx %s|r", e.embCnt, embName))
    else
        envEmblemIcon:Hide()
        envEmblemLine:SetPoint("TOPLEFT", 8, -62)
        envEmblemLine:SetPoint("TOPRIGHT", -8, -62)
        envEmblemLine:SetText("Boss Emblem: |cff888888None configured for this map|r")
    end

    local t = GSL.timer
    if t.active then
        local elapsed = GetCurrentTimerElapsed()
        local tier = ComputeClientTier(elapsed, t.goldSec, t.silverSec, t.bronzeSec)
        local mInfo = MEDAL_INFO[tier] or MEDAL_INFO[0]
        timerSummaryText:SetText(string.format("Active: %s%s|r (%s) | Bosses: %d/%d | Deaths: %d",
            mInfo.color, mInfo.label, FormatTime(elapsed), t.bossKilled, t.reqBosses, t.deaths))
    elseif t.finished then
        local mInfo = MEDAL_INFO[t.endMedal] or MEDAL_INFO[0]
        timerSummaryText:SetText(string.format("Last Run: %s%s|r in %s (+%d emb, +%d gear)",
            mInfo.color, mInfo.label, FormatTime(t.endElapsed), t.endEmblems, t.endGearRolls))
    else
        timerSummaryText:SetText("Status: |cff888888No active timed run in current instance.|r")
    end

    if GlobalScalingLootUIDB then
        for _, cb in ipairs(optCheckboxes) do
            cb:SetChecked(GlobalScalingLootUIDB[cb.dbKey] and true or false)
        end
    end
end

--------------------------------------------------------------------------------
-- 5. Draggable Minimap Button + Right-Click Quick LootSpec Menu
--------------------------------------------------------------------------------

local specDropdown = CreateFrame("Frame", "GSL_SpecDropDown", UIParent, "UIDropDownMenuTemplate")

local function InitSpecDropdown(self, level)
    local info = UIDropDownMenu_CreateInfo()
    info.isTitle = true
    info.notCheckable = true
    info.text = "|cff00ccffGSL LootSpec|r"
    UIDropDownMenu_AddButton(info, level)

    for _, sp in ipairs(SPEC_LIST) do
        local item = UIDropDownMenu_CreateInfo()
        item.text = sp.color .. sp.label .. "|r" .. (recSpecs[sp.id] and " *" or "")
        item.checked = (GSL.spec.overrideId == sp.id)
        item.func = function()
            ChooseLootSpec(sp.key)
        end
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

local mmBg = minimapBtn:CreateTexture(nil, "BACKGROUND")
mmBg:SetTexture("Interface\\Icons\\INV_Misc_PocketWatch_01")
mmBg:SetSize(20, 20)
mmBg:SetPoint("CENTER", 0, 1)

local mmBorder = minimapBtn:CreateTexture(nil, "OVERLAY")
mmBorder:SetTexture("Interface\\Minimap\\MiniMap-TrackingBorder")
mmBorder:SetSize(52, 52)
mmBorder:SetPoint("TOPLEFT", 0, 0)

UpdateMinimapPosition = function()
    local angle = math.rad((GlobalScalingLootUIDB and GlobalScalingLootUIDB.minimapAngle) or 225)
    local x = math.cos(angle) * 80
    local y = math.sin(angle) * 80
    minimapBtn:ClearAllPoints()
    minimapBtn:SetPoint("CENTER", Minimap, "CENTER", x, y)
end

minimapBtn:SetScript("OnDragStart", function(self)
    self:SetScript("OnUpdate", function()
        local mx, my = Minimap:GetCenter()
        local cx, cy = GetCursorPosition()
        local scale  = Minimap:GetEffectiveScale()
        cx, cy = cx / scale, cy / scale
        local angle = math.deg(math.atan2(cy - my, cx - mx))
        if GlobalScalingLootUIDB then
            GlobalScalingLootUIDB.minimapAngle = angle
        end
        UpdateMinimapPosition()
    end)
end)

minimapBtn:SetScript("OnDragStop", function(self)
    self:SetScript("OnUpdate", nil)
end)

minimapBtn:SetScript("OnClick", function(self, button)
    if button == "RightButton" then
        ToggleDropDownMenu(1, nil, specDropdown, self, 0, 0)
    else
        if panel:IsShown() then
            panel:Hide()
        else
            RefreshPanelUI()
            SelectTab(activeTab)
            panel:Show()
        end
    end
end)

minimapBtn:SetScript("OnEnter", function(self)
    GameTooltip:SetOwner(self, "ANCHOR_LEFT")
    GameTooltip:AddLine("|cff00ccffGlobal Scaling Loot|r")
    local sp = FindSpecById(GSL.spec.overrideId)
    GameTooltip:AddLine("LootSpec: " .. sp.color .. (GSL.spec.overrideLabel or sp.label) .. "|r", 1, 1, 1)
    GameTooltip:AddLine("Detected: |cffffffff" .. (GSL.spec.detectedLabel or "Unknown") .. "|r", 0.8, 0.8, 0.8)
    GameTooltip:AddLine(string.format("Zone iLvl: %d-%d (%s)", GSL.env.minIlvl, GSL.env.maxIlvl, PLOOT_LABELS[GSL.env.pMode] or "Shared"), 0.7, 0.9, 1.0)
    if GSL.timer.active then
        local el = GetCurrentTimerElapsed()
        local tier = ComputeClientTier(el, GSL.timer.goldSec, GSL.timer.silverSec, GSL.timer.bronzeSec)
        local mInfo = MEDAL_INFO[tier] or MEDAL_INFO[0]
        GameTooltip:AddLine(string.format("Timer: %s%s|r (%s) | Bosses: %d/%d",
            mInfo.color, mInfo.label, FormatTime(el), GSL.timer.bossKilled, GSL.timer.reqBosses), 1, 1, 1)
    end
    GameTooltip:AddLine(" ")
    GameTooltip:AddLine("|cff00ff00Left-Click:|r Open Control Panel", 0.8, 0.8, 0.8)
    GameTooltip:AddLine("|cff00ff00Right-Click:|r Quick LootSpec Menu", 0.8, 0.8, 0.8)
    GameTooltip:Show()
end)

minimapBtn:SetScript("OnLeave", function() GameTooltip:Hide() end)

--------------------------------------------------------------------------------
-- 6. Subtle Creature Tooltip Integration (Hostile Mobs & Bosses)
--------------------------------------------------------------------------------

GameTooltip:HookScript("OnTooltipCleared", function(self)
    self._gslStamped = nil
end)

GameTooltip:HookScript("OnTooltipSetUnit", function(self)
    if self._gslStamped or not GlobalScalingLootUIDB or not GlobalScalingLootUIDB.showUnitTooltip or not GSL.synced then
        return
    end
    local _, unit = self:GetUnit()
    if not unit or UnitIsPlayer(unit) or not UnitCanAttack("player", unit) then
        return
    end

    local e = GSL.env
    if e.envType == 3 then
        return
    end

    local classif = UnitClassification(unit) or "normal"
    local isBossLike = (classif == "worldboss") or (UnitLevel(unit) == -1) or (e.envType >= 1 and classif == "rareelite")

    if e.envType == 1 or e.envType == 2 then
        self._gslStamped = true
        local line = string.format("|cff00ccff[GSL]|r iLvl %d-%d  |  %s", e.minIlvl, e.maxIlvl, PLOOT_LABELS[e.pMode] or "Shared")
        self:AddLine(line, 0.75, 0.90, 1.0)
        if isBossLike and e.embId > 0 and e.embCnt > 0 then
            local embName = GetItemInfo(e.embId) or ("Item #" .. tostring(e.embId))
            self:AddLine(string.format("  Boss Emblem: |cffffd700%dx %s|r", e.embCnt, embName), 1.0, 0.85, 0.25)
        end
        self:Show()
    elseif e.envType == 0 and (classif == "elite" or classif == "rare" or classif == "rareelite") then
        self._gslStamped = true
        self:AddLine(string.format("|cff00ccff[GSL]|r Scaled Overworld Drop Cap: iLvl <= %d", e.maxIlvl), 0.75, 0.90, 1.0)
        self:Show()
    end
end)

--------------------------------------------------------------------------------
-- 7. Protocol Parser (CHAT_MSG_ADDON prefix "GSL") & Event Loop
--------------------------------------------------------------------------------

local function RefreshVisiblePanels()
    if panel:IsShown() then
        RefreshPanelUI()
    end
    if blizzPanel and blizzPanel:IsShown() and RefreshBlizzOptionsPanel then
        RefreshBlizzOptionsPanel()
    end
end

local function HandleAddonMessage(msg)
    if not msg or msg == "" then
        return
    end

    local p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12, p13, p14 = strsplit("|", msg)

    if p1 == "SPEC" then
        GSL.synced             = true
        GSL.spec.overrideId    = tonumber(p2) or 0
        GSL.spec.overrideLabel = p3 or "Auto (Active Spec)"
        GSL.spec.detectedLabel = p4 or "Unknown"
        RefreshVisiblePanels()

    elseif p1 == "ENV" then
        GSL.synced        = true
        local newMapId    = tonumber(p2) or 0
        GSL.env.mapId     = newMapId
        GSL.env.diff      = tonumber(p3) or 0
        GSL.env.envType   = tonumber(p4) or 0
        GSL.env.pMode     = tonumber(p5) or 0
        GSL.env.minIlvl   = tonumber(p6) or 0
        GSL.env.maxIlvl   = tonumber(p7) or 200
        GSL.env.allowEpic = (tonumber(p8) == 1)
        GSL.env.embId     = tonumber(p9) or 0
        GSL.env.embCnt    = tonumber(p10) or 0

        if GSL.env.embId > 0 then
            RequestItemCache(GSL.env.embId)
        end

        if newMapId ~= GSL.lastEnvMapId then
            GSL.lastEnvMapId = newMapId
            if GSL.env.envType == 1 or GSL.env.envType == 2 then
                ShowEnvBanner()
            end
        end

        RefreshVisiblePanels()

    elseif p1 == "LOOT" then
        QueueLootToast(p2 or "PERSONAL", tonumber(p3) or 0, tonumber(p4) or 1)

    elseif p1 == "TIMER" then
        if p2 == "START" then
            GSL.timer.active        = true
            GSL.timer.finished      = false
            GSL.timer.demo          = false
            GSL.timer.mapId         = tonumber(p3) or 0
            GSL.timer.zoneName      = GetRealZoneText() or ("Map #" .. tostring(GSL.timer.mapId))
            GSL.timer.baseElapsed   = tonumber(p4) or 0
            GSL.timer.syncTimestamp = GetTime()
            GSL.timer.goldSec       = tonumber(p5) or 0
            GSL.timer.silverSec     = tonumber(p6) or 0
            GSL.timer.bronzeSec     = tonumber(p7) or 0
            GSL.timer.bossKilled    = tonumber(p8) or 0
            GSL.timer.reqBosses     = tonumber(p9) or 1
            GSL.timer.trashKilled   = tonumber(p10) or 0
            GSL.timer.reqTrash      = tonumber(p11) or 0
            GSL.timer.deaths        = tonumber(p12) or 0
            GSL.timer.penaltySec    = tonumber(p13) or 0
            GSL.timer.curTier       = tonumber(p14) or 3
            RefreshTimerHUD()
            RefreshVisiblePanels()

        elseif p2 == "UPD" then
            if GSL.timer.active and not GSL.timer.demo then
                local prevTier          = GSL.timer.curTier
                GSL.timer.baseElapsed   = tonumber(p3) or GSL.timer.baseElapsed
                GSL.timer.syncTimestamp = GetTime()
                GSL.timer.bossKilled    = tonumber(p4) or GSL.timer.bossKilled
                GSL.timer.reqBosses     = tonumber(p5) or GSL.timer.reqBosses
                GSL.timer.trashKilled   = tonumber(p6) or GSL.timer.trashKilled
                GSL.timer.reqTrash      = tonumber(p7) or GSL.timer.reqTrash
                GSL.timer.deaths        = tonumber(p8) or GSL.timer.deaths
                GSL.timer.penaltySec    = tonumber(p9) or GSL.timer.penaltySec
                GSL.timer.curTier       = tonumber(p10) or GSL.timer.curTier
                if prevTier and GSL.timer.curTier < prevTier then
                    SafePlaySound("RaidWarning")
                end
                RefreshTimerHUD()
                RefreshVisiblePanels()
            end

        elseif p2 == "END" then
            GSL.timer.active       = false
            GSL.timer.finished     = true
            GSL.timer.demo         = false
            GSL.timer.endMedal     = tonumber(p3) or 0
            GSL.timer.endElapsed   = tonumber(p4) or 0
            GSL.timer.deaths       = tonumber(p5) or GSL.timer.deaths
            GSL.timer.endEmblems   = tonumber(p6) or 0
            GSL.timer.endGearRolls = tonumber(p7) or 0
            GSL.timer.endHideAt    = GetTime() + 18.0
            RefreshTimerHUD()
            RefreshVisiblePanels()
            SafePlaySound(GSL.timer.endMedal > 0 and "QUESTCOMPLETED" or "igQuestFailed")

        elseif p2 == "STOP" then
            if not GSL.timer.demo then
                GSL.timer.active   = false
                GSL.timer.finished = false
                timerHUD:Hide()
                RefreshVisiblePanels()
            end
        end
    end
end

local eventFrame = CreateFrame("Frame")
eventFrame:RegisterEvent("ADDON_LOADED")
eventFrame:RegisterEvent("PLAYER_ENTERING_WORLD")
eventFrame:RegisterEvent("ZONE_CHANGED_NEW_AREA")
eventFrame:RegisterEvent("ACTIVE_TALENT_GROUP_CHANGED")
eventFrame:RegisterEvent("CHAT_MSG_ADDON")

local pendingSyncAt = 0
local pendingRestoreSpecAt = 0
local uiTickAccum = 0

local function InitSavedVariables()
    if type(GlobalScalingLootUIDB) ~= "table" then
        GlobalScalingLootUIDB = {}
    end
    for k, v in pairs(DEFAULT_DB) do
        if GlobalScalingLootUIDB[k] == nil then
            GlobalScalingLootUIDB[k] = v
        end
    end

    if type(GlobalScalingLootUICharDB) ~= "table" then
        GlobalScalingLootUICharDB = {}
    end
    for k, v in pairs(DEFAULT_CHAR_DB) do
        if GlobalScalingLootUICharDB[k] == nil then
            GlobalScalingLootUICharDB[k] = v
        end
    end

    -- Restore saved window positions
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
    if GlobalScalingLootUIDB.showMinimap then
        minimapBtn:Show()
    else
        minimapBtn:Hide()
    end
end

eventFrame:SetScript("OnEvent", function(self, event, arg1, arg2)
    if event == "ADDON_LOADED" and arg1 == ADDON_NAME then
        InitSavedVariables()
        SelectTab(1)
        gmLevelBox:SetText(tostring(UnitLevel("player") or 80))

    elseif event == "PLAYER_ENTERING_WORLD" then
        pendingSyncAt = GetTime() + 1.5
        if not GSL.appliedSavedSpec and GlobalScalingLootUICharDB then
            local saved = GlobalScalingLootUICharDB.savedLootSpec
            if saved and saved ~= "" and saved ~= "auto" then
                pendingRestoreSpecAt = GetTime() + 2.2
            else
                GSL.appliedSavedSpec = true
            end
        end

    elseif event == "ZONE_CHANGED_NEW_AREA" or event == "ACTIVE_TALENT_GROUP_CHANGED" then
        pendingSyncAt = GetTime() + 1.0

    elseif event == "CHAT_MSG_ADDON" and arg1 == ADDON_PREFIX then
        HandleAddonMessage(arg2)
    end
end)

eventFrame:SetScript("OnUpdate", function(self, elapsed)
    local now = GetTime()

    if pendingSyncAt > 0 and now >= pendingSyncAt then
        pendingSyncAt = 0
        SendServerCmd(".gsloot sync")
    end

    if pendingRestoreSpecAt > 0 and now >= pendingRestoreSpecAt then
        pendingRestoreSpecAt = 0
        GSL.appliedSavedSpec = true
        local saved = GlobalScalingLootUICharDB and GlobalScalingLootUICharDB.savedLootSpec
        if saved and saved ~= "" and saved ~= "auto" then
            SendServerCmd(".gsloot lootspec " .. saved)
        end
    end

    -- Retry pending uncached loot toast items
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

    -- Fade out & hide expired toasts
    local needToastLayout = false
    for i = 1, MAX_TOASTS do
        local f = toastFrames[i]
        if f and f:IsShown() and f.expireAt then
            local rem = f.expireAt - now
            if rem <= 0 then
                f:Hide()
                needToastLayout = true
            elseif rem < 1.0 then
                f:SetAlpha(rem)
            end
        end
    end
    if needToastLayout then
        LayoutToasts()
    end

    -- Fade out instance entry banner
    if envBanner:IsShown() and envBanner.hideAt > 0 then
        local rem = envBanner.hideAt - now
        if rem <= 0 then
            envBanner:Hide()
        elseif rem < 1.0 then
            envBanner:SetAlpha(rem)
        end
    end

    -- Smooth 0.5s tick for Timer HUD & panel summary
    uiTickAccum = uiTickAccum + elapsed
    if uiTickAccum >= 0.5 then
        uiTickAccum = 0
        if GSL.timer.active then
            RefreshTimerHUD()
            if panel:IsShown() and activeTab == 1 then
                RefreshPanelUI()
            end
        elseif GSL.timer.finished and GSL.timer.endHideAt > 0 and now >= GSL.timer.endHideAt then
            GSL.timer.finished = false
            timerHUD:Hide()
        end
    end
end)

--------------------------------------------------------------------------------
-- 8. Blizzard Interface -> AddOns Options Panel
--------------------------------------------------------------------------------

blizzPanel = CreateFrame("Frame", "GSL_InterfaceOptionsPanel", UIParent)
blizzPanel.name = "Global Scaling Loot"

local bpTitle = blizzPanel:CreateFontString(nil, "ARTWORK", "GameFontNormalLarge")
bpTitle:SetPoint("TOPLEFT", 16, -16)
bpTitle:SetText("|cff00ccffGlobal Scaling Loot UI|r  |cff888888v2.0.0|r")

local bpSub = blizzPanel:CreateFontString(nil, "ARTWORK", "GameFontHighlightSmall")
bpSub:SetPoint("TOPLEFT", bpTitle, "BOTTOMLEFT", 0, -6)
bpSub:SetWidth(355)
bpSub:SetJustifyH("LEFT")
bpSub:SetText("Companion UI for mod-global-scaling-loot: Timed Instance Runs (Gold/Silver/Bronze), persistent LootSpec, live zone rules, and clickable bonus loot toasts.")

local bpStatus = blizzPanel:CreateFontString(nil, "ARTWORK", "GameFontHighlightSmall")
bpStatus:SetPoint("TOPLEFT", bpSub, "BOTTOMLEFT", 0, -10)
bpStatus:SetWidth(355)
bpStatus:SetJustifyH("LEFT")
bpStatus:SetText("Server: Waiting sync...\nLootSpec: Auto (Active Spec)  |  Detected: Unknown")

local bpOpenBtn = CreateFrame("Button", nil, blizzPanel, "UIPanelButtonTemplate")
bpOpenBtn:SetSize(175, 22)
bpOpenBtn:SetPoint("TOPLEFT", bpStatus, "BOTTOMLEFT", 0, -10)
bpOpenBtn:SetText("Open Control Panel (/gsl)")
bpOpenBtn:SetScript("OnClick", function()
    if InterfaceOptionsFrame and InterfaceOptionsFrame:IsShown() then
        InterfaceOptionsFrame:Hide()
    end
    RefreshPanelUI()
    SelectTab(activeTab)
    panel:Show()
end)

local bpSyncBtn = CreateFrame("Button", nil, blizzPanel, "UIPanelButtonTemplate")
bpSyncBtn:SetSize(145, 22)
bpSyncBtn:SetPoint("LEFT", bpOpenBtn, "RIGHT", 8, 0)
bpSyncBtn:SetText("Resync (.gsloot)")
bpSyncBtn:SetScript("OnClick", function()
    SendServerCmd(".gsloot sync")
    PrintMsg("Requested fresh sync from server.")
end)

local bpOptHeader = blizzPanel:CreateFontString(nil, "ARTWORK", "GameFontNormal")
bpOptHeader:SetPoint("TOPLEFT", bpOpenBtn, "BOTTOMLEFT", 0, -14)
bpOptHeader:SetText("Display & Tracking Options")

local bpCheckboxes = {}
local bpCheckboxDefs = {
    { label = "Show Loot Toast notifications (Personal / Quest / Timer)", dbKey = "showToasts" },
    { label = "Show Instance Rules Banner on dungeon/raid entry",         dbKey = "showEnvBanner" },
    { label = "Show scaling loot hints on hostile creature tooltips",     dbKey = "showUnitTooltip" },
    { label = "Play subtle sound on loot toasts & medal changes",         dbKey = "playSounds" },
    { label = "Lock Timed Run HUD position",                              dbKey = "lockTimerHUD" },
    { label = "Show Minimap button",                                      dbKey = "showMinimap", isMinimap = true },
}

for idx, def in ipairs(bpCheckboxDefs) do
    local cb = CreateFrame("CheckButton", "GSL_BlizzOptCB" .. idx, blizzPanel, "UICheckButtonTemplate")
    cb:SetSize(22, 22)
    cb:SetPoint("TOPLEFT", bpOptHeader, "BOTTOMLEFT", 0, -6 - (idx - 1) * 24)
    local lbl = cb:CreateFontString(nil, "ARTWORK", "GameFontHighlightSmall")
    lbl:SetPoint("LEFT", cb, "RIGHT", 4, 0)
    lbl:SetText(def.label)
    cb.dbKey = def.dbKey
    cb:SetScript("OnClick", function(self)
        local val = self:GetChecked() and true or false
        if GlobalScalingLootUIDB then
            GlobalScalingLootUIDB[def.dbKey] = val
        end
        if def.isMinimap and GSL_MinimapButton then
            if val then GSL_MinimapButton:Show() else GSL_MinimapButton:Hide() end
        end
        if panel:IsShown() then
            RefreshPanelUI()
        end
    end)
    bpCheckboxes[idx] = cb
end

local bpDemoBtn = CreateFrame("Button", nil, blizzPanel, "UIPanelButtonTemplate")
bpDemoBtn:SetSize(165, 22)
bpDemoBtn:SetPoint("TOPLEFT", bpOptHeader, "BOTTOMLEFT", 0, -156)
bpDemoBtn:SetText("Preview HUD & Toast")
bpDemoBtn:SetScript("OnClick", function()
    btnDemo:Click()
end)

local bpResetBtn = CreateFrame("Button", nil, blizzPanel, "UIPanelButtonTemplate")
bpResetBtn:SetSize(170, 22)
bpResetBtn:SetPoint("LEFT", bpDemoBtn, "RIGHT", 8, 0)
bpResetBtn:SetText("Reset Window Positions")
bpResetBtn:SetScript("OnClick", function()
    btnResetPos:Click()
end)

local bpCmdNote = blizzPanel:CreateFontString(nil, "ARTWORK", "GameFontDisableSmall")
bpCmdNote:SetPoint("TOPLEFT", bpDemoBtn, "BOTTOMLEFT", 0, -10)
bpCmdNote:SetWidth(355)
bpCmdNote:SetJustifyH("LEFT")
bpCmdNote:SetText("Slash commands: /gsl (toggle panel) | /gsl spec <role> | /gsl timer <start|stop|status> | /gsl sync | /gsl demo | /gsl minimap")

RefreshBlizzOptionsPanel = function()
    local syncStr = GSL.synced and "|cff40ff80Synced|r" or "|cffffaa00Waiting sync...|r"
    local sp = FindSpecById(GSL.spec.overrideId)
    bpStatus:SetText(string.format("Server: %s   |   LootSpec: %s%s|r\nDetected active spec: |cffffffff%s|r",
        syncStr, sp.color, GSL.spec.overrideLabel or sp.label, GSL.spec.detectedLabel or "Unknown"))

    if GlobalScalingLootUIDB then
        for _, cb in ipairs(bpCheckboxes) do
            cb:SetChecked(GlobalScalingLootUIDB[cb.dbKey] and true or false)
        end
    end
end

blizzPanel:SetScript("OnShow", RefreshBlizzOptionsPanel)
blizzPanel.refresh = RefreshBlizzOptionsPanel
InterfaceOptions_AddCategory(blizzPanel)

--------------------------------------------------------------------------------
-- 9. Slash Commands (/gsl | /gsloot)
--------------------------------------------------------------------------------

SLASH_GSLUI1 = "/gsl"
SLASH_GSLUI2 = "/gsloot"
SlashCmdList["GSLUI"] = function(msg)
    msg = string.lower(string.gsub(msg or "", "^%s*(.-)%s*$", "%1"))
    local cmd, arg = string.match(msg, "^(%S+)%s*(.*)$")
    cmd = cmd or ""

    if cmd == "" or cmd == "ui" or cmd == "config" then
        if panel:IsShown() then
            panel:Hide()
        else
            RefreshPanelUI()
            SelectTab(activeTab)
            panel:Show()
        end
    elseif cmd == "sync" then
        SendServerCmd(".gsloot sync")
        PrintMsg("Sync requested.")
    elseif cmd == "spec" or cmd == "lootspec" then
        if arg and arg ~= "" then
            ChooseLootSpec(arg)
        else
            ToggleDropDownMenu(1, nil, specDropdown, minimapBtn, 0, 0)
        end
    elseif cmd == "timer" then
        SendServerCmd(".gsloot timer " .. (arg ~= "" and arg or "status"))
    elseif cmd == "demo" then
        btnDemo:Click()
        PrintMsg("Demo Timer HUD and Loot Toast displayed.")
    elseif cmd == "minimap" then
        GlobalScalingLootUIDB.showMinimap = not GlobalScalingLootUIDB.showMinimap
        if GlobalScalingLootUIDB.showMinimap then minimapBtn:Show() else minimapBtn:Hide() end
        PrintMsg("Minimap button " .. (GlobalScalingLootUIDB.showMinimap and "shown." or "hidden."))
    else
        PrintMsg("Commands: /gsl (toggle UI) | /gsl spec <auto|any|healer|caster|tank_str|melee_str|melee_agi|tank_agi|ranged> | /gsl timer <start|stop|status> | /gsl sync | /gsl demo | /gsl minimap")
    end
end
