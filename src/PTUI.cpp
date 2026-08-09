#include "PTUI.h"

#include "Config.h"
#include "TemperGate.h"

namespace {
    // Every control writes straight into Config and the section saves once at the end, so a
    // change survives a reload without needing a game restart. Load() and Save() must stay
    // field-for-field symmetric or a value edited here is silently discarded.
    // The framework exposes SliderFloat/SliderInt/SliderScalar but no SliderDouble, and the
    // tunables are doubles because the break-chance maths is done in double.
    bool SliderDouble(const char* a_label, double* a_value, double a_min, double a_max,
                      const char* a_format) {
        return SliderScalar(a_label, ImGuiDataType_Double, a_value, &a_min, &a_max, a_format);
    }

    void Commit(bool a_changed) {
        if (a_changed) Config::GetSingleton()->Save();
    }

    // The break-chance table is the thing most worth tuning, and a raw percentage says
    // little on its own - what matters is the odds the player actually sees. Show the
    // success chance at the current Smithing level beside each base value.
    double SuccessAt(int a_level) {
        return 100.0 - TemperGate::BreakChanceFor(a_level);
    }
}

void PTUI::Register() {
    if (!SKSEMenuFramework::IsInstalled()) {
        logger::info("SKSE Menu Framework not installed - in-game settings menu disabled.");
        return;
    }

    SKSEMenuFramework::SetSection("Progressive Tempering");
    SKSEMenuFramework::AddSectionItem("Stepping", RenderStepping);
    SKSEMenuFramework::AddSectionItem("Break chance", RenderBreakChance);
    SKSEMenuFramework::AddSectionItem("Failure", RenderFailure);
    SKSEMenuFramework::AddSectionItem("Crafting menu", RenderCraftingMenu);
    logger::info("In-game settings menu registered.");
}

void __stdcall PTUI::RenderStepping() {
    auto* cfg = Config::GetSingleton();
    bool changed = false;

    if (CollapsingHeader("Levels per temper", ImGuiTreeNodeFlags_DefaultOpen)) {
        Text("How many temper levels a single bench action is worth.");
        if (SliderInt("Step size", &cfg->stepSize, 1, 6)) changed = true;

        Spacing();
        Text("Above this level, use the larger step instead. With Forgemaster these are");
        Text("the Grandmaster tiers, which also cost a heart stone per attempt.");
        if (SliderInt("Large step above level", &cfg->largeStepAboveLevel, 0, 14)) changed = true;
        if (SliderInt("Large step size", &cfg->largeStepSize, 1, 6)) changed = true;
    }

    if (CollapsingHeader("Repair", ImGuiTreeNodeFlags_DefaultOpen)) {
        Text("A worn item's bench action is a free repair rather than a temper attempt.");
        Text("Without a durability mod nothing wears, so this never triggers.");
        if (SliderInt("Wear before it counts as worn", &cfg->repairBandThreshold, 1, 500))
            changed = true;
        Text("(in ten-thousandths of health; 1 = any measurable wear)");
    }

    Commit(changed);
}

void __stdcall PTUI::RenderBreakChance() {
    auto* cfg = Config::GetSingleton();
    bool changed = false;

    if (CollapsingHeader("Reductions", ImGuiTreeNodeFlags_DefaultOpen)) {
        Text("Smithing shrinks the break chance proportionally - it never removes it.");
        Text("The reduction scales linearly with skill and peaks at Smithing 100.");
        if (SliderDouble("Most it can shrink by (at Smithing 100)", &cfg->skillScaling, 0.0, 100.0,
                         "%.0f%%"))
            changed = true;

        // The setting is a ceiling reached at skill 100; what the character standing at the
        // bench actually gets is the useful number.
        double skill = 0.0;
        if (const auto player = RE::PlayerCharacter::GetSingleton())
            skill = player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kSmithing);
        skill = (std::clamp)(skill, 0.0, 100.0);
        const double nowPct = skill / 100.0 * cfg->skillScaling;
        Text("At your Smithing (%.0f): break chance shrunk by %.0f%% -- a 60%% base becomes %.0f%%.",
             skill, nowPct, 60.0 * (1.0 - nowPct / 100.0));

        Spacing();
        if (Checkbox("Steady Hand perk enabled", &cfg->perkEnabled)) changed = true;
        Text("Multiplies the remaining break chance when the player has the perk.");
        Text("0.80 = a 20%% cut.");
        if (SliderDouble("Perk multiplier", &cfg->perkRankMultiplier, 0.1, 1.0, "%.2f"))
            changed = true;
    }

    if (CollapsingHeader("Base chance per target level", ImGuiTreeNodeFlags_DefaultOpen)) {
        Text("Chance a temper TO that level destroys the item, BEFORE reductions.");
        Text("Values above 100 are allowed - only the final chance is clamped.");
        Spacing();

        if (BeginTable("##bases", 3, ImGuiTableFlags_NoBordersInBody)) {
            TableSetupColumn("Level");
            TableSetupColumn("Base");
            TableSetupColumn("Success now");
            TableHeadersRow();

            for (int level = 1; level < static_cast<int>(cfg->breakChance.size()); ++level) {
                TableNextRow();
                TableNextColumn();
                Text("+%d", level);

                TableNextColumn();
                PushID(level);
                if (SliderDouble("##base", &cfg->breakChance[level], 0.0, 150.0, "%.0f"))
                    changed = true;
                PopID();

                // The number that actually matters: what this works out to for the
                // character standing at the bench, perk and skill included.
                TableNextColumn();
                Text("%.0f%%", SuccessAt(level));
            }
            EndTable();
        }
    }

    Commit(changed);
}

