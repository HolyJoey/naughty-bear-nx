#pragma once
#include <rex/cvar.h>

REXCVAR_DECLARE(bool, deadpool_fps_overlay_skip_empty);  // renut_engine/FPS.cpp (deadpool-nx)
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/keybinds.h>
#include "imgui.h"
#include "renut_engine/fps_window.h"  // port 1257
#include "renut_engine/gpu/backend/lsfg_status.h"  // port 1118
#include "renut_engine/overlays/app_imgui.h"  // renut-ultimate (port 66)
#include <chrono>
#include <memory>
#include <vector>
#include <string>

REXCVAR_DECLARE(bool, banjo_show_fps);  // profiler/profiler.cpp
namespace blur {
bool DrawFeltFps(const ImGuiIO& io, float fps);  // game_menu.cpp (naughty-bear-nx): the Game style's counter
int FpsCounterCorner();                          // game_menu.cpp: 0 top right, 1 top left, 2 bottom left, 3 bottom right
bool DrawPortCredit(const ImGuiIO& io);          // game_menu.cpp (naughty-bear-nx, 2026-12-21)
}
extern "C" bool NbMainMenuShowing();  // naughtybear_live.cpp: the game's main menu is up
bool ShaderPrepShowing();  // shader_prep_screen.cpp (naughty-bear-nx): no counter over that screen

inline double cpuMS;
inline double gpuMS;
inline int flock;

class FPSCounter {
public:
    std::string name;
    void Tick() { times.Add(Now()); }  // (port 1691: see fps_window.h)
    static constexpr uint32_t AverageCount = 100;
    float AverageFps() const {
        const FrameTimes::Window w = times.LastSecond(AverageCount);
        return w.ms > 0.0 ? float(1000.0 * w.frames / w.ms) : 0.0f;
    }

private:
    static int64_t Now() {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    FrameTimes times{Now()};
};

class FPSManager {
public:
    std::vector<std::unique_ptr<FPSCounter>> counters;
    bool showFPS = true;

