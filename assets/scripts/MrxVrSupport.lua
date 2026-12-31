-- MrxVrSupport: shared support trigger rules and the VR support slot's script
-- side (docs/support_slot.md). Our own module, not a stock one: pure data and
-- rules, no widget UI calls.
--
-- MrxGuiHudSupportMenu imports this module and shares CanTrigger / TriggerItem
-- (so there is one copy of the trigger checks and commencement logic, with no
-- circular import or getfenv injection). It reads the player's Support Menu
-- list read-only (as the PC quick slot, MrxGuiPda.EnableQuickSlot, does),
-- publishes it to the engine as a table (Vr.SetSupportList) and activates an
-- entry synchronously for a VR hand (Activate, called via
-- Script_CallModuleFunction with bDeferrable = 0).

import("MrxGuiBase")
import("MrxPmc")

_knRefreshPeriod = 0.5
_nChain = 0
_bRefreshQueued = false

function _Menu()
	local uPlayer = Player.GetLocalPlayer()
	if not uPlayer then
		return nil
	end

	local oMenu = MrxGuiBase.GetWidgetByNameAndOwner("Support Menu", uPlayer)
	if not oMenu or not oMenu.CustomData or not oMenu.CustomData.tItemList then
		return nil
	end
	return oMenu
end

-- Why Trigger would refuse oSupport now, nil if it wouldn't: the stock menu's
-- Trigger checks in their exact order, shared by MrxGuiHudSupportMenu.Trigger
-- and VR Activate. Named as the status icons name them (_UpdateStatusDisplay):
-- "fuel", "cash", "zero", "disabled", or the support's denial condition.
function CanTrigger(oSupport, bShootingGalleryMode)
	local nFuelCost = oSupport:GetFuelCost()
	local nFuelRemaining = MrxPmc.GetFuelQty()
	if nFuelCost and nFuelRemaining < nFuelCost and not oSupport.bUnrestrictedByFuel then
		return "fuel"
	end

	local sSupportName = oSupport:GetSupportName()

	local nFreeCount = MrxPmc.GetFreebieQty(sSupportName)
	if nFreeCount then
		if nFreeCount < 1 then
			local nCashCost = oSupport:GetCashCost()
			if not nCashCost then
				return "cash"
			end
			local nCashRemaining = MrxPmc.GetCashQty()
			if nCashRemaining < nCashCost then
				return "cash"
			end
		end
	else
		local nSupportRemaining = MrxPmc.GetSupportQty(sSupportName)
		if nSupportRemaining and nSupportRemaining < 1 then
			return "zero"
		end

		if bShootingGalleryMode then
			return "disabled"
		end
	end

	local sDenial = oSupport:GetDenialCondition()
	if sDenial then
		return tostring(sDenial)
	end
	return nil
end

-- Shared commencement for both the stock menu (bPull = true / nil) and VR
-- (bPull = false: the VR hand's trigger operates the designator, as the stock
-- laser always does).
function TriggerItem(oSupport, bPull)
	if not oSupport or not oSupport.Create or not oSupport.Commence then
		return
	end

	local oNewSupport = oSupport:Create(oSupport.uOwner)
	oNewSupport:SetSupportName(oSupport:GetSupportName())
	oNewSupport:SetFuelCost(oSupport:GetFuelCost())
	oNewSupport:SetCashCost(oSupport:GetCashCost())

	return oNewSupport:Commence(false ~= bPull)
end

-- The menu widget initialised (each world load): start a refresh chain every
-- 0.5 s while VR is active (the stock idle status cadence,
-- _UpdateStatusDisplay) for refusal reasons that change without a list edit
-- (fuel, cash, stock, AA level, recruit cooldown). Earlier chains stop.
function Attach(oMenu)
	_nChain = _nChain + 1
	_Tick(_nChain)
	OnMenuChanged(oMenu)
end

function _Tick(nChain)
	if nChain ~= _nChain then
		return
	end

	if Vr.IsActive() then
		Refresh()
	end

	Event.Create(Event.TimerRelative, { _knRefreshPeriod }, _Tick, { nChain })
end

-- An item added/removed or shooting-gallery mode toggled: one refresh after
-- the change settles (several adds/removes in a row publish once).
function OnMenuChanged(oMenu)
	if _bRefreshQueued then
		return
	end

	_bRefreshQueued = true
	Event.Create(Event.TimerRelative, { 0 }, Refresh, {})
end

