#pragma once

class TemperGate {
public:
    // Snapshot every weapon/armor stack's health when the crafting menu opens, so that
    // after a temper we can tell which exact stack the game touched. The temper hook only
    // hands us a base form, which is not enough to disambiguate two identical swords.
    static void SnapshotInventory();
    static void ClearSnapshot();

    // Called from the tempering hook, AFTER the game has written the new health.
    static void OnTempered(RE::TESForm* a_form);

    // Percent chance a temper TO the given level destroys the item, after Smithing-skill
    // and Steady Hand reductions. Shared with the crafting menu so the odds shown to the
    // player and the odds actually rolled can never drift apart.
    static double BreakChanceFor(int a_targetLevel);

    // Lowest true health (ten-thousandths) recorded for this form when the crafting menu
    // opened, or -1. The smithing menu's own health field FLOORS AT 1.0000, so it cannot
    // see Equipment Durability wear on an untempered item - this snapshot can.
    static int LowestSnapshotUnitsFor(RE::TESForm* a_form);

    // Real ExtraHealth for this form, read LIVE from the player's inventory, restricted to
    // stacks already at a_expectedLevel (so a pristine +1 is never mistaken for a worn +0).
    // Returns the LOWEST match, or -1. The smithing menu cannot answer this: its own health
    // field floors at 1.0000, and its selected-entry pointer is null on most calls and
    // carries the PROJECTED result when it isn't.
    static int LiveUnitsFor(RE::TESForm* a_form, int a_expectedLevel);

    // Restore the most-worn stack of this form at a_expectedLevel to the top of its band.
    // Used only for the ceiling-repair case: an item already at the perk ceiling has no
    // temper left to attempt, so the engine's craft path does nothing for it and the
    // restore has to be written here. Returns true if a stack was actually repaired.
    static bool RepairToBandTop(RE::TESForm* a_form, int a_expectedLevel);

private:
    // Health AND stack count. The count is what distinguishes "the game split this item
    // off an already-tempered pile" (that pile's count drops by one) from "this item came
    // from the plain, extra-data-less pile" (no count changes anywhere). Without it, a
    // brand-new ExtraDataList has no reliable baseline and borrows a sibling's level.
    struct Snap {
        RE::TESForm* form{ nullptr };
        int          units{ 0 };
        int          count{ 0 };
    };

    static inline std::unordered_map<RE::ExtraDataList*, Snap> _snapshot;
    static inline bool                                         _haveSnapshot{ false };

    // Heart stones are reconciled on crafting-menu CLOSE rather than immediately, because
    // Forgemaster removes them from a Papyrus quest fragment whose timing relative to this
    // C++ sink is not guaranteed. Menu close is unambiguously after it.
    //
    // Reconciled by COUNTING rather than by assuming a removal happened: remember how many
    // stones were held when the menu opened, count how many steps legitimately entered the
    // Grandmaster tiers, and restore only the shortfall. That way the plugin cannot mint
    // stones if Forgemaster's script is ever patched to stop taking them, and it self-
    // corrects if some other mod takes one too.
    static inline int _heartStonesAtOpen{ 0 };
    static inline int _grandmasterSteps{ 0 };
};
