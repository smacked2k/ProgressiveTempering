#include "TemperGate.h"

#include "Config.h"

namespace {
    bool IsTemperable(RE::TESForm* a_form) {
        if (!a_form) return false;
        if (const auto weapon = a_form->As<RE::TESObjectWEAP>())
            return !weapon->IsBound() && !weapon->IsStaff();
        return a_form->As<RE::TESObjectARMO>() != nullptr;
    }

    int ReadUnits(RE::ExtraDataList* a_list) {
        if (!a_list) return Units::kBase;
        const auto xHealth = a_list->GetByType<RE::ExtraHealth>();
        if (!xHealth || xHealth->health == 0.0f) return Units::kBase;
        return Units::FromHealth(xHealth->health);
    }

    void WriteUnits(RE::ExtraDataList* a_list, int a_units) {
        if (!a_list) return;
        auto xHealth = a_list->GetByType<RE::ExtraHealth>();
        if (!xHealth) {
            xHealth = static_cast<RE::ExtraHealth*>(
                RE::ExtraHealth::Create(sizeof(RE::ExtraHealth), RE::VTABLE_ExtraHealth[0].address()));
            a_list->Add(xHealth);
        }
        xHealth->health = Units::ToHealth(a_units);
    }

    struct Stack {
        RE::ExtraDataList* list{ nullptr };
        RE::TESForm*       form{ nullptr };
        int                units{ Units::kBase };
        int                count{ 0 };
    };

    // Every ExtraDataList currently attached to stacks of this base form in the player's
    // inventory. Entries with no extraLists are untempered, unmodified stacks and cannot
    // be the target of a temper, so they are skipped.
    std::vector<Stack> CollectStacks(RE::TESForm* a_form) {
        std::vector<Stack> out;

        const auto player = RE::PlayerCharacter::GetSingleton();
        if (!player) return out;
        const auto changes = player->GetInventoryChanges();
        if (!changes || !changes->entryList) return out;

        for (const auto entry : *changes->entryList) {
            if (!entry || !entry->extraLists) continue;
            if (a_form && entry->GetObject() != a_form) continue;
            for (const auto xList : *entry->extraLists) {
                if (!xList) continue;
                out.push_back({ xList, entry->GetObject(), ReadUnits(xList), xList->GetCount() });
            }
        }
        return out;
    }

    int PerkRank() {
        const auto cfg = Config::GetSingleton();
        const auto player = RE::PlayerCharacter::GetSingleton();
        if (!player) return 0;

        if (!cfg->perkEnabled) return 0;

        int rank = 0;
        if (cfg->perk1 && player->HasPerk(cfg->perk1)) ++rank;
        if (cfg->perk2 && player->HasPerk(cfg->perk2)) ++rank;
        return rank;
    }

    double BreakChanceImpl(int a_targetLevel) {
        const auto cfg = Config::GetSingleton();
        if (a_targetLevel < 1) return 0.0;

        const auto idx = static_cast<std::size_t>(
            (std::min)(a_targetLevel, static_cast<int>(cfg->breakChance.size()) - 1));
        double chance = cfg->breakChance[idx];

        // Smithing skill removes up to skillScaling percent of the chance at level 100.
        const auto player = RE::PlayerCharacter::GetSingleton();
        if (player) {
            const double skill = player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kSmithing);
            const double reduction = (std::clamp)(skill, 0.0, 100.0) / 100.0 * (cfg->skillScaling / 100.0);
            chance *= (1.0 - reduction);
        }

        for (int i = 0; i < PerkRank(); ++i) chance *= cfg->perkRankMultiplier;

