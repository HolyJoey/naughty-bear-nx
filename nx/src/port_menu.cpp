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
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <cstdio>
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
    REX_SETTING(bool, show_fps, false, "Show the FPS counter in the top corner");
    REX_SETTING(bool, hide_live, true, "Hide the game's \"Not connected to Xbox LIVE\" texts (from the next start) and answer its prompt to sign in to Xbox LIVE");
    REX_SETTING(i32, resolution_handheld, 1, "3D resolution in handheld mode: 0 full, 1 half with FSR, 2 half", rex::Range{0, 2});
    REX_SETTING(i32, resolution_docked, 1, "3D resolution when docked: 0 full, 1 half with FSR, 2 half", rex::Range{0, 2});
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

constexpr uint16_t kOpen = kPadBack;  // − on the Switch: the game has no use for the 360's Back

void Post(void (*task)()) {
    if (g_ui) g_ui->PostTask([task] { task(); });
}

void ShowFps(bool show) {
    if (show)
        Post([] { g_ui->ShowOverlay("port-fps", true); });
    else
        Post([] { g_ui->ShowOverlay("port-fps", false); });
}

// ---- The look: felt patches with stitched edges, like the game's own menus, drawn with shapes and our own fonts.
// All sizes are for a 1280x720 screen and scaled to the real one.

// Chewy (Apache-2.0) and Nunito ExtraBold Italic (OFL), latin only; their licenses are next to them in src/fonts.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
alignas(4) unsigned char kChewy[] = {
#embed "fonts/chewy.ttf"
};
alignas(4) unsigned char kNunito[] = {
#embed "fonts/nunito-extrabold-italic.ttf"
};
#pragma clang diagnostic pop

ImFont* g_title_font = nullptr;
ImFont* g_text_font = nullptr;

void LoadFonts() {
    static bool loaded = false;
    if (std::exchange(loaded, true)) return;
    ImFontConfig config;
    config.FontDataOwnedByAtlas = false;
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    g_title_font = atlas->AddFontFromMemoryTTF(kChewy, sizeof(kChewy), 0.0f, &config);
    g_text_font = atlas->AddFontFromMemoryTTF(kNunito, sizeof(kNunito), 0.0f, &config);
    if (!g_title_font || !g_text_font) REXLOG_WARN("Port menu: its fonts could not be loaded, using the plain one");
}

constexpr ImU32 Rgba(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }

struct Canvas {
    ImDrawList* list;
    ImVec2 origin;
    float scale;

    ImVec2 P(float x, float y) const { return ImVec2(origin.x + x * scale, origin.y + y * scale); }
    float S(float v) const { return v * scale; }

