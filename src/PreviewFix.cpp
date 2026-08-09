#include "PreviewFix.h"

#include "Config.h"
#include "TemperGate.h"

#include <Windows.h>
#include <excpt.h>
#include <unordered_set>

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
    // The engine's "this item is already as good as your perks allow" marker. Non-zero on
    // exactly the rows the bench greys out for that reason, zero on every improvable row.
    constexpr std::size_t kEntryMarker   = 0x20;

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

    // This row's OWN health, read from the InventoryEntryData the row points at.
    //
    // The inventory-wide lookup this replaces asked "the lowest-health stack of this form",
    // which is wrong the moment two of the same item exist at the same tier: a pristine
    // mace borrowed its worn twin's durability, was declared worn, and had `repair` written
    // as its craft target - so the bench charged an ingot to set the health it already had,
    // repeatedly, while the genuinely worn one stayed damaged.
    //
    // Rows are per-INSTANCE (established in Sockets of Skyrim), so the row's own entry is
    // the authority. Returns -1 when it cannot answer for certain - no extra data at all
    // means a pristine, never-tempered item; several lists on one entry means the row
    // aggregates more than one instance and no single answer is honest.
    int RowUnits(std::uintptr_t a_rowAddr) {
        if (!RowForm(a_rowAddr)) return -1;  // validates the entry and its object

        std::uintptr_t entryPtr = 0;
        if (!SafeRead(reinterpret_cast<const void*>(a_rowAddr), &entryPtr, sizeof(entryPtr)))
            return -1;

        auto* entry = reinterpret_cast<RE::InventoryEntryData*>(entryPtr);
        if (!entry->extraLists) return Units::kBase;  // plain pile: untempered and unworn

        int found = 0;
        int units = Units::kBase;
        for (auto* xList : *entry->extraLists) {
            if (!xList) continue;
            ++found;
            const auto xHealth = xList->GetByType<RE::ExtraHealth>();
            units = (xHealth && xHealth->health > 0.0f) ? Units::FromHealth(xHealth->health)
                                                        : Units::kBase;
        }
        if (found == 0) return Units::kBase;
        return found == 1 ? units : -1;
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


    // Names and values of every member on a GFx object, for diagnostics.
    struct MemberDump : RE::GFxValue::ObjectVisitor {
        std::string out;
        void Visit(const char* a_name, const RE::GFxValue& a_val) override {
            out += a_name;
            out += '=';
            if (a_val.IsBool())        out += a_val.GetBool() ? "true" : "false";
            else if (a_val.IsNumber()) out += std::format("{:g}", a_val.GetNumber());
            else if (a_val.IsString()) out += a_val.GetString();
            else if (a_val.IsArray())  out += "[array]";
            else if (a_val.IsObject()) out += "{obj}";
            else                       out += "?";
            out += "  ";
        }
    };

    // ---- the engine's ceiling, parked before we overwrite it ---------------
    // ApplyPreviewClamp REWRITES +0x1C to the level this mod will actually reach, so after
    // the first clamp that field no longer holds the perk ceiling - it holds our own
    // answer. Reading it back as "the ceiling" made every worn item look as though it were
    // already at its maximum, which refused ordinary repairs at the confirm gate.
    //
    // So the engine's value is parked on first sight and always read from here afterwards.
    // The cache is dropped whenever the recipe array is rebuilt (a craft changes its
    // pointer or length), since row addresses are reused for different items.
    std::unordered_map<std::uintptr_t, float> g_engineCeiling;
    std::uintptr_t                            g_cachedRecipes = 0;
    std::uint32_t                             g_cachedCount = 0;

    // Which rows this mod has enabled, tracked NATIVE-side by row address rather than by a
    // stamp on the Flash object. InvalidateData rebuilds the renderers and can take custom
    // members with it, so a Flash stamp is not a reliable memory of our own decisions - it
    // would read as "not ours yet" on the next pass and re-trigger a rebuild every repaint.
    // Cleared with the ceiling cache, since both are keyed on row addresses.
    // Rows this mod has enabled: row address -> the engine's original marker, plus the
    // InventoryEntryData that row referred to at the time.
    //
    // The identity is essential. Row addresses are REUSED when the list rebuilds after a
    // craft, so a cache keyed on address alone reports a recycled row as one of ours and
    // restores the parked marker onto whatever item now occupies that slot - greying out a
    // perfectly good item that was never touched. Checking the entry pointer means a
    // recycled slot is recognised as new rather than inherited.
    struct OwnedRow {
        float          marker{ 0.0f };
        std::uintptr_t entry{ 0 };
    };
    std::unordered_map<std::uintptr_t, OwnedRow> g_ownedRows;

    // The InventoryEntryData a row points at - its per-instance identity.
    std::uintptr_t RowEntry(std::uintptr_t a_rowAddr) {
        std::uintptr_t entry = 0;
        if (!SafeRead(reinterpret_cast<const void*>(a_rowAddr), &entry, sizeof(entry))) return 0;
        return entry;
    }

    void SyncCeilingCache(std::uintptr_t a_recipes, std::uint32_t a_count) {
        if (a_recipes != g_cachedRecipes || a_count != g_cachedCount) {
            g_engineCeiling.clear();
            g_ownedRows.clear();
            g_cachedRecipes = a_recipes;
            g_cachedCount = a_count;
        }
    }

    float EngineCeiling(std::uintptr_t a_rowAddr, float a_live) {
        const auto [it, inserted] = g_engineCeiling.try_emplace(a_rowAddr, a_live);
        return it->second;
    }

    // One row's condition, as both the clamp and the ceiling-repair pass need it.
    // The menu's own float floors at 1.0000 and so cannot see durability wear on an
    // untempered item; the inventory is asked for the truth instead.
    struct RowState {
        RE::TESForm* form{ nullptr };
        int          units{ 0 };
        int          level{ 0 };
        int          ceilingLevel{ 0 };
        bool         valid{ false };
        bool         atCeiling{ false };
        bool         worn{ false };
    };

    RowState ReadRow(std::uintptr_t a_rowAddr) {
        RowState s;
        float cur = 0.0f, prev = 0.0f;
        if (!SafeRead(reinterpret_cast<const void*>(a_rowAddr + kEntryCurrent), &cur, sizeof(float)))
            return s;
        if (!SafeRead(reinterpret_cast<const void*>(a_rowAddr + kEntryPreview), &prev, sizeof(float)))
            return s;
        if (!std::isfinite(cur) || !std::isfinite(prev)) return s;
        if (cur < 0.5f || prev < 0.5f || prev > 10.0f) return s;

        s.form = RowForm(a_rowAddr);
        const int menuUnits = Units::FromHealth(cur);

        // This row's own instance first; the form-wide lookup only as a last resort, since
        // it cannot tell two stacks of the same item at the same tier apart.
        int trueUnits = RowUnits(a_rowAddr);
        if (trueUnits <= 0 && s.form)
            trueUnits = TemperGate::LiveUnitsFor(s.form, Units::LevelFromUnits(menuUnits));

        s.units        = (trueUnits > 0) ? trueUnits : menuUnits;
        s.level        = Units::LevelFromUnits(s.units);
        s.ceilingLevel = Units::LevelFromUnits(Units::FromHealth(EngineCeiling(a_rowAddr, prev)));
        s.atCeiling    = s.ceilingLevel <= s.level;
        s.worn = s.units < Units::TopOfBand(s.level) - Config::GetSingleton()->repairBandThreshold;
        s.valid = true;
        return s;
    }

    // ---- ceiling repair ----------------------------------------------------
    // The engine decides a row is un-improvable from health alone, so an item already at
    // the perk ceiling is greyed out - correct in vanilla, wrong with a durability mod,
    // where a worn item at the ceiling still has condition to restore. Once top-tier gear
    // reaches its ceiling the bench refuses it forever and it can never be repaired.
    //
    // The greying is a Flash-side `enabled` member on the list row, proven by dumping
    // _entryList at a live bench: a worn +1 dagger at the ceiling was present in the list
    // with enabled=false, while a worn +0 mace below the ceiling had enabled=true. So the
    // row exists and only needs re-enabling - no list rebuild, no recipe synthesis.
    //
    // UpdateList RE-RENDERS and leaves the entry objects intact; InvalidateData rebuilds
    // the data and wipes every mod's row stamps (this cost Legendary Enchants its colours).
    // Only UpdateList is used here.
    bool g_inListUpdate = false;

    void EnableCeilingRepairs(SmithingMenu* a_this) {
        const auto cfg = Config::GetSingleton();
        if (!cfg->allowCeilingRepair || !a_this || g_inListUpdate) return;
        if (!a_this->itemList.IsObject()) return;

        RE::GFxValue rows;
        bool got = a_this->itemList.GetMember("_entryList", &rows) && rows.IsArray();
        if (!got) got = a_this->itemList.GetMember("entryList", &rows) && rows.IsArray();
        if (!got) return;

        const auto self = reinterpret_cast<std::uintptr_t>(a_this);
        std::uintptr_t recipes = 0;
        std::uint32_t  count = 0;
        if (!SafeRead(reinterpret_cast<const void*>(self + kOffRecipes), &recipes, sizeof(recipes)) ||
            !SafeRead(reinterpret_cast<const void*>(self + kOffRecipeLen), &count, sizeof(count)) ||
            !recipes || count == 0 || count > 4096)
            return;

        SyncCeilingCache(recipes, count);

        const auto n = (std::min)(static_cast<std::uint32_t>(rows.GetArraySize()), count);
        int enabled = 0;

        for (std::uint32_t i = 0; i < n; ++i) {
            RE::GFxValue row;
            if (!rows.GetElement(i, &row) || !row.IsObject()) continue;

            const auto rowAddr = recipes + static_cast<std::uintptr_t>(i) * kEntrySize;
            const auto state = ReadRow(rowAddr);
            const bool repairable = state.valid && state.atCeiling && state.worn;

            // Idempotent: the hook runs on every selection change, and this remembers our
            // own decisions so nothing is rewritten - and no rebuild triggered - per repaint.
            // A remembered row counts as ours only while it still refers to the SAME item.
            const auto entryPtr = RowEntry(rowAddr);
            auto       owned = g_ownedRows.find(rowAddr);
            if (owned != g_ownedRows.end() && owned->second.entry != entryPtr) {
                g_ownedRows.erase(owned);        // slot recycled: the memory is not ours
                owned = g_ownedRows.end();
            }
            const bool ours = owned != g_ownedRows.end();

            if (!repairable) {
                // Only ever restore a row WE changed - once repaired it has nothing left to
                // offer, and leaving it clickable would just earn a refusal.
                if (ours) {
                    SafeWriteFloat(reinterpret_cast<void*>(rowAddr + kEntryMarker),
                                   owned->second.marker);
                    row.SetMember("enabled", RE::GFxValue(false));
                    row.SetMember("ptRepairable", RE::GFxValue(false));
                    g_ownedRows.erase(owned);
                    ++enabled;
                }
                continue;
            }

            // Clear the ENGINE's marker, not merely the Flash flag. That flag is
            // regenerated from native data on every list rebuild, so writing it was undone
            // within a frame no matter how often it was rewritten - the row stayed grey
            // while every write and readback reported success. Across a full bench the
            // engine's verdict matched (materials present AND this marker clear) exactly,
            // on enabled and disabled rows alike, so this is the value it actually reads.
            float marker = 0.0f;
            if (!SafeRead(reinterpret_cast<const void*>(rowAddr + kEntryMarker), &marker,
                          sizeof(marker)))
                continue;
            if (marker != 0.0f) {
                g_ownedRows.insert_or_assign(rowAddr, OwnedRow{ marker, entryPtr });
                SafeWriteFloat(reinterpret_cast<void*>(rowAddr + kEntryMarker), 0.0f);
            }

            // The Flash flag is still set, so the row is usable on the frames before the
            // menu's next rebuild regenerates it from the marker just cleared.
            RE::GFxValue flag;
            const bool live = row.GetMember("enabled", &flag) && flag.IsBool() && flag.GetBool();
            if (live && marker == 0.0f) continue;  // settled; nothing left to write

            row.SetMember("enabled", RE::GFxValue(true));
            row.SetMember("ptRepairable", RE::GFxValue(true));
            ++enabled;

            logger::debug("[repair] row {} '{}' re-enabled: at ceiling (level {}) and worn "
                          "({} of {})",
                          i, state.form ? state.form->GetName() : "?", state.level, state.units,
                          Units::TopOfBand(state.level));
        }

        if (enabled > 0) {
            // Only ask for a redraw once the list is actually accepting one. While it is
            // suspended the request is merely queued, and the rebuild that follows re-pushes
            // rows from native and reverts the flag - so an InvalidateData at that moment
            // reported success and changed nothing on screen. The retry pass keeps writing
            // the flag until a pass lands after the menu has settled.
            RE::GFxValue suspended;
            const bool busy = a_this->itemList.GetMember("_bSuspended", &suspended) &&
                              suspended.IsBool() && suspended.GetBool();

            bool rebuilt = false, redrew = false;
            if (!busy) {
                g_inListUpdate = true;
                rebuilt = a_this->itemList.Invoke("InvalidateData", nullptr, nullptr, 0);
                redrew = rebuilt ? true
                                 : a_this->itemList.Invoke("UpdateList", nullptr, nullptr, 0);
                g_inListUpdate = false;
            }
            logger::info("[repair] {} row(s) re-enabled at the ceiling "
                         "(suspended={} InvalidateData={} UpdateList={})",
                         enabled, busy, rebuilt, redrew);

            // The row stays visibly greyed even though `enabled` reads back true, so the
            // renderer is either not re-running or not consulting that member. Dump what
            // this list actually exposes rather than guessing at another method name.
            static bool listDumped = false;
            if (!listDumped && Config::GetSingleton()->probeRows) {
                listDumped = true;
                MemberDump lm;
                a_this->itemList.VisitMembers(&lm);
                logger::info("[repair] itemList members: {}", lm.out);
            }

            // Did the write survive the re-render? If the row reads back disabled, the
            // greying is not driven by this member and the search has to continue - a
            // question only the game can answer, so it is asked here rather than assumed.
            if (Config::GetSingleton()->probeRows) {
                for (std::uint32_t i = 0; i < n; ++i) {
                    RE::GFxValue row, flag, stamp;
                    if (!rows.GetElement(i, &row) || !row.IsObject()) continue;
                    if (!row.GetMember("ptRepairable", &stamp) || !stamp.IsBool() ||
                        !stamp.GetBool())
                        continue;
                    const bool now =
                        row.GetMember("enabled", &flag) && flag.IsBool() && flag.GetBool();
                    logger::info("[repair] readback: row {} enabled={} after UpdateList", i, now);
                }
            }
        }
    }

    // ---- read-only row diagnostics -----------------------------------------
    // Goal: find what the crafting list keys on when it greys a row out, so an
    // item sitting AT its perk ceiling can still be selected for a REPAIR.
    // Writes nothing. Row layout and the itemList -> _entryList path are the
    // ones proven in Sockets of Skyrim's CraftGuard.
    bool g_probeDone = false;

    void ProbeRows(SmithingMenu* a_this) {
        if (g_probeDone || !Config::GetSingleton()->probeRows || !a_this) return;
        if (!a_this->itemList.IsObject()) return;

        RE::GFxValue rows;
        bool got = a_this->itemList.GetMember("_entryList", &rows) && rows.IsArray();
        if (!got) got = a_this->itemList.GetMember("entryList", &rows) && rows.IsArray();
        if (!got) {
            logger::info("[rows] itemList has neither _entryList nor entryList");
            g_probeDone = true;
            return;
        }
        g_probeDone = true;

        const auto self = reinterpret_cast<std::uintptr_t>(a_this);
        std::uintptr_t recipes = 0;
        std::uint32_t  count = 0;
        SafeRead(reinterpret_cast<const void*>(self + kOffRecipes), &recipes, sizeof(recipes));
        SafeRead(reinterpret_cast<const void*>(self + kOffRecipeLen), &count, sizeof(count));
        SyncCeilingCache(recipes, count);

        const auto n = (std::min)(static_cast<std::uint32_t>(rows.GetArraySize()), count);
        logger::info("[rows] {} row(s), {} recipe(s) - dumping {}", rows.GetArraySize(), count, n);

        for (std::uint32_t i = 0; i < n && i < 14; ++i) {
            RE::GFxValue row;
            if (!rows.GetElement(i, &row) || !row.IsObject()) continue;

            const auto rowAddr = recipes + static_cast<std::uintptr_t>(i) * kEntrySize;
            float cur = 0.0f, prev = 0.0f;
            SafeRead(reinterpret_cast<const void*>(rowAddr + kEntryCurrent), &cur, sizeof(float));
            SafeRead(reinterpret_cast<const void*>(rowAddr + kEntryPreview), &prev, sizeof(float));

            // The menu's own float floors at 1.0000, so it cannot see durability wear on an
            // untempered item. Ask the inventory for the truth, as the clamp does.
            const auto form = RowForm(rowAddr);
            const int  menuU = Units::FromHealth(cur);
            const int  menuLvl = Units::LevelFromUnits(menuU);
            const int  realU = form ? TemperGate::LiveUnitsFor(form, menuLvl) : -1;
            const int  curU = realU > 0 ? realU : menuU;
            const int  lvl = Units::LevelFromUnits(curU);
            const bool atCeiling =
                Units::LevelFromUnits(Units::FromHealth(EngineCeiling(rowAddr, prev))) <= lvl;
            const bool worn = curU < Units::TopOfBand(lvl) - 1;

            // The native row's trailing fields. One of unk28/29/2A is very likely the
            // engine's own "this recipe can be made" flag - the thing that both greys the
            // Flash row and gates the craft. If it differs between a disabled row and an
            // enabled one, flipping it is far more robust than the Flash member alone.
            std::uint32_t u20 = 0, u24 = 0;
            std::uint8_t  u28 = 0, u29 = 0, u2A = 0;
            SafeRead(reinterpret_cast<const void*>(rowAddr + 0x20), &u20, sizeof(u20));
            SafeRead(reinterpret_cast<const void*>(rowAddr + 0x24), &u24, sizeof(u24));
            SafeRead(reinterpret_cast<const void*>(rowAddr + 0x28), &u28, sizeof(u28));
            SafeRead(reinterpret_cast<const void*>(rowAddr + 0x29), &u29, sizeof(u29));
            SafeRead(reinterpret_cast<const void*>(rowAddr + 0x2A), &u2A, sizeof(u2A));

            MemberDump md;
            row.VisitMembers(&md);
            logger::info("  [{}] '{}' menuCur={:.4f} realUnits={} prev={:.4f} lvl={} "
                         "atCeiling={} worn={} | native u20={} u24={} u28={} u29={} u2A={}",
                         i, form ? form->GetName() : "?", cur, realU, prev, lvl, atCeiling, worn,
                         u20, u24, u28, u29, u2A);
            logger::info("      {}", md.out);
        }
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

        SyncCeilingCache(recipes, count);

        const auto row = recipes + (static_cast<std::uintptr_t>(currentIndex) * kEntrySize);

        float current = 0.0f, preview = 0.0f;
        if (!SafeRead(reinterpret_cast<const void*>(row + kEntryCurrent), &current, sizeof(float)))
            return;
        if (!SafeRead(reinterpret_cast<const void*>(row + kEntryPreview), &preview, sizeof(float)))
            return;
        if (!std::isfinite(current) || !std::isfinite(preview)) return;
        if (current < 0.5f || preview < 0.5f || preview > 10.0f) return;

        // Park the engine's own projection before this function overwrites it - every
        // later read of "the ceiling" has to come from the parked copy, not the field.
        preview = EngineCeiling(row, preview);

        // Prefer the item's real ExtraHealth; the menu's float FLOORS AT 1.0000 and so is
        // blind to Equipment Durability wear on an untempered item - which made a worn +0
        // item promise a temper to +1 and then merely repair itself.
        // The menu's selected-entry pointer (+0x160) is deliberately NOT used: it is null on
        // most calls, and when populated it carries the PROJECTED temper result rather than
        // the item's condition - so it classified every item as already-at-band-top and
        // always chose TEMPER. Resolve the real health from the player's inventory instead.
        const auto rowForm = RowForm(row);
        const int  menuLevel = Units::LevelFromUnits(Units::FromHealth(current));
        int trueUnits = RowUnits(row);
        if (trueUnits <= 0 && rowForm) trueUnits = TemperGate::LiveUnitsFor(rowForm, menuLevel);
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
            // Sockets of Skyrim found the menu updates its SELECTED-ENTRY pointer during
            // the original call, so a pre-pass there reads the PREVIOUS item. This clamp
            // indexes by currentIndex instead, which may or may not share that timing -
            // log both sides once so a write is never aimed at the wrong row.
            std::uint32_t before = 0, after = 0;
            const auto self = reinterpret_cast<std::uintptr_t>(a_this);
            if (a_this) SafeRead(reinterpret_cast<const void*>(self + kOffIndices), &before,
                                 sizeof(before));

            ApplyPreviewClamp(a_this);  // must run BEFORE the card is built
            func(a_this, a_itemCard);

            if (a_this && Config::GetSingleton()->probeRows) {
                SafeRead(reinterpret_cast<const void*>(self + kOffIndices), &after, sizeof(after));
                static int n = 0;
                if (before != after && n < 8) {
                    ++n;
                    logger::info("[idx] currentIndex MOVED during the original call: {} -> {}"
                                 " (the pre-pass clamped the wrong row)", before, after);
                }
                ProbeRows(a_this);
            }

            EnableCeilingRepairs(a_this);  // after the card, so UpdateList cannot disturb it
        }

        static inline REL::Relocation<decltype(thunk)> func;
    };

    // The bench used to refuse a worn item at the perk ceiling with "you lack the required
    // skill", so the craft was intercepted at the AS2 -> engine bridge and carried out by
    // hand. That is no longer needed: clearing the engine's own marker at +0x20 makes it
    // treat the row as improvable and do the whole thing natively - its own selection, its
    // own prompt, its own sound, its own material cost.
    //
    // The hand-rolled path is gone with it. It had to reproduce every one of those by hand,
    // and its "did the engine do it?" check asked a form-wide lowest-stack lookup, so with
    // two worn copies of an item it repaired the wrong one. Nothing here is worth keeping
    // as a fallback: a dormant path with a known-bad lookup is a trap, not a safety net.
    SmithingMenu* CurrentSmithingMenu() {
        auto* ui = RE::UI::GetSingleton();
        auto  menu = ui ? ui->GetMenu<RE::CraftingMenu>() : nullptr;
        auto* sub = menu ? menu->GetCraftingSubMenu() : nullptr;
        if (!sub) return nullptr;

        static const auto vtbl = RE::VTABLE_CraftingSubMenus__SmithingMenu[0].address();
        if (*reinterpret_cast<std::uintptr_t*>(sub) != vtbl) return nullptr;
        return static_cast<SmithingMenu*>(sub);
    }

    // The menu assembles itself over several frames: rows are pushed from native, the list
    // is suspended and rebuilt, and anything written in between is discarded. A single pass
    // from the item-card hook therefore wrote into a list that then threw it away. So the
    // marker is re-applied for a short run of frames - the shape Sockets of Skyrim
    // converged on for this same menu. Pure GFx and native member writes are safe from a
    // task; the freezes it recorded came from driving the menu's native UpdateInterface,
    // which this never touches.
    void KeepRowsEnabled(int a_attempt) {
        auto* ui = RE::UI::GetSingleton();
        if (!ui || !ui->IsMenuOpen(RE::CraftingMenu::MENU_NAME)) return;

        if (auto* menu = CurrentSmithingMenu()) EnableCeilingRepairs(menu);

        if (a_attempt < 60)
            SKSE::GetTaskInterface()->AddTask([a_attempt]() { KeepRowsEnabled(a_attempt + 1); });
    }
}

void PreviewFix::ResetProbe() { g_probeDone = false; }

void PreviewFix::OnMenuOpened() {
    if (!Config::GetSingleton()->allowCeilingRepair) return;
    SKSE::GetTaskInterface()->AddTask([]() { KeepRowsEnabled(0); });
}

void PreviewFix::Install() {
    const auto cfg = Config::GetSingleton();
    if (!cfg->fixPreview && !cfg->fixConfirmWording && !cfg->allowCeilingRepair) return;

    REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_CraftingSubMenus__SmithingMenu[0] };
    SetItemCardInfoHook::func = vtbl.write_vfunc(0x07, SetItemCardInfoHook::thunk);
    logger::info("Hook installed: SmithingMenu::SetItemCardInfo (preview clamp)");

}
