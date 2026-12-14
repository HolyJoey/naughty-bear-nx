#pragma once

#include <rex/app/title_app.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>

#include <utility>

#include "generated/default/naughtybear_init.h"

#define FOLDER "/switch/naughty-bear"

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
            {"gpu.driver", "vulkan"}, // over dkvk
            // Memory the game changes gets noticed (memory_nx.cpp). This would send all of it again for each frame.
            {"gpu.xenos.clear_memory_page_state", "false"},
            {"title.game_root", FOLDER "/game"},
            {"log.level", "debug"}, // a few hundred lines per run
        };
        for (auto [name, value] : kValues) REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, name, value));
        return TitleApp::OnConfigure(settings);
    }
};