    void Rect(float x, float y, float w, float h, float r, ImU32 col) const {
        list->AddRectFilled(P(x, y), P(x + w, y + h), col, S(r));
    }
    void Outline(float x, float y, float w, float h, float r, ImU32 col, float thick) const {
        list->AddRect(P(x, y), P(x + w, y + h), col, S(r), 0, S(thick));
    }
    // The stitches: a dashed line along a rounded rectangle
    void Stitch(float x, float y, float w, float h, float r, ImU32 col) const {
        list->PathClear();
        list->PathRect(P(x, y), P(x + w, y + h), S(r));
        ImVector<ImVec2> path = list->_Path;
        list->PathClear();
        if (path.Size < 2) return;
        const ImVec2 start = path[0]; // a copy: push_back may move the storage it would read from
        path.push_back(start);
        const float dash = S(10), gap = S(7), thick = S(3);
        const float period = dash + gap;
        float walked = 0; // along the whole path
        for (int i = 0; i + 1 < path.Size; i++) {
            const ImVec2 a = path[i], b = path[i + 1];
            const float length = std::hypot(b.x - a.x, b.y - a.y);
            if (!(length > 0) || length > 1e5f) continue;
            // The dashes that fall on this piece of the path, cut to it
            const float from = walked, to = walked + length;
            for (float d = std::floor(from / period) * period; d < to; d += period) {
                const float s0 = std::max(d, from), s1 = std::min(d + dash, to);
                if (s1 <= s0) continue;
                const float t0 = (s0 - from) / length, t1 = (s1 - from) / length;
                list->AddLine(ImVec2(a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0),
                              ImVec2(a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1), col, thick);
            }
            walked = to;
        }
    }
    void Patch(float x, float y, float w, float h, float r, ImU32 fill, ImU32 stitch, ImU32 edge = 0) const {
        Rect(x, y + 6, w, h, r, Rgba(0, 0, 0, 46)); // its shadow
        Rect(x, y, w, h, r, fill);
        if (edge) Outline(x, y, w, h, r, edge, 3);
        Stitch(x + 9, y + 9, w - 18, h - 18, r - 8, stitch);
    }
    void Star(float cx, float cy, float size, float degrees, ImU32 col) const {
        static constexpr float kStar[10][2] = {{.50f, 0}, {.61f, .35f}, {.98f, .35f}, {.68f, .57f}, {.79f, .91f},
                                               {.50f, .70f}, {.21f, .91f}, {.32f, .57f}, {.02f, .35f}, {.39f, .35f}};
        const float a = degrees * 3.14159265f / 180, c = std::cos(a), s = std::sin(a);
        ImVec2 points[10];
        for (int i = 0; i < 10; i++) {
            const float px = (kStar[i][0] - .5f) * size, py = (kStar[i][1] - .5f) * size;
            points[i] = P(cx + px * c - py * s, cy + px * s + py * c);
        }
        list->AddConcavePolyFilled(points, 10, col);
    }
    // Sizes as a browser's font-size (the em); ImGui's size is the font's whole height, about 1.25 em for these fonts
    static constexpr float kEm = 1.25f;
    ImVec2 Measure(ImFont* font, float size, const char* text, float wrap = 0) const {
        size *= kEm;
        const ImVec2 m = (font ? font : ImGui::GetFont())->CalcTextSizeA(S(size), FLT_MAX, S(wrap), text);
        return ImVec2(m.x / scale, m.y / scale);
    }
    void Text(ImFont* font, float size, float x, float y, ImU32 col, const char* text, float wrap = 0, bool shadow = false) const {
        font = font ? font : ImGui::GetFont();
        size *= kEm;
        if (shadow) list->AddText(font, S(size), P(x, y + 2), Rgba(0, 0, 0, 60), text, nullptr, S(wrap));
        list->AddText(font, S(size), P(x, y), col, text, nullptr, S(wrap));
    }
    // Turns what was drawn since `first` (a vertex index) around a point
    void Turn(int first, float cx, float cy, float degrees) const {
        const float a = degrees * 3.14159265f / 180, c = std::cos(a), s = std::sin(a);
        const ImVec2 o = P(cx, cy);
        for (int i = first; i < list->VtxBuffer.Size; i++) {
            ImVec2& v = list->VtxBuffer[i].pos;
            const float dx = v.x - o.x, dy = v.y - o.y;
            v = ImVec2(o.x + dx * c - dy * s, o.y + dx * s + dy * c);
        }
    }
    // A button as the game shows its prompts: a coloured ball with the letter
    void Button(float cx, float cy, const char* letter, ImU32 col) const {
        list->AddCircleFilled(P(cx, cy + 2), S(15), Rgba(0, 0, 0, 60));
        list->AddCircleFilled(P(cx, cy), S(15), col);
        const ImVec2 m = Measure(g_text_font, 19, letter);
        Text(g_text_font, 19, cx - m.x / 2, cy - m.y / 2, Rgba(255, 255, 255), letter);
    }
};