        return (std::clamp)(chance, 0.0, 100.0);
    }

    bool Roll(double a_percent) {
        if (a_percent <= 0.0) return false;
        if (a_percent >= 100.0) return true;
        thread_local std::mt19937 mt{ std::random_device{}() };
        std::uniform_real_distribution<double> dist(0.0, 100.0);
        return dist(mt) < a_percent;
    }

    int HeartStoneCount() {
        const auto cfg = Config::GetSingleton();
        const auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !cfg->heartStone) return 0;

        auto counts = player->GetInventoryCounts();
        const auto it = counts.find(cfg->heartStone);
        return it != counts.end() ? it->second : 0;
    }

    // Is this item protected from destruction? Checked against the BASE form's keywords, so
    // a KID-distributed keyword covers every instance without touching ExtraDataLists.
    bool IsProtected(RE::TESForm* a_form, RE::ExtraDataList* a_list) {
        const auto cfg = Config::GetSingleton();
        if (cfg->downgradeAllItems) return true;
        if (cfg->downgradeQuestItems && a_list && a_list->HasQuestObjectAlias()) return true;

        if (cfg->downgradeKeywordForm) {
            if (const auto keywordForm = a_form->As<RE::BGSKeywordForm>())
                return keywordForm->HasKeyword(cfg->downgradeKeywordForm);
        }
        return false;
    }

    // Failure needs a sound: a notification alone is easy to miss, and losing an item to a
    // roll should land. Vanilla has no "your gear broke" cue - it has no durability - so
    // these are the closest existing ones, both UI-category and 2D so they play flat rather
    // than positionally. Base-game masters, the safe exception to owning your own records.
    //
    // They are SNDR with no SOUN wrapper anywhere in the load order, so Papyrus could not
    // reach them; BSAudioManager takes the descriptor's form id directly.
    void PlayFailureSound(bool a_destroyed) {
        const auto cfg = Config::GetSingleton();
        if (!cfg->failureSound) return;

        const auto audio = RE::BSAudioManager::GetSingleton();
        if (!audio) return;

        // One cue for both outcomes: the short metallic snap vanilla uses for a lockpick
        // breaking. The enchanting "item destroyed" sound was tried for the ruined case and
        // did not fit - it reads as a crafting-menu confirmation rather than something
        // going wrong, and it overlaps the bench's own craft sound.
        //
        // It plays from the mod's OWN descriptor (which points at vanilla's audio files) so
        // a replacer overriding UILockpickingPickBreak cannot change it. Only the record is
        // owned; a loose-file replacement of the .wav itself would still apply.
        //
        // Play reports whether it actually started, so the descriptor is tried directly,
        // then by form id, then vanilla's - rather than assuming one of them worked.
        bool played = false;
        if (cfg->breakSound) {
            played = audio->Play(static_cast<RE::BSISoundDescriptor*>(cfg->breakSound));
            if (!played) played = audio->Play(cfg->breakSound->GetFormID());
        }
        if (!played) {
            played = audio->Play(0x000C1916);  // UILockpickingPickBreak
            logger::info("    -> failure sound: owned descriptor silent, used vanilla ({})",
                         played);
        }
        (void)a_destroyed;  // same cue either way, for now
    }

    // Every stack of this form with its true health, so a report of "it changed two items"
    // can be settled from the data instead of from what the crafting list happened to draw.
    void LogStacks(RE::TESForm* a_form, const char* a_when) {
        if (!a_form) return;
        std::string out;
        for (const auto& stack : CollectStacks(a_form))
            out += std::format("[{} units={} count={}] ", static_cast<void*>(stack.list),
                               stack.units, stack.count);
        logger::info("    -> stacks {}: {}", a_when, out.empty() ? "(none with extra data)" : out);
    }

    void Notify(const std::string& a_message) {
        if (Config::GetSingleton()->notifications) RE::DebugNotification(a_message.c_str());
    }
}

int TemperGate::LiveUnitsFor(RE::TESForm* a_form, int a_expectedLevel) {
    if (!a_form) return -1;
    int lowest = -1;
    for (const auto& stack : CollectStacks(a_form)) {
        if (Units::LevelFromUnits(stack.units) != a_expectedLevel) continue;
        if (lowest < 0 || stack.units < lowest) lowest = stack.units;
    }
    return lowest;
}