-- The designator template an entry's activation would equip (nil: none, the
-- support starts at once). The helicopter pickup (MrxSupportTransit.Commence)
-- swaps its smoke for the flare while its owner swims; kept here to avoid
-- transcribing the 1,300-line MrxSupportTransit module solely for that check.
function DesignatorOf(oSupport, uCharacter)
	if "table" ~= type(oSupport) or not oSupport.GetDesignator then
		return nil
	end

	if oSupport.GetModuleName and "MrxSupportTransit" == oSupport:GetModuleName() then
		if uCharacter and Human.IsSwimming and Human.IsSwimming(uCharacter) then
			return "Flare Designator"
		end
	end

	local oDesignator = oSupport:GetDesignator()
	if "table" == type(oDesignator) and "string" == type(oDesignator.sDesignationType) then
		return oDesignator.sDesignationType
	end
	return nil
end

-- Publishes the menu's list to C++ as an array of {name, icon, designator,
-- reason} tables in the menu's order.
function Refresh()
	_bRefreshQueued = false
	local bOk, sError = pcall(_Refresh)
	if not bOk then
		Vr.Log("MrxVrSupport.Refresh: " .. tostring(sError))
	end
end

function _Refresh()
	local tEntries = {}
	local oMenu = _Menu()
	if oMenu then
		local tData = oMenu.CustomData
		local uCharacter = Player.GetCharacter(oMenu:GetOwner())
		for nIndex = 1, tData.nNumberOfItems or 0 do
			local oItem = tData.tItemList[nIndex]
			local oSupport = oItem and oItem.oSupport
			local sReason = "none"
			if "table" == type(oSupport) then
				sReason = CanTrigger(oSupport, tData.bShootingGalleryMode) or ""
			end
			table.insert(tEntries, {
				name = oItem and oItem.sName or "",
				icon = oItem and oItem.sIcon or "",
				designator = DesignatorOf(oSupport, uCharacter) or "",
				reason = sReason,
			})
		end
	end

	Vr.SetSupportList(tEntries)
end

-- Entry nIndex (1-based, the menu's order) for VR hand nHand (0 left, 1
-- right), called synchronously from support_slot via call_module: CanTrigger,
-- then TriggerItem(oSupport, false). Commence's result: false is a refusal
-- (no recruit); a designator guid is success (Trigger's cue plays); nil is
-- ambiguous (equip refused, or MrxSupportTransit.Commence discarding its
-- return value). The carrier checks its hand record right after call_module
-- returns to decide authoritatively. Nothing is paid until designation
-- completes.
function Activate(nIndex, nHand)
	local bOk, sError = pcall(_Activate, nIndex, nHand)
	if not bOk then
		Vr.Log("MrxVrSupport.Activate: " .. tostring(sError))
		Vr.SupportActivated(nHand, false, "script error")
	end
end

function _Activate(nIndex, nHand)
	local oMenu = _Menu()
	local tData = oMenu and oMenu.CustomData
	local oItem = tData and nIndex and nIndex >= 1 and nIndex <= (tData.nNumberOfItems or 0) and tData.tItemList[nIndex]
	local oSupport = oItem and oItem.oSupport

	local sReason
	if "table" ~= type(oSupport) or not oSupport.Create or not oSupport.Commence then
		sReason = "no such entry"
	else
		sReason = CanTrigger(oSupport, tData.bShootingGalleryMode)
	end

	local bOk = false
	if not sReason then
		local result = TriggerItem(oSupport, false)
		if false == result then
			sReason = "refused"
		else
			bOk = true
			if result then
				Sound.CueSound(0, "ui_HUD_Support_Select")
			end
		end
	end

	Vr.SupportActivated(nHand, bOk, sReason or "")
	if bOk then
		OnMenuChanged(oMenu)
	end
end

-- Tags or untags "Satellite overlay" onto the "pda" render layer so the 2D
-- satellite reticle and minigame draw on top of the live overhead feed on the
-- held Satellite Designator tablet (vr/satellite_designator).
function TagSatelliteLayer(nOn)
	local bOk, sError = pcall(_TagSatelliteLayer, nOn)
	if not bOk then
		Vr.Log("MrxVrSupport.TagSatelliteLayer: " .. tostring(sError))
	end
end

function _TagSatelliteLayer(nOn)
	local uPlayer = Player.GetLocalPlayer()
	if not uPlayer then
		return
	end

	local oSat = MrxGuiBase.GetWidgetByNameAndOwner("Satellite overlay", uPlayer)
	if not oSat or not oSat.BasicData or not oSat.BasicData.uId then
		Vr.Log("MrxVrSupport.TagSatelliteLayer: Satellite overlay widget not found (nOn=" .. tostring(nOn) .. ")")
		return
	end

	Vr.SetWidgetLayer(oSat.BasicData.uId, (nOn and 0 ~= nOn) and "pda" or "")
end