// A full-screen window without anything of its own, to draw on
Canvas BeginCanvas(const char* name) {
    const ImGuiViewport* view = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(view->Pos);
    ImGui::SetNextWindowSize(view->Size);
    ImGui::Begin(name, nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
    const float scale = std::min(view->Size.x / 1280.0f, view->Size.y / 720.0f);
    const ImVec2 origin(view->Pos.x + (view->Size.x - 1280 * scale) / 2, view->Pos.y + (view->Size.y - 720 * scale) / 2);
    return Canvas{ImGui::GetWindowDrawList(), origin, scale};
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
        {HidNpadButton_Minus, kPadBack},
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

// The game shows a picture every other vblank, 30 a second, when the runtime gives it vblanks at the screen's pace
// (gpu.vsync). Without them it shows pictures as fast as it can, at most 60 a second on the Switch's screen.
bool FpsLock() {
    if (!g_settings) return true;
    auto setting = g_settings->Find("gpu.vsync");
    return !setting || (*setting)->GetText() == "true";
}

bool Rumble() {
    if (!g_settings) return true;
    auto setting = g_settings->Find("hid.vibration");
    return !setting || (*setting)->GetText() == "true";
}

bool Setting(const char* name, bool fallback) {
    if (!g_settings) return fallback;
    auto setting = g_settings->Find(name);
    return setting ? (*setting)->GetText() == "true" : fallback;
}

void SetSetting(const char* name, bool value) {
    if (g_settings) (void)g_settings->SetText(name, value ? "true" : "false");
}

// The renderer's own work (nx/renderer/xdk-d3d.md), changed while the game runs. Half size needs the fast resolves.
bool FastResolves() { return Setting("gpu.xenos.host_resolve_copy", true); }

bool Docked() {
#ifdef __SWITCH__
    return appletGetOperationMode() == AppletOperationMode_Console;
#else
    return false;
#endif
}

// The 3D resolution chosen for the mode the Switch is in: 0 full, 1 half with FSR, 2 half
int ChosenResolution() {
    return std::clamp(Docked() ? g_port.resolution_docked.Get() : g_port.resolution_handheld.Get(), 0, 2);
}

// Gives the renderer the resolution chosen for the current mode
void ApplyResolution() {
    const int value = ChosenResolution();
    SetSetting("gpu.xenos.half_size_scene", value != 0);
    SetSetting("gpu.xenos.half_size_fsr", value == 1);
}

void ChooseResolution(int value) {
    (void)(Docked() ? g_port.resolution_docked : g_port.resolution_handheld).Set(value);
    if (value != 0) SetSetting("gpu.xenos.host_resolve_copy", true);
    ApplyResolution();
}

// What the renderer does: full without the fast resolves
int Resolution() { return FastResolves() ? ChosenResolution() : 0; }

int Sharpness() {
    if (!g_settings) return 2;
    auto setting = g_settings->Find("gpu.xenos.half_size_fsr_sharpness");
    return setting ? std::clamp(std::atoi((*setting)->GetText().c_str()), 0, 3) : 2;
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

        static constexpr int kItems = 9;
        if (up) selected_ = (selected_ + kItems - 1) % kItems;
        if (down) selected_ = (selected_ + 1) % kItems;
        const bool change = pressed & (kPadB | kPadDPadLeft | kPadDPadRight);
        const bool backwards = pressed & kPadDPadLeft;
        bool close = (pressed & (kPadA | kPadStart)) || ((now & kOpen) == kOpen && (pressed & kOpen));
        if (change) {
            switch (selected_) {
            case 0:
                (void)g_port.show_fps.Set(!g_port.show_fps.Get());
                ShowFps(g_port.show_fps.Get());
                break;
            case 1:
                if (g_settings) (void)g_settings->SetText("gpu.vsync", FpsLock() ? "false" : "true");
                break;
            case 2:
                ChooseResolution((Resolution() + (backwards ? 2 : 1)) % 3);
                break;
            case 3:
                if (g_settings)
                    (void)g_settings->SetText("gpu.xenos.half_size_fsr_sharpness",
                                              std::to_string((Sharpness() + (backwards ? 3 : 1)) % 4));
                break;
            case 4:
                SetSetting("gpu.xenos.host_resolve_copy", !FastResolves());
                break;
            case 5:
                if (g_settings) (void)g_settings->SetText("hid.vibration", Rumble() ? "false" : "true");
                break;
            case 6:
                (void)g_port.nintendo_layout.Set(!g_port.nintendo_layout.Get());
                break;
            case 7:
                (void)g_port.hide_live.Set(!g_port.hide_live.Get());
                break;
            case 8:
                close = (pressed & kPadB) != 0;
                break;
            }
            changed_ |= selected_ != 8;
        }

        LoadFonts();
        DrawMenu();

        if (close) {
            if (std::exchange(changed_, false)) Save();
            g_hold = true;
            g_open = false;
            Post([] { g_ui->ShowOverlay("port", false); });
        }
        return true;
    }

    void DrawMenu() const {
        const Canvas c = BeginCanvas("##port");
        const ImGuiViewport* view = ImGui::GetMainViewport();
        c.list->AddRectFilled(view->Pos, ImVec2(view->Pos.x + view->Size.x, view->Pos.y + view->Size.y), Rgba(20, 30, 50, 115));

        // The red patch, like the game's pause menu
        c.Patch(270, 150, 740, 470, 30, Rgba(229, 88, 78), Rgba(255, 255, 255, 205));
        // Its title on a yellow patch, a little askew
        const int first = c.list->VtxBuffer.Size;
        c.Patch(300, 96, 340, 92, 28, Rgba(245, 220, 110), Rgba(255, 255, 255, 205));
        c.Text(g_title_font, 44, 334, 112, Rgba(44, 106, 160), "Port options");
        c.Turn(first, 470, 142, -2);
        c.Star(998, 156, 76, 14, Rgba(246, 196, 69));

        struct Row {
            const char* name;
            const char* value;
            ImU32 pill;
        };
        const ImU32 on = Rgba(92, 174, 60), off = Rgba(0, 0, 0, 64), text = Rgba(58, 127, 184);
        static const char* const kResolutions[] = {"Full", "Half, FSR", "Half"};
        static const char* const kSharpness[] = {"Off", "Low", "Normal", "High"};
        const Row rows[] = {
            {"FPS counter", g_port.show_fps.Get() ? "On" : "Off", g_port.show_fps.Get() ? on : off},
            {"Frame rate", FpsLock() ? "30, as on the 360" : "Up to 60", text},
            {Docked() ? "3D resolution, docked" : "3D resolution, handheld", kResolutions[Resolution()], Resolution() ? on : text},
            {"FSR sharpness", kSharpness[Sharpness()], Resolution() == 1 ? text : off},
            {"Fast resolves", FastResolves() ? "On" : "Off", FastResolves() ? on : off},
            {"Rumble", Rumble() ? "On" : "Off", Rumble() ? on : off},
            {"Buttons", g_port.nintendo_layout.Get() ? "By letter" : "By place, like the 360", text},
            {"Xbox LIVE messages", g_port.hide_live.Get() ? "Hidden" : "Shown", g_port.hide_live.Get() ? on : off},
            {"Back to the game", nullptr, 0},
        };
        static const char* const kHelp[] = {
            "Shows the frame rate in the top corner.",
            "30: as on the 360. Up to 60: as many as the Switch can make, up to 60 a second.",
            "Full: the 3D at 1280x720. Half: at 640x360, much faster, scaled up with AMD FSR 1 or plainly. The HUD stays sharp. Handheld and docked are set apart.",
            "How much FSR sharpens the half size 3D after scaling it up.",
            "Copies the game's finished pictures straight on the GPU instead of through an imitation of the 360's memory. Half size 3D needs it.",
            "Turns the controller's rumble on or off.",
            "By place: the button where the 360 had A does A. By letter: the button marked A does A.",
            "Hides \"Not connected to Xbox LIVE\" and skips the sign-in prompt: the port has no Xbox LIVE. The texts change after a restart.",
            "Closes this menu.",
        };
        for (int i = 0; i < 9; i++) {
            const float y = 194 + i * 37;
            const bool sel = i == selected_;
            if (sel) c.Rect(314, y, 652, 36, 13, Rgba(0, 0, 0, 36));
            float x = 334;
            if (sel) {
                c.Star(348, y + 17, 20, 0, Rgba(255, 224, 102));
                x += 26;
            }
            const float name_h = c.Measure(g_text_font, 24, rows[i].name).y;
            c.Text(g_text_font, 24, x, y + (36 - name_h) / 2, sel ? Rgba(255, 224, 102) : Rgba(255, 255, 255), rows[i].name, 0, true);
            if (rows[i].value) {
                const ImVec2 m = c.Measure(g_text_font, 19, rows[i].value);
                const float w = m.x + 28;
                c.Rect(948 - w, y + 4, w, 28, 14, rows[i].pill);
                c.Text(g_text_font, 19, 948 - w + 14, y + 4 + (28 - m.y) / 2, Rgba(255, 255, 255), rows[i].value);
            }
        }
        c.Text(g_text_font, 19, 334, 534, Rgba(255, 233, 227), kHelp[selected_], 612);

        // What the buttons do, as the game's prompts
        const float hint = 660; // the middle of the line
        const float hint_h = c.Measure(g_text_font, 24, "Change").y;
        const float change_w = c.Measure(g_text_font, 24, "Change").x, back_w = c.Measure(g_text_font, 24, "Back").x;
        float hx = 1000 - (change_w + 8 + 30 + 24 + back_w + 8 + 30);
        c.Text(g_text_font, 24, hx, hint - hint_h / 2, Rgba(255, 255, 255), "Change", 0, true);
        hx += change_w + 8;
        c.Button(hx + 15, hint, "A", Rgba(76, 175, 58));
        hx += 30 + 24;
        c.Text(g_text_font, 24, hx, hint - hint_h / 2, Rgba(255, 255, 255), "Back", 0, true);
        hx += back_w + 8;
        c.Button(hx + 15, hint, "B", Rgba(217, 58, 43));
        ImGui::End();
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
        LoadFonts();
        char text[16];
        std::snprintf(text, sizeof(text), "%.0f fps", fps_);
        const Canvas c = BeginCanvas("##fps");
        const float w = std::max(150.0f, c.Measure(g_title_font, 26, text).x + 60);
        c.Patch(1252 - w, 22, w, 62, 20, Rgba(185, 220, 120), Rgba(0, 0, 0, 72), Rgba(134, 181, 76));
        const ImVec2 m = c.Measure(g_title_font, 26, text);
        c.Text(g_title_font, 26, 1252 - w + (w - m.x) / 2, 22 + (62 - m.y) / 2, Rgba(44, 93, 143), text);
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
    ApplyResolution();
}

bool OnButtons(uint16_t buttons) {
    g_buttons = buttons;
    // Docking or undocking switches to the resolution chosen for that mode
    static int polls = 0;
    static bool docked = Docked();
    if (++polls >= 30) {
        polls = 0;
        if (Docked() != docked) {
            docked = !docked;
            REXLOG_INFO("Port menu: {}, 3D resolution {}", docked ? "docked" : "handheld", ChosenResolution());
            ApplyResolution();
        }
    }
    const uint16_t pressed = buttons & ~std::exchange(g_previous, buttons);
    if (!g_open && (buttons & kOpen) == kOpen && (pressed & kOpen) && g_ui) {
        g_open = true;
        REXLOG_INFO("Port menu opened");
        Post([] { g_ui->ShowOverlay("port", true); });
    }
    if (g_hold && buttons == 0) g_hold = false;
    return g_open || g_hold;
}

// ---- The Xbox LIVE messages. The game's texts are UTF-16 (big-endian) in its packages; the port has no Xbox LIVE, so
// these only tell the player what they can't change.

namespace {

struct LiveText {
    const char* text;
    std::array<uint8_t, 256> bytes; // UTF-16BE
    size_t length;
};

LiveText MakeLiveText(const char* text) {
    LiveText t{text, {}, 0};
    for (const char* c = text; *c; c++) {
        t.bytes[t.length++] = 0;
        t.bytes[t.length++] = static_cast<uint8_t>(*c);
    }
    return t;
}

const LiveText kLiveTexts[] = {
    MakeLiveText("Not connected to Xbox LIVE"),
    MakeLiveText("You must be signed in to Xbox LIVE if you want your score to be saved to the leaderboards."),
};

} // namespace

void OnUnpacked(uint8_t* data, uint32_t size, uint32_t before) {
    const uint8_t* lo = data - std::min<uint32_t>(before, 256);
    const uint8_t* hi = data + size;
    for (const LiveText& t : kLiveTexts) {
        // From a little before the piece, for a text split between two pieces
        uint8_t* from = const_cast<uint8_t*>(lo);
        while (true) {
            uint8_t* found = std::search(from, data + size, t.bytes.data(), t.bytes.data() + t.length);
            if (found == data + size) break;
            if (!g_port.hide_live.Get()) return;
            for (size_t i = 0; i < t.length; i += 2) { // spaces: every length and place in the table stays the same
                found[i] = 0;
                found[i + 1] = ' ';
            }
            REXLOG_INFO("Port: hid \"{}\"", t.text);
            from = found + t.length;
        }
    }
}

// The key of the prompt "You must be signed in to Xbox LIVE if you want your score to be saved to the leaderboards.", shown
// before each episode to a player signed in on the console only. It has one answer, OK.
constexpr char kLivePrompt[] = "$$sharedmenu_trc_leaderboards_disclaimer";
std::atomic<uint64_t> g_live_prompt_at{0}; // when it came up (Now), until it is answered

void OnTextKey(const uint8_t* text) {
    if (text[0] != 0 || text[1] != '$' || !g_port.hide_live.Get()) return;
    for (size_t i = 0; i < sizeof kLivePrompt; i++) // the terminating zero too
        if (text[2 * i] != 0 || text[2 * i + 1] != static_cast<uint8_t>(kLivePrompt[i])) return;
    g_live_prompt_at = Now();
    REXLOG_INFO("Port: answering the Xbox LIVE prompt");
}

void OnPromptClosed() {
    g_live_prompt_at = 0;
}

uint16_t AnswerPrompt() {
    // Pressed and let go in turn, a tenth of a second each (the game reads the pad many times a frame), until the game
    // takes the prompt away; at most 3 seconds, for a prompt that somehow stays.
    const uint64_t now = Now(), seen = g_live_prompt_at.load();
    if (g_open || !seen || now - seen > 3'000'000'000) return 0;
    return (now / 100'000'000) % 2 ? kPadA : 0;
}

bool NintendoLayout() {
    return g_port.nintendo_layout.Get();
}

} // namespace nx::menu

extern "C" bool nxMenuFilter(uint16_t buttons) {
    return nx::menu::OnButtons(buttons);
}

extern "C" uint16_t nxAnswerPrompt() {
    return nx::menu::AnswerPrompt();
}

extern "C" void nxOnUnpacked(uint8_t* data, uint32_t size, uint32_t before) {
    nx::menu::OnUnpacked(data, size, before);
}

extern "C" void nxOnTextKey(const uint8_t* text) {
    nx::menu::OnTextKey(text);
}

extern "C" void nxOnPromptClosed() {
    nx::menu::OnPromptClosed();
}