bool TemperGate::RepairToBandTop(RE::TESForm* a_form, int a_expectedLevel) {
    if (!a_form) return false;

    const int top = Units::TopOfBand(a_expectedLevel);

    // The most-worn matching stack, so repeated visits repair one piece at a time rather
    // than silently restoring a whole pile from a single ingot.
    RE::ExtraDataList* worst = nullptr;
    int worstUnits = top;
    for (const auto& stack : CollectStacks(a_form)) {
        if (Units::LevelFromUnits(stack.units) != a_expectedLevel) continue;
        if (stack.units < worstUnits) {
            worstUnits = stack.units;
            worst = stack.list;
        }
    }
    if (!worst) return false;

    WriteUnits(worst, top);

    // Read it back off the same list. A write that silently fails to stick would look
    // exactly like a repair that worked, and the item would still be worn next visit.
    const int after = ReadUnits(worst);
    logger::info("    -> REPAIR at ceiling: '{}' {} -> {} (level {}), readback {}{}",
                 a_form->GetName(), worstUnits, top, a_expectedLevel, after,
                 after == top ? "" : "  <-- WRITE DID NOT STICK");
    return true;
}

int TemperGate::LowestSnapshotUnitsFor(RE::TESForm* a_form) {
    if (!a_form || !_haveSnapshot) return -1;
    int lowest = -1;
    for (const auto& [list, snap] : _snapshot) {
        if (snap.form != a_form) continue;
        if (lowest < 0 || snap.units < lowest) lowest = snap.units;
    }
    return lowest;
}

double TemperGate::BreakChanceFor(int a_targetLevel) {
    return BreakChanceImpl(a_targetLevel);
}

void TemperGate::SnapshotInventory() {
    _snapshot.clear();
    for (const auto& stack : CollectStacks(nullptr))
        _snapshot[stack.list] = { stack.form, stack.units, stack.count };
    _haveSnapshot = true;
    _heartStonesAtOpen = HeartStoneCount();
    _grandmasterSteps = 0;
    logger::debug("Snapshotted {} stacks on crafting menu open ({} heart stone(s) held).",
                  _snapshot.size(), _heartStonesAtOpen);
}

void TemperGate::ClearSnapshot() {
    _snapshot.clear();
    _haveSnapshot = false;

    const auto cfg = Config::GetSingleton();
    if (cfg->refundUnusedHeartStones && cfg->heartStone) {
        // Only steps that actually entered the Grandmaster tiers are allowed to cost a
        // stone; anything else that went missing is restored.
        const int expected = (std::max)(0, _heartStonesAtOpen - _grandmasterSteps);
        const int actual   = HeartStoneCount();

        if (actual < expected) {
            const int owed = expected - actual;
            if (const auto player = RE::PlayerCharacter::GetSingleton())
                player->AddObjectToContainer(cfg->heartStone, nullptr, owed, nullptr);
            logger::info("Heart stones: had {}, {} Grandmaster step(s) => expected {}, found {}. "
                         "Restored {}.",
                         _heartStonesAtOpen, _grandmasterSteps, expected, actual, owed);
        }
    }
    _heartStonesAtOpen = 0;
    _grandmasterSteps = 0;
}

