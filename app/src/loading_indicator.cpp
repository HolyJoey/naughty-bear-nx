// naughty-bear-nx (2026-12-19, the user after the first console test: "instead of long af black start screen at start
// have some type of loading indicator"): a small spinner and "Loading" in the bottom-right corner, in the game's gold,
// from the start until the game shows its first frame, and again whenever the game stops presenting for more than
// kStallMs (a load, or shaders compiling). The overlay is presented over the last frame while the game stalls
// (Video::PresentOverlayOnly), so it shows then. Not over the shader preparation's own screen, nor the game menu.
#include "loading_indicator.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

#include <imgui.h>

#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>

#if defined(__SWITCH__)
#include "renut_engine/gpu/banjo_renut_deko3d.h"
#endif

extern std::atomic<uint64_t> g_banjo_game_frames;  // katamari_keys.cpp: the game's frames (D3DDevice_Swap)
namespace blur {
extern std::atomic<bool> g_renut_game_menu_open;  // game_menu.cpp
ImFont* GameMenuFontFor(const ImGuiIO& io);       // game_menu.cpp: the menu's font, or null
}

namespace {

constexpr int64_t kStallMs = 700;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

class LoadingIndicator final : public rex::ui::ImGuiDialog {
 public:
  explicit LoadingIndicator(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {}

  bool WantsFrame() const override { return Showing(); }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (!Showing())
      return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float s = std::max(1.0f, io.DisplaySize.y / 720.0f);
    const float t = float(ImGui::GetTime());
    const float alpha = std::min(1.0f, float(NowMs() - shown_since_ms_) / 250.0f);  // a quick fade in
    const float r = 16.0f * s;
    const ImVec2 c(io.DisplaySize.x - 52.0f * s, io.DisplaySize.y - 46.0f * s);
    // Eight dots round a ring, the lit one going round, the ones behind it fading (the game's gold)
    constexpr int kDots = 8;
    const float head = std::fmod(t * 10.0f, float(kDots));
    for (int i = 0; i < kDots; ++i) {
      const float a = float(i) / kDots * 6.2831853f - 1.5707963f;
      const float behind = std::fmod(head - float(i) + kDots, float(kDots)) / kDots;  // 0: lit
      const float k = 1.0f - behind;
      const ImVec2 p(c.x + std::cos(a) * r, c.y + std::sin(a) * r);
      dl->AddCircleFilled(ImVec2(p.x + 1.5f * s, p.y + 1.5f * s), (2.2f + 1.6f * k) * s,
                          IM_COL32(0, 0, 0, int(120 * alpha * k)), 12);
      dl->AddCircleFilled(p, (2.2f + 1.6f * k) * s,
                          IM_COL32(255, int(196 + 40 * k), int(60 + 60 * k), int(255 * alpha * (0.25f + 0.75f * k))),
                          12);
    }
    const char* text = "Loading";
    const float size = 22.0f * s;
    ImFont* font = blur::GameMenuFontFor(io);
    if (!font)
      font = ImGui::GetFont();
    const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    const ImVec2 tp(c.x - r - 12.0f * s - ts.x, c.y - ts.y * 0.5f);
    dl->AddText(font, size, ImVec2(tp.x + 2.0f * s, tp.y + 2.0f * s), IM_COL32(0, 0, 0, int(170 * alpha)), text);
    dl->AddText(font, size, tp, IM_COL32(255, 226, 150, int(255 * alpha)), text);
  }

 private:
  bool Showing() const {
#if defined(__SWITCH__)
    if (banjo::renut_gpu::deko3d::ShaderPrep().active.load(std::memory_order_relaxed))
      return Hide();
#endif
    if (blur::g_renut_game_menu_open.load(std::memory_order_relaxed))
      return Hide();
    const int64_t now = NowMs();
    const uint64_t frames = g_banjo_game_frames.load(std::memory_order_relaxed);
    if (frames != last_frames_) {
      last_frames_ = frames;
      last_frame_ms_ = now;
    }
    const bool show = frames == 0 || now - last_frame_ms_ > kStallMs;
    if (!show)
      return Hide();
    if (!shown_)
      shown_since_ms_ = now;
    shown_ = true;
    return true;
  }
  bool Hide() const {
    shown_ = false;
    return false;
  }

  mutable uint64_t last_frames_ = 0;
  mutable int64_t last_frame_ms_ = 0;
  mutable bool shown_ = false;
  mutable int64_t shown_since_ms_ = 0;
};

}  // namespace

void RegisterLoadingIndicator(rex::ui::ImGuiDrawer* drawer) { drawer->AddDialog(new LoadingIndicator(drawer)); }
