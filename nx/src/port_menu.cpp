// The port's own menu, drawn by the runtime's ImGui over the game. See port_menu.h.

#include "src/port_menu.h"

#include <rex/hid/pad.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>
#include <rex/ui/dialog.h>
#include <rex/ui/ui_system.h>

#include <imgui.h>

#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include "platform/stats_nx.h"

namespace nx::menu {

using namespace rex::hid;

namespace {

class PortSettings final : public rex::SettingOwner {
public:
    PortSettings() : SettingOwner("port") {}
    REX_SETTING(bool, show_fps, false, "Show the frame rate in a corner");
    REX_SETTING(bool, nintendo_layout, false,
                "A and B by their letters. Off: by their places, the bottom button being the 360's A");
};

PortSettings g_port;
rex::SettingsRegistry* g_settings = nullptr;
rex::ui::IUISystem* g_ui = nullptr;
std::atomic<bool> g_open{false};
std::atomic<bool> g_hold{false}; // after closing, the game gets nothing until every button is let go
std::atomic<uint16_t> g_buttons{0};
uint16_t g_previous = 0; // of OnButtons

constexpr uint16_t kOpen = kPadLeftThumb | kPadRightThumb;

void Post(void (*task)()) {
    if (g_ui) g_ui->PostTask([task] { task(); });
}

void ShowFps(bool show) {
    if (show)
        Post([] { g_ui->ShowOverlay("port-fps", true); });
    else
        Post([] { g_ui->ShowOverlay("port-fps", false); });
}

// The buttons, read on the UI thread. On the Switch straight from the controller, as the game may not ask for them while
// the menu is open.
uint16_t ReadButtons() {
#ifdef __SWITCH__
    static ::PadState pad;
    static bool ready = false;
    if (!ready) {
        padInitializeDefault(&pad);
        ready = true;
    }
    padUpdate(&pad);
    const u64 held = padGetButtons(&pad);
    static constexpr std::pair<u64, uint16_t> kButtons[] = {
        {HidNpadButton_B, kPadA},
        {HidNpadButton_A, kPadB},
        {HidNpadButton_Plus, kPadStart},
        {HidNpadButton_StickL, kPadLeftThumb},
        {HidNpadButton_StickR, kPadRightThumb},
        {HidNpadButton_Up | HidNpadButton_StickLUp, kPadDPadUp},
        {HidNpadButton_Down | HidNpadButton_StickLDown, kPadDPadDown},
        {HidNpadButton_Left | HidNpadButton_StickLLeft, kPadDPadLeft},
        {HidNpadButton_Right | HidNpadButton_StickLRight, kPadDPadRight},
    };
    uint16_t buttons = 0;
    for (auto [from, to] : kButtons)
        if (held & from) buttons |= to;
    return buttons;
#else
    return g_buttons.load();
#endif
}

void Save() {
    if (!g_settings) return;
    const auto file = REX_PATHS().config_file.Get();
    if (auto saved = g_settings->Save(file); !saved)
        REXLOG_WARN("Port menu: the settings could not be saved in {}: {}", file.string(), saved.error().message);
    else
        REXLOG_INFO("Port menu: settings saved in {}", file.string());
}

bool Rumble() {
    if (!g_settings) return true;
    auto setting = g_settings->Find("hid.vibration");
    return !setting || (*setting)->GetText() == "true";
}

class Menu final : public rex::ui::DialogBase {
public:
    bool Draw(ImGuiIO&) override {
        const uint16_t now = ReadButtons();
        const uint16_t pressed = now & ~previous_;
        previous_ = now;
        // Held directions repeat
        const auto tick = std::chrono::steady_clock::now();
        const uint16_t dirs = now & (kPadDPadUp | kPadDPadDown);
        bool up = pressed & kPadDPadUp, down = pressed & kPadDPadDown;
        if (dirs && dirs == held_dirs_ && tick - repeat_at_ > std::chrono::milliseconds(150)) {
            up = dirs & kPadDPadUp;
            down = dirs & kPadDPadDown;
            repeat_at_ = tick;
        } else if (dirs != held_dirs_) {
            held_dirs_ = dirs;
            repeat_at_ = tick + std::chrono::milliseconds(250);
        }

        static constexpr int kItems = 4;
        if (up) selected_ = (selected_ + kItems - 1) % kItems;
        if (down) selected_ = (selected_ + 1) % kItems;
        const bool change = pressed & (kPadB | kPadDPadLeft | kPadDPadRight);
        bool close = (pressed & (kPadA | kPadStart)) || ((now & kOpen) == kOpen && (pressed & kOpen));
        if (change) {
            switch (selected_) {
            case 0:
                (void)g_port.show_fps.Set(!g_port.show_fps.Get());
                ShowFps(g_port.show_fps.Get());
                break;
            case 1:
                if (g_settings) (void)g_settings->SetText("hid.vibration", Rumble() ? "false" : "true");
                break;
            case 2:
                (void)g_port.nintendo_layout.Set(!g_port.nintendo_layout.Get());
                break;
            case 3:
                close = (pressed & kPadB) != 0;
                break;
            }
            changed_ |= selected_ != 3;
        }

        const ImGuiViewport* view = ImGui::GetMainViewport();
        const float scale = view->Size.y / 720.0f;
        ImGui::SetNextWindowPos(ImVec2(view->Pos.x + view->Size.x / 2, view->Pos.y + view->Size.y / 2), ImGuiCond_Always,
                                ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(620 * scale, 0));
        ImGui::SetNextWindowBgAlpha(0.92f);
        ImGui::Begin("Naughty Bear port", nullptr,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
        ImGui::SetWindowFontScale(scale * 1.6f);
        const std::string lines[kItems] = {
            std::string("Frame rate counter: ") + (g_port.show_fps.Get() ? "On" : "Off"),
            std::string("Rumble: ") + (Rumble() ? "On" : "Off"),
            std::string("Buttons: ") + (g_port.nintendo_layout.Get() ? "by letter (A is A)" : "by place (like the 360)"),
            "Back to the game",
        };
        for (int i = 0; i < kItems; i++) ImGui::Selectable(lines[i].c_str(), i == selected_);
        ImGui::Separator();
        ImGui::SetWindowFontScale(scale * 1.2f);
        ImGui::TextDisabled("A: change   B: back   both sticks: open and close");
        ImGui::End();

        if (close) {
            if (std::exchange(changed_, false)) Save();
            g_hold = true;
            g_open = false;
            Post([] { g_ui->ShowOverlay("port", false); });
        }
        return true;
    }

    // The game's input is held back where it comes in (OnButtons), not by the runtime: closing a menu that blocks input
    // the runtime's way hangs the PC build's controller driver while the game rumbles.
    bool WantsExclusiveInput() const override { return false; }
    void OnShow() override {
        previous_ = ReadButtons();
        held_dirs_ = 0;
        g_open = true;
    }

private:
    int selected_ = 0;
    uint16_t previous_ = 0;
    uint16_t held_dirs_ = 0;
    std::chrono::steady_clock::time_point repeat_at_{};
    bool changed_ = false;
};

class Fps final : public rex::ui::DialogBase {
public:
    bool Draw(ImGuiIO&) override {
        const uint64_t now = Now(), frames = g_stats.frames.load();
        if (now - since_ >= 500'000'000) {
            fps_ = since_ ? static_cast<double>(frames - frames_) * 1e9 / static_cast<double>(now - since_) : 0;
            since_ = now;
            frames_ = frames;
        }
        const ImGuiViewport* view = ImGui::GetMainViewport();
        const float scale = view->Size.y / 720.0f;
        ImGui::SetNextWindowPos(ImVec2(view->Pos.x + 8 * scale, view->Pos.y + 8 * scale));
        ImGui::SetNextWindowBgAlpha(0.5f);
        ImGui::Begin("##fps", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::SetWindowFontScale(scale * 1.4f);
        ImGui::Text("%.0f fps", fps_);
        ImGui::End();
        return true;
    }

private:
    uint64_t since_ = 0, frames_ = 0;
    double fps_ = 0;
};

} // namespace

void Register(rex::SettingsRegistry& settings) {
    g_settings = &settings;
    if (auto registered = settings.Register(g_port); !registered)
        REXLOG_WARN("Port menu: its settings could not be added: {}", registered.error().message);
}

void Install(rex::ui::IUISystem& ui) {
    g_ui = &ui;
    static constexpr rex::ui::OverlayConfig kOverlays[] = {
        {"port", {}, [](rex::ui::IUISystem&) -> std::unique_ptr<rex::ui::IDialog> { return std::make_unique<Menu>(); }},
        {"port-fps", {}, [](rex::ui::IUISystem&) -> std::unique_ptr<rex::ui::IDialog> { return std::make_unique<Fps>(); }},
    };
    if (auto added = ui.AddOverlays(kOverlays); !added) {
        REXLOG_WARN("Port menu: not available: {}", added.error().message);
        g_ui = nullptr;
        return;
    }
    if (g_port.show_fps.Get()) ShowFps(true);
}

bool OnButtons(uint16_t buttons) {
    g_buttons = buttons;
    const uint16_t pressed = buttons & ~std::exchange(g_previous, buttons);
    if (!g_open && (buttons & kOpen) == kOpen && (pressed & kOpen) && g_ui) {
        g_open = true;
        REXLOG_INFO("Port menu opened");
        Post([] { g_ui->ShowOverlay("port", true); });
    }
    if (g_hold && buttons == 0) g_hold = false;
    return g_open || g_hold;
}

bool NintendoLayout() {
    return g_port.nintendo_layout.Get();
}

} // namespace nx::menu

extern "C" bool nxMenuFilter(uint16_t buttons) {
    return nx::menu::OnButtons(buttons);
}
