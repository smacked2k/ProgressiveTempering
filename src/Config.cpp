#include "Config.h"

#include <SimpleIni.h>

namespace {
    constexpr auto kIniPath = "Data/SKSE/Plugins/ProgressiveTempering.ini";

    // "0x000800|SomePlugin.esp" -> the form, or nullptr.
    RE::TESForm* ParseForm(const std::string& a_spec) {
        const auto bar = a_spec.find('|');
        if (bar == std::string::npos) return nullptr;

        const auto idText = a_spec.substr(0, bar);
        const auto plugin = a_spec.substr(bar + 1);

        std::uint32_t localID = 0;
        try {
            localID = static_cast<std::uint32_t>(std::stoul(idText, nullptr, 16));
        } catch (...) {
            return nullptr;
        }

        const auto handler = RE::TESDataHandler::GetSingleton();
        return handler ? handler->LookupForm(localID, plugin) : nullptr;
    }
}

Config* Config::GetSingleton() {
    static Config singleton;
    return &singleton;
}

void Config::Load() {
    // Defaults tuned so +1 is near-certain and the top end is a real gamble. Levels above
    // 6 are the Grandmaster tiers, which also cost a heart stone per attempt.
    breakChance = { 0.0,
                    2.0, 8.0, 20.0, 35.0, 50.0, 65.0,
                    70.0, 72.0, 74.0, 76.0, 78.0, 80.0, 80.0, 80.0, 80.0 };

    CSimpleIniA ini;
    ini.SetUnicode();
    if (ini.LoadFile(kIniPath) < 0) {
        logger::warn("No {} found - using built-in defaults (DryRun stays ON).", kIniPath);
        return;
    }

    dryRun        = ini.GetBoolValue("General", "DryRun", dryRun);
    notifications = ini.GetBoolValue("General", "Notifications", notifications);

    stepSize            = static_cast<int>(ini.GetLongValue("Stepping", "StepSize", stepSize));
    largeStepAboveLevel = static_cast<int>(ini.GetLongValue("Stepping", "LargeStepAboveLevel", largeStepAboveLevel));
    largeStepSize       = static_cast<int>(ini.GetLongValue("Stepping", "LargeStepSize", largeStepSize));

    skillScaling      = ini.GetDoubleValue("BreakChance", "SkillScaling", skillScaling);
    perkRankMultiplier = ini.GetDoubleValue("BreakChance", "PerkRankMultiplier", perkRankMultiplier);
    for (std::size_t level = 1; level < breakChance.size(); ++level) {
        const auto key = "Level" + std::to_string(level);
        breakChance[level] = ini.GetDoubleValue("BreakChance", key.c_str(), breakChance[level]);
    }

    repairBandThreshold = static_cast<int>(ini.GetLongValue("Repair", "RepairBandThreshold", repairBandThreshold));
    exemptQuestItems    = ini.GetBoolValue("Exemptions", "ExemptQuestItems", exemptQuestItems);

    downgradeKeyword    = ini.GetValue("Failure", "DowngradeKeyword", downgradeKeyword.c_str());
    downgradeLevels     = static_cast<int>(ini.GetLongValue("Failure", "DowngradeLevels", downgradeLevels));
    downgradeQuestItems = ini.GetBoolValue("Failure", "DowngradeQuestItems", downgradeQuestItems);
    downgradeAllItems   = ini.GetBoolValue("Failure", "DowngradeAllItems", downgradeAllItems);
    failureSound        = ini.GetBoolValue("Failure", "FailureSound", failureSound);
    breakSoundForm      = ini.GetValue("Failure", "BreakSoundForm", breakSoundForm.c_str());
    fixPreview          = ini.GetBoolValue("CraftingMenu", "FixPreview", fixPreview);
    probeRows           = ini.GetBoolValue("Diagnostics", "ProbeRows", probeRows);
    fixConfirmWording   = ini.GetBoolValue("CraftingMenu", "FixConfirmWording", fixConfirmWording);
    allowCeilingRepair  = ini.GetBoolValue("CraftingMenu", "AllowCeilingRepair", allowCeilingRepair);
    repairConfirmText   = ini.GetValue("CraftingMenu", "RepairConfirmText", repairConfirmText.c_str());
    temperConfirmText   = ini.GetValue("CraftingMenu", "TemperConfirmText", temperConfirmText.c_str());

    refundUnusedHeartStones = ini.GetBoolValue("HeartStones", "RefundUnused", refundUnusedHeartStones);
    heartStoneForm          = ini.GetValue("HeartStones", "Form", heartStoneForm.c_str());
    consumeOnGrandmasterStep = ini.GetBoolValue("HeartStones", "ConsumeOnGrandmasterStep",
                                                consumeOnGrandmasterStep);

    perkEnabled = ini.GetBoolValue("Perk", "Enabled", perkEnabled);
    perkRank1 = ini.GetValue("Perk", "Rank1", perkRank1.c_str());
    perkRank2 = ini.GetValue("Perk", "Rank2", perkRank2.c_str());

    logger::info("Config loaded. DryRun={}, step={} (>{} -> {}), skillScaling={}%",
                 dryRun, stepSize, largeStepAboveLevel, largeStepSize, skillScaling);
}

