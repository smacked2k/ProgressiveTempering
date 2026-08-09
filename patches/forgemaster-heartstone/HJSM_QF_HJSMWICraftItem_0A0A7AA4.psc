;BEGIN FRAGMENT CODE - Do not edit anything between this and the end comment
;NEXT FRAGMENT INDEX 3
Scriptname HJSM_QF_HJSMWICraftItem_0A0A7AA4 Extends Quest Hidden

;BEGIN FRAGMENT Fragment_1
Function Fragment_1()
;BEGIN CODE
; --- Progressive Tempering patch -------------------------------------------------
; Upstream Forgemaster ran here:
;     Game.GetPlayer().RemoveItem(DLC2HeartStone, 1)
; unconditionally on every craft. That is correct for stock Forgemaster, where one
; temper takes an item straight to Grandmaster, so one craft == one stone.
;
; Progressive Tempering advances a single tier per temper, so that line billed a
; stone for every step, including the many steps below the Grandmaster tiers a
; heart stone is meant to buy. The removal now lives in the SKSE plugin, which
; spends exactly one stone per step that actually enters Grandmaster.
;
; The menu refresh below is kept verbatim: once the last stone is gone the perk
; condition changes, and the crafting menu has to be rebuilt to stop offering the
; Grandmaster tiers. GetItemCount here reflects the plugin's removal.
; -------------------------------------------------------------------------------
if Game.GetPlayer().GetItemCount(DLC2HeartStone) == 0
 if SKSE.GetVersionRelease() > 0
  UI.InvokeString("HUD Menu", "_global.skse.CloseMenu", "Crafting Menu")
  UI.InvokeString("HUD Menu", "_global.skse.OpenMenu", "Crafting Menu")
 else
  Game.GetPlayer().PlayIdle(IdleSharpeningWheelExit)
 endif
endif
Stop()
;END CODE
EndFunction
;END FRAGMENT

;END FRAGMENT CODE - Do not edit anything between this and the begin comment

MiscObject Property DLC2HeartStone  Auto

Idle Property IdleSharpeningWheelExit  Auto
