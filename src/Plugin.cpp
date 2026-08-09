#include "Config.h"
#include "Hooks.h"
#include "PreviewFix.h"
#include "PTUI.h"

namespace {
    void InitLogging() {
        auto path = SKSE::log::log_directory();
        if (!path) return;
        *path /= "ProgressiveTempering.log";

        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
        auto log = std::make_shared<spdlog::logger>("global", std::move(sink));
        log->set_level(spdlog::level::info);
        // Flushing on every line is a synchronous disk write per log call. Flush only on
        // warnings and errors, plus a timer, so a crash still leaves recent lines on disk
        // without paying the cost during normal play.
        log->flush_on(spdlog::level::warn);
        spdlog::flush_every(std::chrono::seconds(2));

        spdlog::set_default_logger(std::move(log));
        spdlog::set_pattern("[%H:%M:%S.%e] [%l] %v");
    }

    void OnMessage(SKSE::MessagingInterface::Message* a_msg) {
        if (a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
            Config::GetSingleton()->ResolveForms();
            PTUI::Register();
        }
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse) {
    InitLogging();
    SKSE::Init(a_skse);

    logger::info("Progressive Tempering loading (game {})", REL::Module::get().version().string());

    Config::GetSingleton()->Load();

    Hooks::Install();
    PreviewFix::Install();

    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);

    logger::info("Loaded.");
    return true;
}