void TemperGate::OnTempered(RE::TESForm* a_form) {
    const auto cfg = Config::GetSingleton();

    if (!IsTemperable(a_form)) return;
    if (!_haveSnapshot) {
        logger::warn("Temper on '{}' with no snapshot - ignoring.", a_form->GetName());
        return;
    }

    // Find which stack the game just touched: either a list we have never seen (the game
    // split it off an existing stack) or one whose health changed.
    const auto stacks = CollectStacks(a_form);
    std::vector<Stack> candidates;
    std::vector<Stack> unchanged;

    for (const auto& stack : stacks) {
        const auto known = _snapshot.find(stack.list);
        if (known == _snapshot.end() || known->second.units != stack.units)
            candidates.push_back(stack);
        else
            unchanged.push_back(stack);
    }

    logger::info("--- temper on '{}' ({} stacks, {} candidate(s)) ---",
                 a_form->GetName(), stacks.size(), candidates.size());
    for (const auto& stack : stacks) {
        const auto known = _snapshot.find(stack.list);
        logger::debug("    list={} units={} (level {}) count={} | before: {}",
                     static_cast<void*>(stack.list), stack.units, Units::LevelFromUnits(stack.units),
                     stack.count,
                     known == _snapshot.end()
                         ? std::string("NEW")
                         : std::format("{} (count {})", known->second.units, known->second.count));
    }

    if (candidates.size() != 1) {
        logger::warn("    -> {} candidates, cannot identify the tempered stack. Leaving vanilla "
                     "behaviour untouched.",
                     candidates.size());
        return;
    }

    const auto target = candidates.front();

    // Quest items used to return here, skipping the roll entirely. They now take the roll
    // like anything else and are protected at the FAILURE branch, so they can be improved
    // and can only ever lose a level. ExemptQuestItems restores the old skip.
    if (cfg->exemptQuestItems && target.list->HasQuestObjectAlias()) {
        logger::info("    -> quest item, exempt (ExemptQuestItems=true).");
        return;
    }

    // The game has already written the ceiling, so it tells us the true perk-derived
    // maximum without us reimplementing any of Forgemaster's or Adamant's maths.
    const int postUnits    = target.units;
    const int ceilingLevel = Units::LevelFromUnits(postUnits);

    // Pre-temper health. A list we already knew carries its own snapshot value. A
    // brand-new list was split off some parent stack, and identifying WHICH parent is the
    // whole game: picking the wrong one silently mis-reads the item's starting level.
    //
    // Never guess by picking the first sibling - with several stacks of the same weapon at
    // different temper levels that is wrong most of the time, and it made a fresh level-0
    // sword read as level 2 and skip straight there.
    //
    // The parent is the stack that LOST one item to the split, so find it by count:
    //   1. a sibling still present whose count dropped since the snapshot, or
    //   2. a snapshot stack of this form that has vanished (its last item was consumed).
    // If neither, the item came from the plain, extra-data-less pile, which by definition
    // carries no ExtraHealth and is therefore untempered.
    int preUnits = Units::kBase;
    std::string baselineSource = "plain (no extra data) pile";

    if (const auto known = _snapshot.find(target.list); known != _snapshot.end()) {
        preUnits = known->second.units;
        baselineSource = "same list";
    } else {
        for (const auto& sibling : unchanged) {
            const auto snap = _snapshot.find(sibling.list);
            if (snap != _snapshot.end() && sibling.count < snap->second.count) {
                preUnits = snap->second.units;
                baselineSource = std::format("split from list {} (count {} -> {})",
                                             static_cast<void*>(sibling.list),
                                             snap->second.count, sibling.count);
                break;
            }
        }

        if (baselineSource.starts_with("plain")) {
            for (const auto& [list, snap] : _snapshot) {
                if (snap.form != a_form) continue;
                const bool stillPresent = std::any_of(
                    stacks.begin(), stacks.end(),
                    [list = list](const Stack& s) { return s.list == list; });
                if (!stillPresent) {
                    preUnits = snap.units;
                    baselineSource = std::format("consumed list {}", static_cast<void*>(list));
                    break;
                }
            }
        }
    }
    const int preLevel = Units::LevelFromUnits(preUnits);

    logger::info("    -> pre={} (level {}) [baseline: {}], ceiling={} (level {}), perk rank {}",
                 preUnits, preLevel, baselineSource, postUnits, ceilingLevel, PerkRank());

    // Portable Tempering injects negative ModTemperingHealth perks, so the ceiling at a
    // portable station can sit below what the item already is. Never write it downward.
    if (ceilingLevel <= preLevel) {
        const int repaired = Units::TopOfBand(preLevel);
        logger::info("    -> ceiling at or below current level; repair only -> {}", repaired);
        LogStacks(a_form, "before");
        if (!cfg->dryRun && repaired != postUnits) WriteUnits(target.list, repaired);
        LogStacks(a_form, "after");
        _snapshot[target.list] = { a_form, cfg->dryRun ? postUnits : repaired, target.count };
        return;
    }

    // A worn item is repaired rather than improved, so that durability loss never forces
    // the player to gamble. Looted gear also lands mid-band and is indistinguishable from
    // worn gear - both cost one refurbish visit before they can be improved.
    const int topOfCurrentBand = Units::TopOfBand(preLevel);
    if (preUnits < topOfCurrentBand - cfg->repairBandThreshold) {
        logger::info("    -> WORN ({} < {}); repairing to top of band, no level gain, no roll.",
                     preUnits, topOfCurrentBand);
        if (!cfg->dryRun) {
            WriteUnits(target.list, topOfCurrentBand);
            Notify("Repaired.");
        }
        _snapshot[target.list] = { a_form, cfg->dryRun ? postUnits : topOfCurrentBand, target.count };
        return;
    }

    const int step = (preLevel >= cfg->largeStepAboveLevel) ? cfg->largeStepSize : cfg->stepSize;
    const int newLevel = (std::min)(preLevel + step, ceilingLevel);
    const int newUnits = Units::TopOfBand(newLevel);
    const double chance = BreakChanceImpl(newLevel);

    logger::info("    -> TEMPER {} -> {} (step {}), break chance {:.2f}%",
                 preLevel, newLevel, step, chance);

    // A step INTO the Grandmaster tiers is what a heart stone legitimately pays for.
    if (newLevel > cfg->largeStepAboveLevel) {
        ++_grandmasterSteps;
        logger::info("    -> Grandmaster step; one heart stone is legitimately spent.");

        // With Forgemaster's fragment patched to stop taking a stone per craft, the spend
        // happens here instead - once, and only for a step that actually reaches
        // Grandmaster.
        if (cfg->consumeOnGrandmasterStep && cfg->heartStone) {
            if (const auto player = RE::PlayerCharacter::GetSingleton())
                player->RemoveItem(cfg->heartStone, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr,
                                   nullptr);
            logger::info("    -> consumed one heart stone (plugin-owned).");
        }
    }

    const bool broke = Roll(chance);

    const bool protectedItem = IsProtected(a_form, target.list);

    if (cfg->dryRun) {
        logger::info("    -> DRY RUN: would {} (target units {}).",
                     !broke              ? "apply"
                     : protectedItem     ? "DOWNGRADE the item"
                                         : "DESTROY the item",
                     newUnits);
        _snapshot[target.list] = { a_form, postUnits, target.count };
        return;
    }

    if (broke && protectedItem) {
        // Downgrade from the level the item HAD, not the one it was reaching for - the
        // attempt failed, so the new level was never earned.
        const int droppedLevel = (std::max)(0, preLevel - cfg->downgradeLevels);
        const int droppedUnits = Units::TopOfBand(droppedLevel);

        logger::info("    -> FAILED, but protected. {} {} -> {} (units {}), reverting the "
                     "engine's write of {}.",
                     droppedLevel == preLevel ? "Nothing to downgrade;" : "Downgrading",
                     preLevel, droppedLevel, droppedUnits, postUnits);

        PlayFailureSound(false);

        // The ENGINE has already written the new level by the time this runs, so a failure
        // that writes nothing silently GRANTS the temper it just refused. That is what
        // happened to a protected item at +0: nothing to downgrade, so nothing was written,
        // and the item kept the +1 the roll had denied it. Every failure path must write.
        const int restored = (droppedLevel == preLevel) ? preUnits : droppedUnits;
        WriteUnits(target.list, restored);

        Notify(droppedLevel == preLevel
                   ? "Temper failed."
                   : std::string(a_form->GetName()) + " was damaged by the attempt.");
        _snapshot[target.list] = { a_form, restored, target.count };
        return;
    }

    if (broke) {
        logger::info("    -> FAILED. Destroying this exact stack.");
        PlayFailureSound(true);
        _snapshot.erase(target.list);
        Notify(std::string(a_form->GetName()) + " was ruined!");
        if (const auto player = RE::PlayerCharacter::GetSingleton()) {
            if (const auto bound = a_form->As<RE::TESBoundObject>()) {
                player->RemoveItem(bound, 1, RE::ITEM_REMOVE_REASON::kRemove, target.list, nullptr);
            }
        }
        return;
    }

    logger::info("    -> SUCCESS. Writing {}.", newUnits);
    WriteUnits(target.list, newUnits);
    _snapshot[target.list] = { a_form, newUnits, target.count };
}
