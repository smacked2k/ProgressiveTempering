#include "Hooks.h"

#include "PreviewFix.h"
#include "TemperGate.h"

namespace {
    // Primary mechanism: the engine's native ItemCrafted event source. Verified in game
    // on 1.6.1170: it fires on temper with the new health already written, which is all
    // OnTempered needs. No trampoline, no Address Library offsets, version-independent.
    // (The PO3-derived temper call site RELOCATION_ID(50476, 51369)+0x227 never fired on
    // this runtime - tempering routes through the smithing site instead - so call-site
    // hooking was abandoned entirely.)
    class CraftedWatch : public RE::BSTEventSink<RE::ItemCrafted::Event> {
    public:
        static CraftedWatch* GetSingleton() {
            static CraftedWatch singleton;
            return &singleton;
        }

        RE::BSEventNotifyControl ProcessEvent(const RE::ItemCrafted::Event* a_event,
                                              RE::BSTEventSource<RE::ItemCrafted::Event>*) override {
            if (a_event) {
                logger::info("[sink:ItemCrafted] fired. form={} '{}' unk08={} unk09={} unk0A={}",
                             a_event->item ? fmt::format("{:08X}", a_event->item->GetFormID()) : "null",
                             a_event->item ? a_event->item->GetName() : "",
                             a_event->unk08, a_event->unk09, a_event->unk0A);
                TemperGate::OnTempered(a_event->item);
            }
            return RE::BSEventNotifyControl::kContinue;
        }

    private:
        CraftedWatch() = default;
    };

    class MenuWatch : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    public:
        static MenuWatch* GetSingleton() {
            static MenuWatch singleton;
            return &singleton;
        }

        RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event,
                                              RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
            if (a_event && a_event->menuName == RE::CraftingMenu::MENU_NAME) {
                if (a_event->opening) {
                    TemperGate::SnapshotInventory();
                    PreviewFix::ResetProbe();
                    PreviewFix::OnMenuOpened();
                }
                else {
                    TemperGate::ClearSnapshot();
                }
            }
            return RE::BSEventNotifyControl::kContinue;
        }

    private:
        MenuWatch() = default;
    };
}

void Hooks::Install() {
    if (const auto source = RE::ItemCrafted::GetEventSource()) {
        source->AddEventSink(CraftedWatch::GetSingleton());
        logger::info("Sink installed: ItemCrafted");
    } else {
        logger::error("ItemCrafted event source unavailable.");
    }

    if (const auto ui = RE::UI::GetSingleton()) {
        ui->AddEventSink<RE::MenuOpenCloseEvent>(MenuWatch::GetSingleton());
        logger::info("Sink installed: menu open/close");
    } else {
        logger::error("RE::UI unavailable - crafting menu snapshots will not run.");
    }
}
