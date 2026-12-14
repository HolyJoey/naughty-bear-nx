// Naughty Bear on the Switch.

#include <rex/app/title_app.h>
#include <rex/logging/log_category.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>

#include <cstdio>
#include <filesystem>
#include <utility>

#include <switch.h>

#include "generated/default/naughtybear_init.h"
#include "platform/files_nx.h"

#define FOLDER "/switch/naughty-bear-nx"

class NaughtyBearNX final : public rex::app::TitleApp {
public:
    NaughtyBearNX() : TitleApp("naughtybear", GetRecompiledModule()) {}

protected:
    // Values of the port. The settings file (naughtybear.toml) can still change them.
    rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
        static constexpr std::pair<const char*, const char*> kValues[] = {
            {"ui.driver", "nx"},
            {"hid.drivers", "nx"},
            {"apu.driver", "nx"},
            {"gpu.driver", "null"}, // until the deko3d renderer exists
            {"title.game_root", FOLDER "/game"},
        };
        for (auto [name, value] : kValues) REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, name, value));
        return TitleApp::OnConfigure(settings);
    }
};

static int Fail(const char* message, const char* details) {
    ErrorApplicationConfig config;
    errorApplicationCreate(&config, message, details);
    errorApplicationShow(&config);
    return 1;
}

static int Entry(const rex::CLIArgList& args) {
    NaughtyBearNX app;
    if (app.Init(args) && app.LaunchTitle()) {
        app.Run();
        // The game's threads can't be stopped while they run game code, so the process ends around them.
        // All that matters by then is a save in progress.
        REXLOG_INFO("Quitting");
        nxWaitForWrites();
        rex::log::Flush();
        appletUnlockExit();
        svcExitProcess();
    }
    return app.Shutdown();
}

int main(int argc, char** argv) {
    const AppletType type = appletGetAppletType();
    if (type != AppletType_Application && type != AppletType_SystemApplication)
        return Fail("Not enough memory.",
                    "Naughty Bear needs the memory of a full game. Hold R while you start any game, then open it from the "
                    "Homebrew Menu that appears.");
    std::error_code error;
    if (!std::filesystem::exists(FOLDER "/game/default.xex", error))
        return Fail("The game files are missing.",
                    "Copy the files of your own copy of Naughty Bear to " FOLDER "/game on the SD card, so that "
                    "default.xex is directly in that folder.");
    std::freopen(FOLDER "/output.log", "w", stderr); // what the runtime prints before its log file is open
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    return rex::app::detail::RunGuarded(
        [&] { return rex::app::detail::RunEntry(Entry, rex::CLIArgList::Parse(argc, argv)); });
}
