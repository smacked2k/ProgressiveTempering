#include "PreviewFix.h"

#include "Config.h"
#include "TemperGate.h"

#include <Windows.h>
#include <excpt.h>

// The smithing menu previews the FULL perk ceiling ("this will become Legendary/+10")
// while the mod advances a single tier, so the number on screen was always wrong.
//
// Verified on 1.6.1170 by dumping SmithingMenu memory during real selections:
//
//   SmithingItemEntry (0x30 bytes), indexed by the menu's currentIndex at +0x150:
//     +0x18  float  the item's CURRENT health   - tracked the highlighted item exactly
//                                                 (1.0000 / 1.1000 / 1.2000)
//     +0x1C  float  the PROJECTED health        - constant 2.0000 (= level 10) for every
//                                                 item, which is precisely the "10" shown
//
// CommonLib labels +0x1C "kSmithing actor value?" - it is not. Rewriting it before the
// item card is built makes the preview show the real next step. The row also carries a
// TESForm* at +0x00, but it is not needed: +0x18 gives the current level directly.
//
// This hooks a VTABLE slot (no stolen instruction bytes) and only touches a float inside
// an array whose pointer, length and index are all validated first.
namespace {
    using SmithingMenu = RE::CraftingSubMenus::SmithingMenu;

    constexpr std::size_t kEntrySize     = 0x30;
    constexpr std::size_t kOffRecipes    = 0x100;  // BSTArray<SmithingItemEntry>: data ptr
    constexpr std::size_t kOffRecipeLen  = 0x108;  // ... then size as u32
    constexpr std::size_t kOffIndices    = 0x150;  // currentIndex u32, selectedIndex i32
    constexpr std::size_t kOffSelected   = 0x160;  // InventoryEntryData* for the highlighted item
    constexpr std::size_t kEntryCurrent  = 0x18;
    constexpr std::size_t kEntryPreview  = 0x1C;

