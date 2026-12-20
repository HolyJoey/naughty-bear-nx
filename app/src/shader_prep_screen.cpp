// S4ep2-XBLA-nx (github.com/FurryLilManChild/S4ep2-XBLA-nx, GPL-3.0, 0.5.0; its ca03ac30 and 8aff941b): the "Preparing
// shaders" screen. The work is banjo::renut_gpu::deko3d::PrepareListedVariants (banjo_renut_deko3d.cpp, with
// s4ep2_prepare_shaders_list), run on the game's thread from Direct3D's CreateDevice hook before the game draws; while
// it runs the game has not presented. The dialog asks for no ImGui frame unless the preparation is running (WantsFrame).
// The preparation is the Switch's only (banjo_renut_deko3d.cpp is).
//
// naughty-bear-nx (2026-12-20): drawn in the felt look (blur::DrawFeltShaderPrep, game_menu.cpp), "Stitching things
// up"; the plain bar in the Classic look. shader_prep_test_s (any platform) shows the screen for that many seconds
// from the first frame with a made-up count, to look at it on the PC.
#include "shader_prep_screen.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

#include <imgui.h>

#include <rex/cvar.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>

#if defined(__SWITCH__)
#include "renut_engine/gpu/banjo_renut_deko3d.h"
#endif

REXCVAR_DEFINE_INT32(shader_prep_test_s, 0, "UI",
                     "Test: show the shader preparation's screen for this many seconds at start, with a made-up count");

namespace blur {
bool DrawFeltShaderPrep(const ImGuiIO& io, unsigned done, unsigned total);  // game_menu.cpp
}

namespace {

bool Progress(unsigned* done, unsigned* total, unsigned* compiled) {
#if defined(__SWITCH__)
  auto& p = banjo::renut_gpu::deko3d::ShaderPrep();
  if (p.active.load(std::memory_order_relaxed)) {
    *done = p.done.load(), *total = p.total.load(), *compiled = p.compiled.load();
    return true;
  }
#endif
  const int test_s = REXCVAR_GET(shader_prep_test_s);
  if (test_s <= 0)
    return false;
  const auto now = std::chrono::steady_clock::now();
  static const auto test_start = now;  // the first time asked
  const float t = std::chrono::duration<float>(now - test_start).count() / float(test_s);
  if (t >= 1.0f)
    return false;
  *total = 2140, *done = unsigned(2140.0f * t), *compiled = *done;
  return true;
}

class ShaderPrepDialog final : public rex::ui::ImGuiDialog {
 public:
  explicit ShaderPrepDialog(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {}

  bool WantsFrame() const override {
    unsigned done, total, compiled;
    return Progress(&done, &total, &compiled);
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    unsigned done, total, compiled;
    if (!Progress(&done, &total, &compiled))
      return;
    total = std::max(1u, total);
    if (blur::DrawFeltShaderPrep(io, done, total))
      return;
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 2.0f);
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(1.0f);
    if (ImGui::Begin("##shaderprep", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoInputs)) {
      ImGui::SetCursorPos(ImVec2(io.DisplaySize.x * 0.1f, io.DisplaySize.y * 0.4f));
      ImGui::BeginGroup();
      ImGui::Text("Preparing shaders: %u of %u", done, total);
      char label[64];
      std::snprintf(label, sizeof(label), "%u%%", done * 100 / total);
      ImGui::ProgressBar(float(done) / float(total), ImVec2(io.DisplaySize.x * 0.8f, 0), label);
      ImGui::TextDisabled("Compiled on this console so far: %u. Later starts skip this.", compiled);
      ImGui::EndGroup();
    }
    ImGui::End();
    ImGui::PopFont();
  }
};

}  // namespace

// naughty-bear-nx: the FPS counter (renut_engine/Fps.h) draws nothing over this screen
bool ShaderPrepShowing() {
  unsigned done, total, compiled;
  return Progress(&done, &total, &compiled);
}

void RegisterShaderPrepScreen(rex::ui::ImGuiDrawer* drawer) {
  drawer->AddDialog(new ShaderPrepDialog(drawer));
}
