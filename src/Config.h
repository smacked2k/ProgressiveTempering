#pragma once

// All tempering maths is done in integer ten-thousandths of item health, matching the
// precision Equipment Durability System NG rounds to. Health 1.0000 == 10000 units,
// and one temper level is 1000 units.
namespace Units {
    inline constexpr int kBase = 10000;   // untempered
    inline constexpr int kLevel = 1000;   // one temper level

    // GetTemperFactor derives the displayed level by rounding health UP to the nearest
    // tenth, so level N covers (1.0 + (N-1)/10, 1.0 + N/10]. Writing exactly the top of
    // the band leaves a full level of durability headroom before the level visibly drops.
    // Sockets of Skyrim marks socketed/corrupted instances with a SUB-VISIBLE
    // health nudge (1.00001..1.00097) so they don't merge into stacks. Rounded
    // to units that lands 1..10 above kBase - inside level 1's band - so this
    // mod read a merely-tagged item as "tempered to I" and offered to "repair"
    // it up to 1.1 (real ingot spent, no real change). Anything within this
    // epsilon of base is untempered; a genuine level 1 is written at the TOP
    // of its band (11000 units), a thousand units clear of the threshold.
    inline constexpr int kTagEpsilon = 20;  // 0.002 health

    inline constexpr int LevelFromUnits(int a_units) {
        if (a_units <= kBase + kTagEpsilon) return 0;
        return (a_units - kBase + kLevel - 1) / kLevel;
    }

    inline constexpr int TopOfBand(int a_level) { return kBase + (a_level * kLevel); }

    inline int FromHealth(float a_health) {
        return static_cast<int>(std::lround(static_cast<double>(a_health) * kBase));
    }

    inline float ToHealth(int a_units) { return static_cast<float>(a_units) / kBase; }
}

class Config {
public:
    static Config* GetSingleton();
    void Load();

    // --- General ---
    // When true nothing is written and no item is destroyed; every decision is logged
    // instead. This is the safe default so a fresh install cannot eat gear.
    bool dryRun{ true };
    bool notifications{ true };

    // --- Stepping ---
    int  stepSize{ 1 };            // levels gained per successful temper
    int  largeStepAboveLevel{ 6 }; // at or above this level, use largeStepSize instead
    int  largeStepSize{ 2 };       // Grandmaster tiers: 6 -> 8 -> 10 -> 12

    // --- Break chance ---
    // Percent chance that a temper to the given target level destroys the item, before
    // skill and perk reductions. Index 0 is unused; index N is a temper TO level N.
    std::array<double, 16> breakChance{};
    double skillScaling{ 80.0 };   // percent of the chance removed at Smithing 100
    double perkRankMultiplier{ 0.75 };  // multiplied once per rank of the Steady Hand perk

    // --- Repair ---
    // An item more than this many units below the top of its band counts as worn, and its
    // bench action becomes a free repair instead of a temper attempt.
    int repairBandThreshold{ 1 };

    // Play a sound when an attempt fails - vanilla's lockpick-break snap, for both a ruined
    // item and a protected one that only lost levels.
    bool failureSound{ true };
    // The mod's own descriptor, so a sound replacer overriding vanilla's cannot change the
    // cue. Falls back to vanilla's UILockpickingPickBreak if the ESP is absent - the DLL has
    // to work before the plugin loads, as it does for the perk and the heart stone.
    std::string         breakSoundForm{ "0x000802|ProgressiveTempering.esp" };
    RE::BGSSoundDescriptorForm* breakSound{ nullptr };

    // --- Heart stones (Forgemaster) ---
    // Forgemaster's HJSMWICraftItem quest fragment runs
    //     Game.GetPlayer().RemoveItem(DLC2HeartStone, 1)
    // on EVERY craft, unconditionally. In vanilla Forgemaster that is fair - one temper
    // takes you straight to Grandmaster. With a one-level-per-temper clamp it bills a
    // stone for every step, including steps far below the Grandmaster tier the stone is
    // supposed to buy. Refund the stone whenever the step did not need it.
    bool        refundUnusedHeartStones{ true };
    // Set true ONLY when Forgemaster's HJSM_QF_HJSMWICraftItem fragment has been patched to
    // stop removing a stone itself. Then the plugin spends exactly one per Grandmaster
    // step. With stock Forgemaster leave this false, or stones get taken twice.
    bool        consumeOnGrandmasterStep{ false };
    std::string heartStoneForm{ "0x017749|Dragonborn.esm" };
    RE::TESBoundObject* heartStone{ nullptr };

    // --- Crafting menu presentation ---
    // The menu previews the full perk ceiling; these correct it to the real next step and
    // reword the confirmation prompt when the action is a repair.
    bool        fixPreview{ true };
    bool        probeRows{ false };   // read-only row diagnostics
    bool        fixConfirmWording{ true };
    // The engine greys out any row whose item is already at the perk ceiling, judging it
    // "cannot be improved" from health alone. With a durability mod that is wrong: a worn
    // item at the ceiling has real condition to restore, but the bench refuses to touch it,
    // so top-tier gear can never be repaired. This re-enables exactly those rows.
    bool        allowCeilingRepair{ true };
    std::string repairConfirmText{ "Do you want to repair this item?" };
    std::string temperConfirmText{ "Do you want to temper this item?  ({}% chance to succeed)" };

    // --- Failure outcome ---
    // A failed temper normally destroys the item. Protected items lose levels instead:
    // artifacts are irreplaceable, so losing one to a dice roll reads as a bug rather than
    // a gamble. Quest items are protected by default for the stronger reason that a quest
    // can check an item's state.
    //
    // Protection is a KEYWORD, distributed with KID, so users tag whatever they consider an
    // artifact - including items from mods this one has never heard of - without anyone
    // maintaining a FormID list. Keyword-by-EditorID also survives ESL compaction, which raw
    // FormIDs do not.
    std::string downgradeKeyword{ "PT_NoDestroyOnFail" };
    int         downgradeLevels{ 1 };
    bool        downgradeQuestItems{ true };
    bool        downgradeAllItems{ false };  // flip to make EVERY failure a downgrade

    RE::BGSKeyword* downgradeKeywordForm{ nullptr };

    // --- Exemptions ---
    bool exemptQuestItems{ false };  // superseded by downgradeQuestItems; kept for opt-out

    // --- Perk ---
    std::string perkRank1{ "0x000800|ProgressiveTempering.esp" };
    std::string perkRank2{ "" };  // single-rank perk; intentionally empty

    bool perkEnabled{ true };

    RE::BGSPerk* perk1{ nullptr };
    RE::BGSPerk* perk2{ nullptr };

    void ResolveForms();
    void Save();  // write current values back to the ini (used by the in-game menu)

private:
    Config() = default;
};