    bool SafeRead(const void* a_at, void* a_out, std::size_t a_size) {
        if (!a_at) return false;
        __try {
            std::memcpy(a_out, a_at, a_size);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool SafeWriteFloat(void* a_at, float a_value) {
        if (!a_at || (reinterpret_cast<std::uintptr_t>(a_at) & 3) != 0) return false;
        __try {
            *static_cast<float*>(a_at) = a_value;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool LooksLikeGameObject(std::uintptr_t a_candidate) {
        if (a_candidate <= 0x10000 || a_candidate >= 0x7FFFFFFFFFFFull ||
            (a_candidate & 7) != 0)
            return false;
        std::uintptr_t vtable = 0;
        if (!SafeRead(reinterpret_cast<const void*>(a_candidate), &vtable, sizeof(vtable)))
            return false;

        const auto base = REL::Module::get().base();
        const auto dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto nt   = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        return vtable >= base && vtable < base + nt->OptionalHeader.SizeOfImage;
    }

    // The recipe row's TESForm*, validated: its vtable must live in the executable AND the
    // formID it reports must resolve back to the same pointer. TESForm::formID is at 0x14 -
    // reading it at 0x0C (as an earlier probe did) yields garbage and rejects every form.
    // Resolve the item a recipe row refers to.
    //
    // CommonLibSSE-NG types row+0x00 as `TESForm* item`. It is NOT: a live dump showed a
    // pointer there with no vtable inside the executable, which is the signature of an
    // InventoryEntryData - a plain non-polymorphic struct whose FIRST member is the
    // TESBoundObject. (The same dump showed +0x08 and +0x10 both holding
    // ConstructibleObject records, so the header's field names are unreliable throughout;
    // it also mislabels +0x1C, which is the projected health, not an actor value.)
    //
    // So: read the entry, then take the bound object off its front and validate THAT.
    RE::TESForm* RowForm(std::uintptr_t a_row) {
        std::uintptr_t entry = 0;
        if (!SafeRead(reinterpret_cast<const void*>(a_row), &entry, sizeof(entry))) return nullptr;
        if (entry <= 0x10000 || entry >= 0x7FFFFFFFFFFFull || (entry & 7) != 0) return nullptr;

        std::uintptr_t object = 0;
        if (!SafeRead(reinterpret_cast<const void*>(entry), &object, sizeof(object)))
            return nullptr;
        if (!LooksLikeGameObject(object)) return nullptr;

        std::uint32_t formID = 0;
        if (!SafeRead(reinterpret_cast<const void*>(object + 0x14), &formID, sizeof(formID)))
            return nullptr;
        if (!formID || formID == 0xFFFFFFFF) return nullptr;

        const auto form = RE::TESForm::LookupByID(formID);
        return (form && reinterpret_cast<std::uintptr_t>(form) == object) ? form : nullptr;
    }

    // Swaps the confirmation prompt between repair and temper wording. A Setting's string
    // is a plain char*, so this is a pointer swap onto storage we own; the game's original
    // pointer is left untouched so nothing is freed out from under it.
    // The confirmation prompt is the natural place for the odds: it appears at the moment
    // of commitment, and the number comes from the same function that rolls the result, so
    // the two can never disagree. A "{}" in the configured text is replaced with the
    // success percentage; a repair never fails, so its text takes no substitution.
    void SetConfirmWording(bool a_isRepair, double a_breakChance) {
        const auto cfg = Config::GetSingleton();
        if (!cfg->fixConfirmWording) return;

        const auto collection = RE::GameSettingCollection::GetSingleton();
        if (!collection) return;
        const auto setting = collection->GetSetting("sSmithingConfirm");
        if (!setting || setting->GetType() != RE::Setting::Type::kString) return;

        // Held for the lifetime of the process: the game keeps the char* and reads it when
        // the dialog opens, so the storage has to outlive this call.
        static std::string buffer;

        buffer = a_isRepair ? cfg->repairConfirmText : cfg->temperConfirmText;
        if (const auto slot = buffer.find("{}"); slot != std::string::npos) {
            const double success = (std::clamp)(100.0 - a_breakChance, 0.0, 100.0);
            buffer.replace(slot, 2, std::format("{:.0f}", success));
        }

        setting->data.s = buffer.data();
    }

    void ApplyPreviewClamp(SmithingMenu* a_this) {
        const auto cfg = Config::GetSingleton();
        if (!cfg->fixPreview || !a_this) return;

        const auto self = reinterpret_cast<std::uintptr_t>(a_this);

        std::uintptr_t recipes = 0;
        std::uint32_t  count = 0, currentIndex = 0;
        if (!SafeRead(reinterpret_cast<const void*>(self + kOffRecipes), &recipes, sizeof(recipes)))
            return;
        if (!SafeRead(reinterpret_cast<const void*>(self + kOffRecipeLen), &count, sizeof(count)))
            return;
        if (!SafeRead(reinterpret_cast<const void*>(self + kOffIndices), &currentIndex,
                      sizeof(currentIndex)))
            return;

        if (!recipes || count == 0 || count > 4096 || currentIndex >= count) return;

        const auto row = recipes + (static_cast<std::uintptr_t>(currentIndex) * kEntrySize);

        float current = 0.0f, preview = 0.0f;
        if (!SafeRead(reinterpret_cast<const void*>(row + kEntryCurrent), &current, sizeof(float)))
            return;
        if (!SafeRead(reinterpret_cast<const void*>(row + kEntryPreview), &preview, sizeof(float)))
            return;
        if (!std::isfinite(current) || !std::isfinite(preview)) return;
        if (current < 0.5f || preview < 0.5f || preview > 10.0f) return;

        // Prefer the item's real ExtraHealth; the menu's float FLOORS AT 1.0000 and so is
        // blind to Equipment Durability wear on an untempered item - which made a worn +0
        // item promise a temper to +1 and then merely repair itself.
        // The menu's selected-entry pointer (+0x160) is deliberately NOT used: it is null on
        // most calls, and when populated it carries the PROJECTED temper result rather than
        // the item's condition - so it classified every item as already-at-band-top and
        // always chose TEMPER. Resolve the real health from the player's inventory instead.
        const auto rowForm = RowForm(row);
        const int  menuLevel = Units::LevelFromUnits(Units::FromHealth(current));
        int trueUnits = rowForm ? TemperGate::LiveUnitsFor(rowForm, menuLevel) : -1;
        const int currentUnits = (trueUnits > 0) ? trueUnits : Units::FromHealth(current);
        const int ceilingUnits = Units::FromHealth(preview);
        if (ceilingUnits <= currentUnits) return;  // nothing to improve; leave it alone

        const int currentLevel = Units::LevelFromUnits(currentUnits);
        const int ceilingLevel = Units::LevelFromUnits(ceilingUnits);
        const int topOfBand    = Units::TopOfBand(currentLevel);

        int    target = 0;
        bool   isRepair = false;
        double breakChance = 0.0;

        if (currentUnits < topOfBand - cfg->repairBandThreshold) {
            target = topOfBand;  // worn: this bench action is a free repair
            isRepair = true;
        } else {
            const int step =
                (currentLevel >= cfg->largeStepAboveLevel) ? cfg->largeStepSize : cfg->stepSize;
            const int newLevel = (std::min)(currentLevel + step, ceilingLevel);
            target = Units::TopOfBand(newLevel);
            breakChance = TemperGate::BreakChanceFor(newLevel);
        }


        SafeWriteFloat(reinterpret_cast<void*>(row + kEntryPreview), Units::ToHealth(target));
        SetConfirmWording(isRepair, breakChance);
    }

    struct SetItemCardInfoHook {
        static void thunk(SmithingMenu* a_this, void* a_itemCard) {
            ApplyPreviewClamp(a_this);  // must run BEFORE the card is built
            func(a_this, a_itemCard);
        }

        static inline REL::Relocation<decltype(thunk)> func;
    };
}

void PreviewFix::Install() {
    const auto cfg = Config::GetSingleton();
    if (!cfg->fixPreview && !cfg->fixConfirmWording) return;

    REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_CraftingSubMenus__SmithingMenu[0] };
    SetItemCardInfoHook::func = vtbl.write_vfunc(0x07, SetItemCardInfoHook::thunk);
    logger::info("Hook installed: SmithingMenu::SetItemCardInfo (preview clamp)");
}
