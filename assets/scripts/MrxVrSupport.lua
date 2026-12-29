-- MrxVrSupport: the VR support slot's script side (docs/support_slot.md). Our
-- own module, not a stock one: pure data and rules, no widget calls. It reads
-- the player's Support Menu list read-only (as the PC quick slot,
-- MrxGuiPda.EnableQuickSlot, does), publishes it to the engine
-- (Vr.SetSupportList) and fires an entry for a VR hand (Activate) through
-- the menu module's own CanTrigger and TriggerItem; the menu hands its
-- module over when it attaches (getfenv(), the stock way a module names
-- itself; no import: the menu imports this module). The engine
-- calls Refresh and Activate by name (Script_CallModuleFunction, deferred to
-- the script update); the menu module (our MrxGuiHudSupportMenu override)
-- tells it when its list changes (Attach, OnMenuChanged). The stock menu
-- widget is untouched by any of this.

import("MrxGuiBase")

_knRefreshPeriod = 0.5
_nChain = 0
_bRefreshQueued = false
_tMenuModule = nil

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

-- The menu widget initialised (each world load): a new refresh chain, every
-- 0.5 s while the HMD is in use (the stock idle status cadence,
-- _UpdateStatusDisplay), for the refusal reasons that change without a list
-- change (fuel, cash, stock, the denial condition). A chain from an earlier
-- initialisation stops itself. tModule: the menu's module (CanTrigger,
-- TriggerItem).
function Attach(oMenu, tModule)
	_tMenuModule = tModule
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

-- An item added or removed: one refresh after the change settles (several
-- adds and removes in a row publish once).
function OnMenuChanged(oMenu)
	if _bRefreshQueued then
		return
	end

	_bRefreshQueued = true
	Event.Create(Event.TimerRelative, { 0 }, Refresh, {})
end

-- The designator template an entry's activation would equip (nil: none, the
-- support starts at once). The helicopter pickup (MrxSupportTransit.Commence)
-- swaps its smoke for the flare while its owner swims; that rule repeated.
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

-- The menu's list for the engine: per entry its name, icon, the designator
-- template it would equip and why it would be refused ("" each for none),
-- in the menu's order, flat (Vr.SetSupportList(sName, sIcon, sDesignator,
-- sReason, ...)).
function Refresh()
	_bRefreshQueued = false
	local bOk, sError = pcall(_Refresh)
	if not bOk then
		Vr.Log("MrxVrSupport.Refresh: " .. tostring(sError))
	end
end

function _Refresh()
	local tFlat = {}
	local oMenu = _Menu()
	if oMenu then
		local tData = oMenu.CustomData
		local uCharacter = Player.GetCharacter(oMenu:GetOwner())
		for nIndex = 1, tData.nNumberOfItems or 0 do
			local oItem = tData.tItemList[nIndex]
			local oSupport = oItem and oItem.oSupport
			local sReason = "none"
			if "table" == type(oSupport) then
				sReason = _tMenuModule.CanTrigger(oSupport, tData.bShootingGalleryMode) or ""
			end
			table.insert(tFlat, oItem and oItem.sName or "")
			table.insert(tFlat, oItem and oItem.sIcon or "")
			table.insert(tFlat, DesignatorOf(oSupport, uCharacter) or "")
			table.insert(tFlat, sReason)
		end
	end

	Vr.SetSupportList(unpack(tFlat))
end

-- Entry nIndex (1-based, the menu's order) for VR hand nHand (0 left, 1
-- right), as the menu's Trigger fires it: its CanTrigger, then its
-- TriggerItem, the designator's trigger not pulled (the hand's own trigger
-- uses it, as the stock laser's always is). Commence's result: false is a
-- refusal (no recruit); a designator's guid is success (Trigger's cue plays);
-- nil is no answer: the equip was refused, or the support discards its
-- result (MrxSupportTransit.Commence returns nothing; stock Trigger then
-- skips the cue and the flying icon). The carrier decides by its hand
-- record: a designator taken into the hand is a commencement. Nothing is
-- paid until the designation completes. The answer: Vr.SupportActivated(
-- nHand, bOk, sReason).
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
		sReason = _tMenuModule.CanTrigger(oSupport, tData.bShootingGalleryMode)
	end

	local bOk = false
	if not sReason then
		local result = _tMenuModule.TriggerItem(oSupport, false)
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
	OnMenuChanged(oMenu)
end