    FPSCounter* GetCreateCounter(const std::string& name) {
        for (auto& counter : counters) {
            if (counter->name == name) return counter.get();
        }
        auto newCounter = std::make_unique<FPSCounter>();
        newCounter->name = name;
        FPSCounter* ptr = newCounter.get();
        counters.push_back(std::move(newCounter));
        return ptr;
    }
};

class FpsOverlayDialog : public rex::ui::ImGuiDialog {
public:
    explicit FpsOverlayDialog(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {
        rex::ui::RegisterBind("bind_fps_overlay", "F1", "Toggle FPS overlay", [this] {
            if (fpsManager) fpsManager->showFPS = !fpsManager->showFPS;
            });
    }

    ~FpsOverlayDialog() {
        rex::ui::UnregisterBind("bind_fps_overlay");
    }

    FPSManager* fpsManager = nullptr;

    // blur-nx (2026-11-18, #27): only while the counter shows.
    bool WantsFrame() const override {
        // naughty-bear-nx (2026-12-19): banjo_show_fps followed while running (the game menu's FPS counter row); F1
        // still turns it on and off in between.
        const bool key = REXCVAR_GET(banjo_show_fps);
        if (fpsManager && key != last_key_) {
            last_key_ = key;
            fpsManager->showFPS = key;
        }
        return fpsManager && fpsManager->showFPS;
    }
    mutable bool last_key_ = REXCVAR_GET(banjo_show_fps);

    void OnDraw(ImGuiIO& io) override {

        //Limit draw to every 10 frames
        if(flock > 120){ flock = 0;}
        else{ flock++; }

        if (!fpsManager || !fpsManager->showFPS) return;
        if (ShaderPrepShowing()) return;
        if (!AppImGuiReady()) return;  // renut-ultimate (port 66)

        // deadpool-nx (2026-11-19, v1.0.0): no window when there is nothing to show in it (no counter yet, no host or
        // generated rate): an empty dark box in the corner otherwise.
        float hostFps = static_cast<float>(rex::cvar::Query<double>("present_host_fps"));
        float generatedFps = static_cast<float>(rex::cvar::Query<double>("present_fsr3_generated_fps"));
        if (REXCVAR_GET(deadpool_fps_overlay_skip_empty) && fpsManager->counters.empty() && hostFps <= 0.5f &&
            generatedFps <= 0.5f)
            return;

        // naughty-bear-nx (2026-12-19): the felt look's counter, the first port's (the game's rate, top right)
        {
            float fps = fpsManager->counters.empty() ? hostFps : fpsManager->counters.front()->AverageFps();
            // 2026-12-20 (the user: "with the 2x frame gen enabled the fps counter still shows 30"): the frames on screen,
            // while frame generation runs (the base's own count, port 2006: 2x or dynamic).
            if (const float shown = renut::gpu::lsfg_status::g_shown_fps.load(std::memory_order_relaxed); shown > 0.5f) fps = shown;
            if (blur::DrawFeltFps(io, fps)) return;
        }

        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDecoration;

        {  // naughty-bear-nx: in the chosen corner (fps_counter_position)
            const int corner = blur::FpsCounterCorner();
            const bool right = corner == 0 || corner == 3, bottom = corner >= 2;
            ImGui::SetNextWindowPos(ImVec2(right ? io.DisplaySize.x - 10.0f : 10.0f, bottom ? io.DisplaySize.y - 10.0f : 10.0f),
                                    ImGuiCond_Always, ImVec2(right ? 1.0f : 0.0f, bottom ? 1.0f : 0.0f));
        }
        ImGui::SetNextWindowBgAlpha(0.55f);
        ImGui::Begin("##FPSOverlay", nullptr, flags);

        // Port 1118 (evil_within-nx 1.1.0, 2026-12-26): with frame generation the "Shown" counter counts the game's own
        // frames only (30 where the screen shows 60). While frames are generated it shows the rate on screen, and the
        // real one beneath; 0 (not generating, or a build without LSFG): the counter as it was.
        const float lsfgShown = renut::gpu::lsfg_status::g_shown_fps.load(std::memory_order_relaxed);
        const float lsfgReal = renut::gpu::lsfg_status::g_real_fps.load(std::memory_order_relaxed);
        for (auto& counter : fpsManager->counters) {
            float fps = lsfgShown > 0.5f && counter->name == "Shown" ? lsfgShown : counter->AverageFps();
            ImVec4 color;
            if (fps < 30.0f) color = ImVec4(1.0f, 0.15f, 0.15f, 1.0f);
            else if (fps < 60.0f) color = ImVec4(1.0f, 0.9f, 0.0f, 1.0f);
            else if (fps <= 70.0f) color = ImVec4(0.2f, 1.0f, 0.2f, 1.0f);
            else color = ImVec4(0.2f, 0.6f, 1.0f, 1.0f);

            // Port 196 (S4ep1-nx's): "Shown" counts new images on the display; cpu and gpu only where a game hook
            // sets them.
            ImGui::TextColored(color, "%.0f FPS", fps);
            if (cpuMS > 0.0) ImGui::TextColored(color,"cpu: %.1fms", cpuMS);
            if (gpuMS > 0.0) ImGui::TextColored(color,"gpu: %.1fms", gpuMS);
        }

        if (lsfgShown > 0.5f) {
            ImGui::TextColored(ImVec4(0.45f, 0.9f, 1.0f, 1.0f), "LSFG (%.0f real)", lsfgReal);
        }

        if (hostFps > 0.5f) {
            ImGui::TextColored(ImVec4(0.65f, 0.4f, 1.0f, 1.0f), "%.0f FPS (host)", hostFps);
        }

        if (generatedFps > 0.5f) {
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.85f, 1.0f), "%.0f FPS (generated)",
                               generatedFps);
        }

        ImGui::End();
    }
};

// naughty-bear-nx (2026-12-21, the user): "Port by HolyJoey" under the logo while the game's main menu is up.
class PortCreditDialog : public rex::ui::ImGuiDialog {
public:
    explicit PortCreditDialog(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {}
    bool WantsFrame() const override { return NbMainMenuShowing(); }
    void OnDraw(ImGuiIO& io) override {
        if (!NbMainMenuShowing() || ShaderPrepShowing() || !AppImGuiReady()) return;
        blur::DrawPortCredit(io);
    }
};