void __stdcall PTUI::RenderFailure() {
    auto* cfg = Config::GetSingleton();
    bool changed = false;

    if (CollapsingHeader("What a failed temper costs", ImGuiTreeNodeFlags_DefaultOpen)) {
        Text("A failed temper destroys the item. Protected items lose levels instead.");
        Spacing();

        if (Checkbox("Downgrade ALL items (never destroy)", &cfg->downgradeAllItems))
            changed = true;
        Text("Turns the mod from 'gamble your item' into 'gamble your progress'.");

        Spacing();
        if (Checkbox("Protect quest items", &cfg->downgradeQuestItems)) changed = true;
        Text("A quest can check an item's state, so destroying one can break it.");

        Spacing();
        if (Checkbox("Play a sound on failure", &cfg->failureSound)) changed = true;
        Text("Vanilla's lockpick-break snap, for a ruined item and a damaged one alike.");

        Spacing();
        Text("Levels lost on a protected failure. The drop is from the level the item");
        Text("HAD, not the one it was reaching for.");
        if (SliderInt("Levels lost", &cfg->downgradeLevels, 1, 6)) changed = true;

        Spacing();
        Text("Keyword: %s  (%s)", cfg->downgradeKeyword.c_str(),
             cfg->downgradeKeywordForm ? "found" : "NOT FOUND");
        Text("Distributed by ProgressiveTempering_KID.ini. Requires KID.");
    }

    if (CollapsingHeader("Heart stones (Forgemaster)")) {
        if (Checkbox("Refund stones a step did not need", &cfg->refundUnusedHeartStones))
            changed = true;
        if (Checkbox("Plugin spends the stone", &cfg->consumeOnGrandmasterStep)) changed = true;
        Text("Enable the second option ONLY alongside the Forgemaster script patch,");
        Text("or stones are taken twice.");
    }

    Commit(changed);
}

void __stdcall PTUI::RenderCraftingMenu() {
    auto* cfg = Config::GetSingleton();
    bool changed = false;

    if (CollapsingHeader("Preview and prompt", ImGuiTreeNodeFlags_DefaultOpen)) {
        Text("The menu previews the full perk ceiling rather than the single step this");
        Text("mod applies. This rewrites it to the real next level.");
        if (Checkbox("Correct the preview level", &cfg->fixPreview)) changed = true;

        Spacing();
        if (Checkbox("Reword the confirmation prompt", &cfg->fixConfirmWording)) changed = true;
        Text("Says 'repair' when the action is a repair, and shows the success chance.");
    }

    if (CollapsingHeader("Repair at the ceiling", ImGuiTreeNodeFlags_DefaultOpen)) {
        Text("The bench greys out anything already at the quality your perks allow,");
        Text("judging it on temper level alone. A worn item at that ceiling still has");
        Text("condition to restore, so without this your best gear can never be");
        Text("repaired once it is finished.");
        Spacing();
        if (Checkbox("Allow repairing items at the ceiling", &cfg->allowCeilingRepair))
            changed = true;
        Text("Repair only. An item with nothing to restore is still refused, free.");
    }

    if (CollapsingHeader("Diagnostics")) {
        if (Checkbox("Notifications", &cfg->notifications)) changed = true;
        Spacing();
        if (Checkbox("Dry run (log only, change nothing)", &cfg->dryRun)) changed = true;
        Text("Nothing is written and no item is destroyed. For testing tuning safely.");
    }

    Commit(changed);
}
