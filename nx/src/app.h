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
            {"gpu.driver", "null"}, // until the deko3d renderer exists
            {"title.game_root", FOLDER "/game"},
            {"log.level", "debug"}, // a few hundred lines per run
        };
        for (auto [name, value] : kValues) REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, name, value));
        return TitleApp::OnConfigure(settings);
    }
};