// Write every tunable back to the ini. Mirrors Load() field for field - if a setting is
// added to one, add it to the other or the in-game menu will silently discard it.
namespace {
    // SimpleINI's SetDoubleValue writes "%f" - 21 becomes "21.000000", and the noise grows
    // every time a slider is touched. Write the shortest round-trippable form instead.
    void SetTrimmedDouble(CSimpleIniA& a_ini, const char* a_section, const char* a_key,
                          double a_value) {
        a_ini.SetValue(a_section, a_key, std::format("{:g}", a_value).c_str());
    }
}

void Config::Save() {
    CSimpleIniA ini;
    ini.SetUnicode();
    ini.LoadFile(kIniPath);  // keep comments and any keys we do not own

    ini.SetBoolValue("General", "DryRun", dryRun);
    ini.SetBoolValue("General", "Notifications", notifications);

    ini.SetLongValue("Stepping", "StepSize", stepSize);
    ini.SetLongValue("Stepping", "LargeStepAboveLevel", largeStepAboveLevel);
    ini.SetLongValue("Stepping", "LargeStepSize", largeStepSize);

    SetTrimmedDouble(ini, "BreakChance", "SkillScaling", skillScaling);
    SetTrimmedDouble(ini, "BreakChance", "PerkRankMultiplier", perkRankMultiplier);
    for (std::size_t level = 1; level < breakChance.size(); ++level) {
        const auto key = "Level" + std::to_string(level);
        SetTrimmedDouble(ini, "BreakChance", key.c_str(), breakChance[level]);
    }

    ini.SetLongValue("Repair", "RepairBandThreshold", repairBandThreshold);

    ini.SetValue("Failure", "DowngradeKeyword", downgradeKeyword.c_str());
    ini.SetLongValue("Failure", "DowngradeLevels", downgradeLevels);
    ini.SetBoolValue("Failure", "DowngradeQuestItems", downgradeQuestItems);
    ini.SetBoolValue("Failure", "DowngradeAllItems", downgradeAllItems);
    ini.SetBoolValue("Failure", "FailureSound", failureSound);
    ini.SetValue("Failure", "BreakSoundForm", breakSoundForm.c_str());

    ini.SetBoolValue("Exemptions", "ExemptQuestItems", exemptQuestItems);

    ini.SetBoolValue("HeartStones", "RefundUnused", refundUnusedHeartStones);
    ini.SetBoolValue("HeartStones", "ConsumeOnGrandmasterStep", consumeOnGrandmasterStep);

    ini.SetBoolValue("CraftingMenu", "FixPreview", fixPreview);
    ini.SetBoolValue("CraftingMenu", "FixConfirmWording", fixConfirmWording);
    ini.SetBoolValue("CraftingMenu", "AllowCeilingRepair", allowCeilingRepair);

    ini.SetBoolValue("Perk", "Enabled", perkEnabled);

    if (ini.SaveFile(kIniPath) < 0)
        logger::error("Could not write {}", kIniPath);
}

void Config::ResolveForms() {
    perk1 = ParseForm(perkRank1) ? ParseForm(perkRank1)->As<RE::BGSPerk>() : nullptr;
    perk2 = ParseForm(perkRank2) ? ParseForm(perkRank2)->As<RE::BGSPerk>() : nullptr;

    // Absent perks are fine - the plugin simply never applies the perk discount. This is
    // deliberate: the DLL must work before the ESP exists.
    if (const auto form = ParseForm(heartStoneForm))
        heartStone = form->As<RE::TESBoundObject>();
    logger::info("Heart stone form resolved: {}", heartStone ? "ok" : "MISSING (refund disabled)");

    breakSound = nullptr;
    if (const auto form = ParseForm(breakSoundForm))
        breakSound = form->As<RE::BGSSoundDescriptorForm>();
    logger::info("Break sound resolved: {}",
                 breakSound ? "ok (plugin-owned)" : "MISSING - using vanilla descriptor");

    downgradeKeywordForm = nullptr;
    if (!downgradeKeyword.empty()) {
        if (const auto handler = RE::TESDataHandler::GetSingleton()) {
            for (const auto kw : handler->GetFormArray<RE::BGSKeyword>()) {
                if (kw && kw->formEditorID == downgradeKeyword.c_str()) {
                    downgradeKeywordForm = kw;
                    break;
                }
            }
        }
    }
    logger::info("Downgrade keyword '{}': {}", downgradeKeyword,
                 downgradeKeywordForm ? "found" : "NOT FOUND (nothing is keyword-protected)");

    logger::info("Steady Hand perks resolved: rank1={}, rank2={}",
                 perk1 ? "ok" : "missing", perk2 ? "ok" : "missing");

    if (const auto handler = RE::TESDataHandler::GetSingleton()) {
        if (handler->LookupModByName("TBC.esp")) {
            logger::warn("=====================================================================");
            logger::warn("TBC.esp (Tempering Break Chance) is ACTIVE. This plugin supersedes it.");
            logger::warn("Leaving both enabled means TWO independent break rolls per temper,");
            logger::warn("and TBC removes an arbitrary copy of the item rather than the one you");
            logger::warn("tempered. Disable TBC.esp.");
            logger::warn("=====================================================================");
        }
    }
}
