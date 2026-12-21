// blur-nx (2026-11-18): the game menu (game_menu.h).
#include "game_menu.h"

#include <algorithm>
#include <atomic>  // pgr4-nx (2026-12-11): g_renut_game_menu_open
#include <cfloat>
#include <cmath>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <system_error>

#include <imgui.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/runtime.h>
#include <rex/string.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/overlay/achievement_icon_cache.h>

#include "game_menu_fonts.h"
#include "renut_engine/gpu/banjo_renut_tuning.h"  // port 540: MsaaPerMode / SmaaPerMode
#include "game_menu_text.h"  // blur-nx (2026-11-18): the menu's text in the Xbox 360's twelve languages
#if BANJO_RENUT_RENDERER
namespace renut::gpu {
std::string OverlayDiag();  // port 436 (Theft4-NX's U21): overlay/overlay_drawer.cpp, the presents that drew the menus
}  // namespace renut::gpu
#endif

#include <rex/system/flags.h>              // rex::system::EffectiveLanguage
#include <rex/system/util/xdbf_utils.h>    // the game's own languages (its XDBF)  // blur-nx (2026-11-18): Dear ImGui's misc/fonts, embedded by CMake (app/CMakeLists.txt)

#if REX_PLATFORM_SWITCH
#include <rex/input/switch/switch_input_driver.h>  // rex::input::nx::RebuildButtonMaps

// libnx's shared font service (switch.h is not included: its types clash with the SDK's). pl.h's PlFontData.
extern "C" {
struct BlurPlFontData {
  uint32_t type, offset, size;
  void* address;
};
uint32_t plInitialize(int service_type);
uint32_t plGetSharedFontByType(BlurPlFontData* font, int shared_font_type);
int RexSwitchApplyFourCoreMode(int on);  // threading_switch.cpp: the forwarder's NPDM written or removed
}
#endif

// blur-nx (2026-11-18): the menu's colour and font, both at once (the font: the atlas made again between frames).
REXCVAR_DEFINE_STRING(menu_color, "Green", "UI",
                      "The game menu's colour: Green, Yellow, Red, Blue, Purple, Pink, Orange, White or Rainbow");
// Port 700 (Street12-NX v0.91.0, 2026-11-28, GPL-3.0): the console's shared fonts can be left alone. An emulator without the
// system archives (Ryujinx with keys and no firmware) throws at the first pl request and the run ends; with this off the menu
// uses its own font only (System falls back to Roboto, no merged glyphs). On: as before.
REXCVAR_DEFINE_BOOL(menu_shared_fonts, true, "UI",
                    "The game menu takes the console's shared fonts (System, and the CJK / Cyrillic glyphs merged into "
                    "the others). false: its own fonts only (an emulator without the system archives)");
REXCVAR_DEFINE_STRING(menu_font, "System", "UI",
                      "The game menu's font: System (the console's own), Pixel (the debug overlay's ProggyTiny), "
                      "Roboto, Karla or Cousine. The menu changes it at once (the ImGui drawer's RequestFontRebuild)");
// Port 180 (the user, 2026-11-18: the black background's opacity as an option, in the toml and in the menu under the
// font and the colour): the window's black, read at every frame.
// naughty-bear-nx (2026-12-19): test automation (PC screenshots, where no key reaches a minimized window): this many
// seconds after start the menu opens on its Frame rate row, and that row goes one value on each second after.
REXCVAR_DEFINE_INT32(game_menu_test_s, 0, "UI",
                     "Test automation: the game menu opens by itself this many seconds after start, on the Frame rate "
                     "row, which then changes once a second; 0: never (the default)");
REXCVAR_DEFINE_INT32(game_menu_test_tab, -1, "UI",
                     "Test automation: with game_menu_test_s, the tab shown every 4 seconds goes 0 Game, 1 Graphics, 2 "
                     "Controls, 3 Achievements from this one in turn (-1: stays on Game and changes the Frame rate)");
// naughty-bear-nx (2026-12-19, the user: "the port settings menu on ultimate to have look of our customized port settings
// on main"): Felt, its first port's menu: a red felt patch with white stitches, the title on a yellow patch, a star by
// the chosen row, the values on pills between gold arrows, the buttons as the game's prompts, the game's fonts.
// Classic: the base's green and black window (menu_color, menu_font and menu_background_opacity apply to it only).
REXCVAR_DEFINE_STRING(menu_style, "Felt", "UI", "The game menu's look: Felt (Naughty Bear's) or Classic");
// naughty-bear-nx (2026-12-19, the user: "add toggle for fps counter style ... basic and game as options ... a thing that
// allows user to cycle positions"): the FPS counter's look and corner, both live.
REXCVAR_DEFINE_STRING(fps_counter_style, "Game", "UI",
                      "The FPS counter's look: Game (the first port's felt patch) or Basic (the base's box with the CPU "
                      "and GPU times)");
REXCVAR_DEFINE_STRING(fps_counter_position, "TopRight", "UI",
                      "The FPS counter's corner: TopRight, TopLeft, BottomLeft or BottomRight");
REXCVAR_DEFINE_INT32(menu_background_opacity, 80, "UI",
                     "The game menu's black background, in percent opaque: 0 (the game shows through) to 100; 80 by "
                     "default (the user's choice; the menu's first look was 97). The menu changes it at once");

// blur_keys.cpp: the frame cap from the next frame, and the one in force.
void BlurSetFrameCapLive(int fps);
int BlurFrameCapNow();

namespace blur {

// banjo-nx (2026-11-19): a game's own Settings rows (game_menu.h, SetGameMenuRows).
static GameMenuRowsHook g_game_rows = nullptr;
void SetGameMenuRows(GameMenuRowsHook hook) { g_game_rows = hook; }

namespace {

// ---- Fonts ----------------------------------------------------------------------------------------------------------

ImFont* g_font_small = nullptr;       // for a 720-line display
ImFont* g_font_large = nullptr;       // for a 1080-line one
ImFont* g_font_small_text = nullptr;  // their smaller text (help, descriptions, the footer): baked at its own size, as
ImFont* g_font_large_text = nullptr;  // the Switch's drawer has a fixed atlas (another size would be scaled, blurred)

// Only a font of this context's atlas (the PC draws the app's dialogs with Renut's own ImGui context).
ImFont* InAtlas(const ImGuiIO& io, ImFont* font) {
  return font && io.Fonts && io.Fonts->Fonts.contains(font) ? font : nullptr;
}
ImFont* MenuFont(const ImGuiIO& io) { return InAtlas(io, io.DisplaySize.y > 900.0f ? g_font_large : g_font_small); }
// The sizes the fonts are drawn at (the bakes' own, but for Japanese and Chinese, baked at the 720-line sizes only).
float g_size_main[2] = {22.0f, 33.0f};
float g_size_text[2] = {18.0f, 27.0f};
bool g_cjk_sizes_once = false;
bool g_felt_sizes = false;  // naughty-bear-nx: Felt's text follows its 1280x720 canvas (exact on the Switch's 720 and 1080)
float FeltScale(const ImGuiIO& io) { return std::min(io.DisplaySize.x / 1280.0f, io.DisplaySize.y / 720.0f); }
float MenuFontSize(const ImGuiIO& io) {
  return g_felt_sizes ? 27.0f * FeltScale(io) : g_size_main[io.DisplaySize.y > 900.0f ? 1 : 0];
}

// The smaller text's font and size this frame (OnDraw sets them): its own font, else the current one at 0.8.
ImFont* g_text_font = nullptr;
float g_text_size = 0.0f;
void PickTextFont(const ImGuiIO& io) {
  ImFont* own = InAtlas(io, io.DisplaySize.y > 900.0f ? g_font_large_text : g_font_small_text);
  g_text_font = own ? own : ImGui::GetFont();
  g_text_size = own ? g_size_text[io.DisplaySize.y > 900.0f ? 1 : 0] : ImGui::GetFontSize() * 0.8f;
  if (own && g_felt_sizes)
    g_text_size = 21.0f * FeltScale(io);
}
ImVec2 TextSize(const char* text, float wrap = 0.0f) {
  return g_text_font->CalcTextSizeA(g_text_size, FLT_MAX, wrap, text);
}

// ---- The menu's language ----

int g_lang = 0;  // kMenuTextTable's row in use

const char* Tr(int id) {
  const char* s = kMenuTextTable[g_lang][id];
  return s ? s : kMenuTextTable[0][id];
}
std::string TrS(int id, const char* a) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a);
  return b;
}
std::string TrD(int id, int a) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a);
  return b;
}
std::string TrSD(int id, const char* a, int d) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a, d);
  return b;
}
std::string TrDD(int id, int a, int d) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a, d);
  return b;
}

// XLanguage (1 English ... 12 Russian) to the table's row.
int RowOfXLanguage(uint32_t x) {
  static const int kRows[] = {0, 0, 8, 2, 1, 4, 3, 9, 11, 7, 10, 5, 6};
  return x < std::size(kRows) ? kRows[x] : 0;
}

// The Switch button names the file writes, as the menu shows them.
std::string ButtonName(const std::string& raw) {
  if (raw == "PLUS") return "+";
  if (raw == "MINUS") return "-";
  if (raw == "LSTICK") return Tr(C_LSTICK);
  if (raw == "RSTICK") return Tr(C_RSTICK);
  if (raw == "UP") return Tr(C_DPAD_UP);
  if (raw == "DOWN") return Tr(C_DPAD_DOWN);
  if (raw == "LEFT") return Tr(C_DPAD_LEFT);
  if (raw == "RIGHT") return Tr(C_DPAD_RIGHT);
  if (raw == "NONE") return Tr(C_NONE);
  return raw;
}

// ---- Colours: green and black ---------------------------------------------------------------------------------------

const ImVec4 kBlack(0.012f, 0.020f, 0.014f, 0.97f);
ImVec4 kText(0.880f, 1.000f, 0.900f, 1.00f);  // naughty-bear-nx: set by SetTheme (Felt changes them)
ImVec4 kTextDim(0.500f, 0.660f, 0.540f, 1.00f);
const ImVec4 kWarn(1.000f, 0.720f, 0.180f, 1.00f);  // the four-core option's warning, and its Off

// blur-nx (2026-11-18, the user: "add a colour change option for the menu UI yellow, red, green, blue, purple, pink,
// orange, white, and rainbow ... the current green should be default"): menu_color. The accent and its shades, set at
// every frame (Rainbow turns through the hues every 12 s); Green is the first menu's colours exactly.
ImVec4 kAccent(0.200f, 0.930f, 0.420f, 1.00f);
ImVec4 kAccentDim(0.090f, 0.420f, 0.190f, 1.00f);
ImVec4 kAccentDark(0.050f, 0.230f, 0.105f, 1.00f);
ImVec4 kPanel(0.030f, 0.060f, 0.038f, 1.00f);
ImVec4 kPending(0.780f, 0.960f, 0.350f, 1.00f);  // a * setting's value for the next start
bool g_rainbow = false;
float g_rainbow_hue = 0.0f;
bool g_felt = false;  // naughty-bear-nx: menu_style = Felt (read when the fonts are made, at start)

ImVec4 Hue(float h, float s = 0.72f, float v = 0.97f) {
  ImVec4 c(0, 0, 0, 1);
  ImGui::ColorConvertHSVtoRGB(h - std::floor(h), s, v, c.x, c.y, c.z);
  return c;
}

void SetTheme(const std::string& name, double time) {
  struct Named {
    const char* name;
    float r, g, b;
  };
  static const Named kNamed[] = {
      {"Yellow", 0.98f, 0.86f, 0.20f}, {"Red", 0.96f, 0.27f, 0.25f},    {"Blue", 0.27f, 0.56f, 1.00f},
      {"Purple", 0.67f, 0.42f, 1.00f}, {"Pink", 1.00f, 0.44f, 0.76f},   {"Orange", 1.00f, 0.58f, 0.17f},
      {"White", 0.93f, 0.93f, 0.93f},
  };
  if (g_felt) {  // naughty-bear-nx: the felt patch's colours (the rows' band and the panels see-through dark)
    g_rainbow = false;
    kAccent = ImVec4(1.000f, 0.878f, 0.400f, 1.00f);     // the game's gold
    kAccentDim = ImVec4(1.000f, 1.000f, 1.000f, 0.47f);  // the stitches' white, dimmed
    kAccentDark = ImVec4(0.000f, 0.000f, 0.000f, 0.14f);
    kPanel = ImVec4(0.000f, 0.000f, 0.000f, 0.08f);
    kPending = ImVec4(1.000f, 0.940f, 0.660f, 1.00f);
    kText = ImVec4(1.000f, 1.000f, 1.000f, 1.00f);
    kTextDim = ImVec4(1.000f, 0.914f, 0.890f, 1.00f);
    return;
  }
  kText = ImVec4(0.880f, 1.000f, 0.900f, 1.00f);
  kTextDim = ImVec4(0.500f, 0.660f, 0.540f, 1.00f);
  g_rainbow = rex::string::compare_case(name.c_str(), "Rainbow") == 0;
  ImVec4 a(0.200f, 0.930f, 0.420f, 1.0f);
  bool green = !g_rainbow;
  if (g_rainbow) {
    g_rainbow_hue = float(std::fmod(time / 12.0, 1.0));
    a = Hue(g_rainbow_hue);
  } else {
    for (const Named& n : kNamed)
      if (rex::string::compare_case(name.c_str(), n.name) == 0) {
        a = ImVec4(n.r, n.g, n.b, 1.0f);
        green = false;
      }
  }
  if (green) {  // the default: the first menu's own colours
    kAccent = ImVec4(0.200f, 0.930f, 0.420f, 1.00f);
    kAccentDim = ImVec4(0.090f, 0.420f, 0.190f, 1.00f);
    kAccentDark = ImVec4(0.050f, 0.230f, 0.105f, 1.00f);
    kPanel = ImVec4(0.030f, 0.060f, 0.038f, 1.00f);
    kPending = ImVec4(0.780f, 0.960f, 0.350f, 1.00f);
    return;
  }
  auto scale = [&](float f, float base) { return ImVec4(a.x * f + base, a.y * f + base, a.z * f + base, 1.0f); };
  kAccent = a;
  kAccentDim = scale(0.45f, 0.0f);
  kAccentDark = scale(0.24f, 0.0f);
  kPanel = scale(0.06f, 0.015f);
  kPending = ImVec4(a.x * 0.5f + 0.5f, a.y * 0.5f + 0.5f, a.z * 0.5f + 0.38f, 1.0f);  // lighter
}

ImU32 U32(const ImVec4& c, float alpha = 1.0f) { return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * alpha)); }

// ---- Felt (naughty-bear-nx, 2026-12-19: its first port's nx/src/port_menu.cpp, drawn at any scale) ------------------

constexpr ImU32 Rgba(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
ImFont* g_felt_title_small = nullptr;  // Chewy, for the title (Latin letters only: the title is English)
ImFont* g_felt_title_large = nullptr;

// The stitches: a dashed line along a rounded rectangle (s: pixels per unit)
void FeltStitch(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, ImU32 col, float s) {
  dl->PathClear();
  dl->PathRect(a, b, r);
  ImVector<ImVec2> path = dl->_Path;
  dl->PathClear();
  if (path.Size < 2)
    return;
  const ImVec2 start = path[0];  // a copy: push_back may move the storage it would read from
  path.push_back(start);
  const float dash = 10.0f * s, gap = 7.0f * s, thick = 3.0f * s, period = dash + gap;
  float walked = 0.0f;
  for (int i = 0; i + 1 < path.Size; i++) {
    const ImVec2 p = path[i], q = path[i + 1];
    const float length = std::hypot(q.x - p.x, q.y - p.y);
    if (!(length > 0.0f) || length > 1e5f)
      continue;
    const float from = walked, to = walked + length;
    for (float d = std::floor(from / period) * period; d < to; d += period) {
      const float s0 = std::max(d, from), s1 = std::min(d + dash, to);
      if (s1 <= s0)
        continue;
      const float t0 = (s0 - from) / length, t1 = (s1 - from) / length;
      dl->AddLine(ImVec2(p.x + (q.x - p.x) * t0, p.y + (q.y - p.y) * t0),
                  ImVec2(p.x + (q.x - p.x) * t1, p.y + (q.y - p.y) * t1), col, thick);
    }
    walked = to;
  }
}

// A felt patch: its shadow, the cloth, the stitches 9 units in
void FeltPatch(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, ImU32 fill, float s, ImU32 stitch = Rgba(255, 255, 255, 205),
               ImU32 edge = 0) {
  dl->AddRectFilled(ImVec2(a.x, a.y + 6.0f * s), ImVec2(b.x, b.y + 6.0f * s), Rgba(0, 0, 0, 46), r);
  dl->AddRectFilled(a, b, fill, r);
  if (edge)
    dl->AddRect(a, b, edge, r, 0, 3.0f * s);
  FeltStitch(dl, ImVec2(a.x + 9.0f * s, a.y + 9.0f * s), ImVec2(b.x - 9.0f * s, b.y - 9.0f * s), r - 8.0f * s, stitch, s);
}

void FeltStar(ImDrawList* dl, ImVec2 c, float size, float degrees, ImU32 col) {
  static constexpr float kStar[10][2] = {{.50f, 0}, {.61f, .35f}, {.98f, .35f}, {.68f, .57f}, {.79f, .91f},
                                         {.50f, .70f}, {.21f, .91f}, {.32f, .57f}, {.02f, .35f}, {.39f, .35f}};
  const float a = degrees * 3.14159265f / 180.0f, co = std::cos(a), si = std::sin(a);
  ImVec2 points[10];
  for (int i = 0; i < 10; i++) {
    const float px = (kStar[i][0] - .5f) * size, py = (kStar[i][1] - .5f) * size;
    points[i] = ImVec2(c.x + px * co - py * si, c.y + px * si + py * co);
  }
  dl->AddConcavePolyFilled(points, 10, col);
}

// Turns what was drawn since vertex `first` around a point
void FeltTurn(ImDrawList* dl, int first, ImVec2 o, float degrees) {
  const float a = degrees * 3.14159265f / 180.0f, co = std::cos(a), si = std::sin(a);
  for (int i = first; i < dl->VtxBuffer.Size; i++) {
    ImVec2& v = dl->VtxBuffer[i].pos;
    const float dx = v.x - o.x, dy = v.y - o.y;
    v = ImVec2(o.x + dx * co - dy * si, o.y + dx * si + dy * co);
  }
}

// A thick chevron, left (dir -1) or right (+1): gold with a dark edge, as the game's own selectors' arrows
void FeltChevron(ImDrawList* dl, ImVec2 c, float dir, float h, ImU32 fill) {
  const auto stroke = [&](float dy, ImU32 col, float thick) {
    dl->PathLineTo(ImVec2(c.x - dir * h * 0.22f, c.y - h * 0.5f + dy));
    dl->PathLineTo(ImVec2(c.x + dir * h * 0.22f, c.y + dy));
    dl->PathLineTo(ImVec2(c.x - dir * h * 0.22f, c.y + h * 0.5f + dy));
    dl->PathStroke(col, ImDrawFlags_None, thick);
  };
  stroke(h * 0.1f, Rgba(0, 0, 0, 60), h * 0.42f);  // its shadow
  stroke(0.0f, Rgba(122, 62, 24), h * 0.42f);      // the edge
  stroke(0.0f, fill, h * 0.24f);
}

// A button as the game shows its prompts: a coloured ball with its letter (r: the ball's radius)
void FeltButton(ImDrawList* dl, ImVec2 c, float r, const char* letter, ImU32 col, ImFont* font, float size) {
  dl->AddCircleFilled(ImVec2(c.x, c.y + r * 0.13f), r, Rgba(0, 0, 0, 60));
  dl->AddCircleFilled(c, r, col);
  const ImVec2 m = font->CalcTextSizeA(size, FLT_MAX, 0.0f, letter);
  dl->AddText(font, size, ImVec2(c.x - m.x * 0.5f, c.y - m.y * 0.5f), Rgba(255, 255, 255), letter);
}

// The D-pad's left and right as a prompt, a ball like the buttons'
void FeltDPad(ImDrawList* dl, ImVec2 c, float r) {
  const ImU32 white = Rgba(255, 255, 255);
  const float k = r / 15.0f;
  dl->AddCircleFilled(ImVec2(c.x, c.y + 2.0f * k), r, Rgba(0, 0, 0, 60));
  dl->AddCircleFilled(c, r, Rgba(72, 78, 98));
  dl->AddTriangleFilled(ImVec2(c.x - 10 * k, c.y), ImVec2(c.x - 3 * k, c.y - 6 * k), ImVec2(c.x - 3 * k, c.y + 6 * k), white);
  dl->AddTriangleFilled(ImVec2(c.x + 10 * k, c.y), ImVec2(c.x + 3 * k, c.y + 6 * k), ImVec2(c.x + 3 * k, c.y - 6 * k), white);
}

// Text with the game's soft shadow under it
void FeltText(ImDrawList* dl, ImFont* font, float size, ImVec2 p, ImU32 col, const char* text, float wrap = 0.0f,
              bool shadow = true) {
  if (shadow)
    dl->AddText(font, size, ImVec2(p.x, p.y + std::max(1.0f, size * 0.07f)), Rgba(0, 0, 0, 60), text, nullptr, wrap);
  dl->AddText(font, size, p, col, text, nullptr, wrap);
}

// Port 180: the window's black at menu_background_opacity (0-100 %; 80 by default, kBlack's own alpha was 0.97).
ImVec4 BackgroundBlack() {
  const int percent = std::clamp(int(REXCVAR_GET(menu_background_opacity)), 0, 100);
  return ImVec4(kBlack.x, kBlack.y, kBlack.z, float(percent) / 100.0f);
}

// ---- The player's file, key by key ----------------------------------------------------------------------------------

struct FileEdit {
  std::string key;
  bool remove = false;
  std::string toml;
};

std::string Trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t");
  size_t b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool LineIsKey(const std::string& line, const std::string& key) {
  const std::string t = Trim(line);
  if (t.size() <= key.size() || t.compare(0, key.size(), key) != 0)
    return false;
  size_t i = key.size();
  while (i < t.size() && (t[i] == ' ' || t[i] == '\t'))
    ++i;
  return i < t.size() && t[i] == '=';
}

bool IsTableLine(const std::string& line, std::string* name) {
  const std::string t = Trim(line);
  if (t.size() < 3 || t.front() != '[' || t.back() != ']')
    return false;
  if (name)
    *name = t.substr(1, t.size() - 2);
  return true;
}

// Each key set (its line replaced, or added at the end of its part) or removed; the rest of the file as it was. A map key
// (input_p1_a) goes in its table ([input_p1] a = ...) when the file has that table, as the shipped files did.
bool UpdateConfigFile(const std::filesystem::path& path, const std::vector<FileEdit>& edits) {
  std::string text;
  {
    std::ifstream in(path, std::ios::binary);
    if (in)
      text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  const bool crlf = text.find("\r\n") != std::string::npos;
  std::vector<std::string> lines;
  {
    size_t start = 0;
    while (start < text.size()) {
      size_t end = text.find('\n', start);
      if (end == std::string::npos)
        end = text.size();
      std::string line = text.substr(start, end - start);
      if (!line.empty() && line.back() == '\r')
        line.pop_back();
      lines.push_back(std::move(line));
      start = end + 1;
    }
  }
  for (const FileEdit& e : edits) {
    std::string table, sub = e.key;
    if (e.key.rfind("input_p", 0) == 0 && e.key.size() > 9 && e.key[8] == '_') {
      const std::string want = e.key.substr(0, 8);
      for (const std::string& l : lines) {
        std::string name;
        if (IsTableLine(l, &name) && name == want) {
          table = want;
          sub = e.key.substr(9);
          break;
        }
      }
    }
    // The part: the top (before the first table), or the table's lines.
    size_t begin = 0, end = lines.size();
    if (table.empty()) {
      for (size_t i = 0; i < lines.size(); ++i)
        if (IsTableLine(lines[i], nullptr)) {
          end = i;
          break;
        }
    } else {
      for (size_t i = 0; i < lines.size(); ++i) {
        std::string name;
        if (IsTableLine(lines[i], &name) && name == table) {
          begin = i + 1;
          end = lines.size();
          for (size_t j = begin; j < lines.size(); ++j)
            if (IsTableLine(lines[j], nullptr)) {
              end = j;
              break;
            }
          break;
        }
      }
    }
    bool found = false;
    for (size_t i = begin; i < end; ++i) {
      if (!LineIsKey(lines[i], sub))
        continue;
      found = true;
      if (e.remove)
        lines.erase(lines.begin() + long(i));
      else
        lines[i] = sub + " = " + e.toml;
      break;
    }
    if (!found && !e.remove) {
      size_t at = end;
      while (at > begin && Trim(lines[at - 1]).empty())
        --at;
      lines.insert(lines.begin() + long(at), sub + " = " + e.toml);
    }
  }
  std::string out;
  for (const std::string& l : lines) {
    out += l;
    out += crlf ? "\r\n" : "\n";
  }
  std::filesystem::path temporary = path;
  temporary += ".tmp";
  {
    std::ofstream o(temporary, std::ios::binary | std::ios::trunc);
    if (!o)
      return false;
    o.write(out.data(), std::streamsize(out.size()));
    if (!o.good())
      return false;
  }
  std::error_code ec;
  std::filesystem::remove(path, ec);  // the Switch's file system renames onto no existing file
  std::filesystem::rename(temporary, path, ec);
  return !ec;
}

// ---- The settings ---------------------------------------------------------------------------------------------------

using Setting = GameMenuDialog::Setting;
using Choice = GameMenuDialog::Choice;

Choice C(std::string label, std::string raw, std::string toml) { return {std::move(label), std::move(raw), std::move(toml)}; }
Choice Q(std::string label, std::string raw) {  // a string key: quoted in the file
  std::string toml = "\"" + raw + "\"";
  return {std::move(label), std::move(raw), std::move(toml)};
}
std::vector<Choice> OnOff() { return {C("On", "true", "true"), C("Off", "false", "false")}; }

// Port 540 (pgr3-nx's menu rows, 12 languages): the mode in a split row's label, and the right-stick throttle row.
struct ModeText {
  const char *handheld, *docked;
};
inline const ModeText kModeText[blur::kMenuLanguages] = {
    {"handheld", "docked"},          {"portable", "TV"},        {"Handheld", "TV"},        {"portatile", "TV"},
    {"portátil", "TV"},          {"przenośny", "TV"},       {"портативный", "ТВ"},     {"portátil", "TV"},
    {"携帯モード", "TVモード"}, {"휴대 모드", "TV 모드"}, {"掌机模式", "电视模式"}, {"掌機模式", "TV模式"},
};

struct ThrottleText {
  const char *label, *help;
};
inline const ThrottleText kThrottleText[blur::kMenuLanguages] = {
    {"Right stick throttle",
     "Push the right stick right to accelerate: all the way is full throttle, halfway is half. The right stick no "
     "longer moves the camera; ZR still accelerates fully."},
    {"Accélérateur au stick droit",
     "Poussez le stick droit vers la droite pour accélérer : à fond, plein gaz ; à mi-course, la moitié. Le stick droit "
     "ne déplace plus la caméra ; ZR accélère toujours à fond."},
    {"Gas mit dem rechten Stick",
     "Rechten Stick nach rechts drücken, um Gas zu geben: ganz ausgelenkt ist Vollgas, halb ist halbes Gas. Der rechte "
     "Stick bewegt die Kamera nicht mehr; ZR gibt weiterhin Vollgas."},
    {"Acceleratore sulla levetta destra",
     "Spingi la levetta destra verso destra per accelerare: fino in fondo è il massimo, a metà è metà. La levetta destra "
     "non muove più la telecamera; ZR accelera ancora al massimo."},
    {"Acelerador en el stick derecho",
     "Empuja el stick derecho hacia la derecha para acelerar: a fondo es aceleración máxima; a medias, la mitad. El "
     "stick derecho ya no mueve la cámara; ZR sigue acelerando al máximo."},
    {"Gaz na prawej gałce",
     "Przechyl prawą gałkę w prawo, aby przyspieszać: do końca to pełny gaz, do połowy – połowa. Prawa gałka nie porusza "
     "już kamerą; ZR nadal daje pełny gaz."},
    {"Газ правым стиком",
     "Отклоните правый стик вправо для газа: до упора — полный газ, наполовину — половина. Правый стик больше не "
     "управляет камерой; ZR по-прежнему даёт полный газ."},
    {"Acelerador no analógico direito",
     "Empurre o analógico direito para a direita para acelerar: até ao fim é aceleração máxima, a meio é metade. O "
     "analógico direito deixa de mover a câmara; ZR continua a acelerar ao máximo."},
    {"右スティックでアクセル",
     "右スティックを右に倒すとアクセル：最後まで倒すと全開、半分で半分。右スティックでカメラは動かなくなります。ZRは引き続き全開です。"},
    {"오른쪽 스틱 가속",
     "오른쪽 스틱을 오른쪽으로 밀면 가속: 끝까지 밀면 최대, 절반이면 절반. 오른쪽 스틱으로 카메라를 움직일 수 없게 됩니다. ZR은 계속 "
     "최대 가속입니다."},
    {"右摇杆油门", "向右推右摇杆加速：推到底为全油门，推一半为一半油门。右摇杆不再控制镜头；ZR 仍为全油门。"},
    {"右搖桿油門", "向右推右搖桿加速：推到底為全油門，推一半為一半油門。右搖桿不再控制鏡頭；ZR 仍為全油門。"},
};

// The user (2026-12-17): "Give an option in the in-game menu to edit the LFSG flow scale, and the resolution of the
// generated frame for both handheld and docked invidually spereately": the three rows' text (renut_lsfg_flow,
// renut_lsfg_height_handheld / _docked), in the menu's twelve languages.
struct LsfgRowsText {
  const char *flow, *flow_help, *full, *half, *quarter, *size, *size_help;
};
inline const LsfgRowsText kLsfgRowsText[blur::kMenuLanguages] = {
    {"LSFG motion detail",
     "How finely frame generation follows motion (its flow scale). Quarter: the lightest, the default. Half and Full "
     "follow small and fast things better and cost more GPU work. Applies when this menu closes.",
     "Full", "Half", "Quarter", "LSFG frame size",
     "The size frame generation works at in this console mode. Smaller is less GPU work and a softer generated frame "
     "(it is scaled up to the screen); the real frames are not changed. Never above the screen's own size. Applies "
     "when this menu closes."},
    {"Détail du mouvement LSFG",
     "Finesse avec laquelle la génération d'images suit le mouvement (son échelle de flux). Quart : le plus léger, par "
     "défaut. Moitié et Complet suivent mieux les objets petits ou rapides et demandent plus de travail au GPU. "
     "Appliqué à la fermeture de ce menu.",
     "Complet", "Moitié", "Quart", "Taille d'image LSFG",
     "Taille à laquelle la génération d'images travaille dans ce mode de la console. Plus petit : moins de travail pour "
     "le GPU et une image générée plus douce (elle est agrandie à l'écran) ; les images réelles ne changent pas. Jamais "
     "au-dessus de la taille de l'écran. Appliqué à la fermeture de ce menu."},
    {"LSFG-Bewegungsdetail",
     "Wie fein die Zwischenbildberechnung Bewegung verfolgt (ihre Fluss-Skalierung). Viertel: am leichtesten, die "
     "Voreinstellung. Halb und Voll folgen kleinen und schnellen Objekten besser und kosten mehr GPU-Arbeit. Gilt, "
     "sobald dieses Menü geschlossen wird.",
     "Voll", "Halb", "Viertel", "LSFG-Bildgröße",
     "Die Größe, mit der die Zwischenbildberechnung in diesem Konsolenmodus arbeitet. Kleiner bedeutet weniger "
     "GPU-Arbeit und ein weicheres erzeugtes Bild (es wird auf den Bildschirm hochskaliert); die echten Bilder bleiben "
     "unverändert. Nie größer als der Bildschirm. Gilt, sobald dieses Menü geschlossen wird."},
    {"Dettaglio del movimento LSFG",
     "Con quale finezza la generazione di fotogrammi segue il movimento (la sua scala di flusso). Un quarto: la più "
     "leggera, predefinita. Metà e Completa seguono meglio gli oggetti piccoli e veloci e richiedono più lavoro alla "
     "GPU. Si applica alla chiusura di questo menu.",
     "Completa", "Metà", "Un quarto", "Dimensione fotogramma LSFG",
     "La dimensione a cui lavora la generazione di fotogrammi in questa modalità della console. Più piccola: meno lavoro "
     "per la GPU e un fotogramma generato più morbido (viene ingrandito allo schermo); i fotogrammi reali non cambiano. "
     "Mai oltre la dimensione dello schermo. Si applica alla chiusura di questo menu."},
    {"Detalle de movimiento LSFG",
     "Con qué finura la generación de fotogramas sigue el movimiento (su escala de flujo). Un cuarto: la más ligera, por "
     "defecto. Mitad y Completa siguen mejor los objetos pequeños y rápidos y exigen más trabajo a la GPU. Se aplica al "
     "cerrar este menú.",
     "Completa", "Mitad", "Un cuarto", "Tamaño de fotograma LSFG",
     "El tamaño al que trabaja la generación de fotogramas en este modo de la consola. Más pequeño: menos trabajo para "
     "la GPU y un fotograma generado más suave (se amplía a la pantalla); los fotogramas reales no cambian. Nunca por "
     "encima del tamaño de la pantalla. Se aplica al cerrar este menú."},
    {"Szczegółowość ruchu LSFG",
     "Jak dokładnie generowanie klatek śledzi ruch (skala przepływu). Ćwierć: najlżejsza, domyślna. Połowa i Pełna "
     "lepiej śledzą małe i szybkie obiekty i wymagają więcej pracy GPU. Stosowane po zamknięciu tego menu.",
     "Pełna", "Połowa", "Ćwierć", "Rozmiar klatki LSFG",
     "Rozmiar, w jakim działa generowanie klatek w tym trybie konsoli. Mniejszy: mniej pracy GPU i bardziej miękka "
     "wygenerowana klatka (jest skalowana do ekranu); prawdziwe klatki się nie zmieniają. Nigdy powyżej rozmiaru "
     "ekranu. Stosowane po zamknięciu tego menu."},
    {"Детализация движения LSFG",
     "Насколько точно генерация кадров отслеживает движение (масштаб потока). Четверть: самый лёгкий вариант, по "
     "умолчанию. Половина и Полная лучше отслеживают мелкие и быстрые объекты и требуют больше работы GPU. "
     "Применяется при закрытии этого меню.",
     "Полная", "Половина", "Четверть", "Размер кадра LSFG",
     "Размер, в котором работает генерация кадров в этом режиме консоли. Меньше — меньше работы GPU и более мягкий "
     "сгенерированный кадр (он растягивается до экрана); настоящие кадры не меняются. Не больше размера экрана. "
     "Применяется при закрытии этого меню."},
    {"Detalhe de movimento LSFG",
     "Com que finura a geração de fotogramas segue o movimento (a sua escala de fluxo). Um quarto: a mais leve, "
     "predefinida. Metade e Completa seguem melhor os objetos pequenos e rápidos e exigem mais trabalho da GPU. "
     "Aplica-se ao fechar este menu.",
     "Completa", "Metade", "Um quarto", "Tamanho do fotograma LSFG",
     "O tamanho a que a geração de fotogramas trabalha neste modo da consola. Mais pequeno: menos trabalho da GPU e um "
     "fotograma gerado mais suave (é ampliado para o ecrã); os fotogramas reais não mudam. Nunca acima do tamanho do "
     "ecrã. Aplica-se ao fechar este menu."},
    {"LSFG 動きの細かさ",
     "フレーム生成が動きを追う細かさ（フロースケール）です。1/4：最も軽く、初期設定です。1/2 とフルは小さく速い物をよりよく追いますが、GPUの負荷が増えます。このメニューを閉じると適用されます。",
     "フル", "1/2", "1/4", "LSFG フレームサイズ",
     "この本体モードでフレーム生成が動作するサイズです。小さいほどGPUの負荷が減り、生成フレームはやわらかくなります（画面サイズに拡大されます）。実際のフレームは変わりません。画面のサイズを超えることはありません。このメニューを閉じると適用されます。"},
    {"LSFG 움직임 세밀도",
     "프레임 생성이 움직임을 얼마나 세밀하게 따라가는지(플로 스케일)입니다. 1/4: 가장 가볍고 기본값입니다. 1/2과 전체는 작고 빠른 물체를 더 잘 따라가지만 GPU "
     "작업이 늘어납니다. 이 메뉴를 닫으면 적용됩니다.",
     "전체", "1/2", "1/4", "LSFG 프레임 크기",
     "이 본체 모드에서 프레임 생성이 작동하는 크기입니다. 작을수록 GPU 작업이 줄고 생성된 프레임이 더 부드러워집니다(화면 크기로 확대됨). 실제 프레임은 바뀌지 "
     "않습니다. 화면 크기를 넘지 않습니다. 이 메뉴를 닫으면 적용됩니다."},
    {"LSFG 运动细节",
     "帧生成跟踪运动的精细程度（其光流比例）。四分之一：最轻，默认。二分之一和完整能更好地跟踪小而快的物体，但需要更多 GPU 工作。关闭此菜单后生效。",
     "完整", "二分之一", "四分之一", "LSFG 帧尺寸",
     "在此主机模式下帧生成工作的尺寸。越小 GPU 工作越少，生成的帧越柔和（会放大到屏幕）；真实帧不变。不会超过屏幕本身的尺寸。关闭此菜单后生效。"},
    {"LSFG 動態細節",
     "畫格生成追蹤動態的精細程度（其光流比例）。四分之一：最輕，預設。二分之一和完整能更好地追蹤小而快的物體，但需要更多 GPU 工作。關閉此選單後生效。",
     "完整", "二分之一", "四分之一", "LSFG 畫格尺寸",
     "在此主機模式下畫格生成運作的尺寸。越小 GPU 工作越少，生成的畫格越柔和（會放大到螢幕）；真實畫格不變。不會超過螢幕本身的尺寸。關閉此選單後生效。"},
};

// A row as two, one per console mode (the keys msaa_level_handheld / _docked, banjo_renut_smaa_handheld / _docked): each
// its own value, both with the single row's default (the per-mode keys' defaults are the single keys'). Only when the
// per-mode keys rule (banjo_renut_tuning.cpp: not for a config that sets only the single key, where the single row
// stays and its writes are the ones read) and both keys exist in this build.
void SplitRow(std::vector<Setting>& s, const std::string& key, bool per_mode, const ModeText& mode) {
  if (!per_mode || !rex::cvar::GetFlagInfo(key + "_handheld") || !rex::cvar::GetFlagInfo(key + "_docked"))
    return;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i].key != key)
      continue;
    Setting h = s[i], d = s[i];
    h.key = key + "_handheld";
    d.key = key + "_docked";
    h.label = s[i].label + " (" + mode.handheld + ")";
    d.label = s[i].label + " (" + mode.docked + ")";
    s[i] = std::move(h);
    s.insert(s.begin() + long(i) + 1, std::move(d));
    return;
  }
}

std::vector<Setting> MakeSettings(const std::string& file) {
  std::vector<Setting> s;
  auto add = [&](int label, std::string key, bool restart, std::vector<Choice> choices, int def, std::string help,
                 bool always_in_file = true) {
    // renut-ultimate (2026-11-19, port 189; sasrt-nx's): no row for a key this build does not define (Katamari's
    // frame_cap in a port that took app/src/katamari_keys.cpp out; four_core_mode and the Joy-Con keys off the Switch),
    // so a port needs no edit here. The file keeps any such line as it is.
    if (!rex::cvar::GetFlagInfo(key))
      return;
    Setting x;
    x.label = Tr(label);
    x.key = std::move(key);
    x.restart = restart;
    x.choices = std::move(choices);
    x.default_choice = def;
    x.help = std::move(help);
    x.always_in_file = always_in_file;
    s.push_back(std::move(x));
  };
  auto on_off = [] { return std::vector<Choice>{C(Tr(C_ON), "true", "true"), C(Tr(C_OFF), "false", "false")}; };
  // The languages by their own names (the file's value in English).
  std::vector<Choice> languages = {Q(Tr(C_SYSTEM), "System")};
  for (int i = 0; i < kMenuLanguages; ++i)
    languages.push_back(Q(kMenuLanguageNames[i], kMenuLanguageKeys[i]));
  add(T_LANGUAGE, "language", true, languages, 0, Tr(H_LANGUAGE));
  // naughty-bear-nx (2026-12-21, the user: "an on by default 30 fps cap that also can be unlocked when untoggled. I dont
  // want all the other options"): frame_cap "30" (On, the game's own: it asks for 30) or "Off" (no cap).
  add(T_FRAMERATE, "frame_cap", false, {Q(Tr(C_ON), "30"), Q(Tr(C_OFF), "Off")}, 0, Tr(H_FRAMERATE));
  // naughty-bear-nx (2026-12-19, its first port's menu had it): the FPS counter (banjo_show_fps, read at start).
  if (rex::cvar::GetFlagInfo("banjo_show_fps")) {
    Setting x;
    x.label = "FPS counter";
    x.key = "banjo_show_fps";
    x.help = "Shows the frame rate in a corner of the screen.";
    x.restart = false;  // live: Fps.h follows the key
    x.choices = {C(Tr(C_OFF), "false", "false"), C(Tr(C_ON), "true", "true")};
    x.default_choice = 0;
    x.always_in_file = false;
    s.push_back(std::move(x));
    Setting style;
    style.label = "FPS counter style";
    style.key = "fps_counter_style";
    style.help = "Game: a felt patch like the game's own. Basic: a plain box, with the CPU and GPU times.";
    style.choices = {Q("Game", "Game"), Q("Basic", "Basic")};
    style.always_in_file = false;
    s.push_back(std::move(style));
    Setting place;
    place.label = "FPS counter position";
    place.key = "fps_counter_position";
    place.help = "The corner of the screen the FPS counter sits in.";
    place.choices = {Q("Top right", "TopRight"), Q("Top left", "TopLeft"), Q("Bottom left", "BottomLeft"),
                     Q("Bottom right", "BottomRight")};
    place.always_in_file = false;
    s.push_back(std::move(place));
  }
  add(T_HANDHELD, "banjo_renut_render_height_handheld", false,
      {C("960x540", "540", "540"), C("1024x576", "576", "576"), C("1088x612", "612", "612"),
       C("1152x648", "648", "648"), C("1216x684", "684", "684"), C("1280x720", "720", "720")},
      5, Tr(H_HANDHELD));
  // rr6-nx (2026-11-22, the user: "a separate toggle for handheld and docked dynamic resolution"): each mode's switch
  // under its fixed resolution; the help says its range (banjo_renut_dynamic_*_low / _high, as set).
  const auto lines = [](const char *key) { return std::atoi(rex::cvar::GetFlagByName(key).c_str()); };
  add(T_DYN_HANDHELD, "banjo_renut_dynamic_resolution_handheld", false, on_off(), 1,
      TrDD(H_DYN_HANDHELD, lines("banjo_renut_dynamic_handheld_low"), lines("banjo_renut_dynamic_handheld_high")));
  add(T_DOCKED, "banjo_renut_render_height_docked", false,
      {C("1280x720", "720", "720"), C("1408x792", "792", "792"), C("1536x864", "864", "864"),
       C("1600x900", "900", "900"), C("1664x936", "936", "936"), C("1728x972", "972", "972"),
       C("1792x1008", "1008", "1008"), C("1920x1080", "1080", "1080")},
      7, Tr(H_DOCKED));  // naughty-bear-nx (2026-12-20): full resolution by default, docked as handheld
  add(T_DYN_DOCKED, "banjo_renut_dynamic_resolution_docked", false, on_off(), 1,  // naughty-bear-nx: off
      TrDD(H_DYN_DOCKED, lines("banjo_renut_dynamic_docked_low"), lines("banjo_renut_dynamic_docked_high")));
  // naughty-bear-nx (2026-12-20): no Brightness row: ssasr_brightness works on the game's gamma ramp, which this port
  // does not apply (banjo_renut_game_gamma off), so it changed nothing.
  add(T_RUMBLE, "input_rumble", false, on_off(), 0, Tr(H_RUMBLE), /*always_in_file=*/false);
  // naughty-bear-nx (2026-12-20, the user: the camera turns too fast): the right stick's speed (naughtybear_live.cpp),
  // 25 % to 150 %, 100 % the game's own; live.
  {
    std::vector<Choice> speeds;
    for (int pct : {25, 40, 50, 60, 70, 80, 90, 100, 110, 125, 150})
      speeds.push_back(C(std::to_string(pct) + "%", std::to_string(pct), std::to_string(pct)));
    add(T_CAMSPEED, "nb_camera_speed", false, std::move(speeds), 7, Tr(H_CAMSPEED), /*always_in_file=*/false);
  }
  // pgr4-nx (2026-12-11, the user: "instead of SMAA handheld/docked it will say Handheld anti-aliasing with No SMAA or
  // FXAA as an option", "also in the ingame config let users choose between a Bilinear upscale like we have now or
  // FSR1"): each console mode's anti-aliasing (renut_aa_handheld / _docked: Off, SMAA, or FXAA, the cheaper one), and the
  // upscale of an internal resolution below the display's (banjo_renut_upscale_filter: bilinear 0, FSR 1 2; the user:
  // "In the menu give option for FSR Full which is current implementation and FSR Lite which will lack RCAS": FSR Lite
  // 5, EASU alone). SMAA by
  // default (the base's banjo_renut_smaa); a build without the keys keeps the SMAA row.
  if (rex::cvar::GetFlagInfo("renut_aa_handheld") && rex::cvar::GetFlagInfo("renut_aa_docked")) {
    const auto aa = [] { return std::vector<Choice>{Q(Tr(C_OFF), "Off"), Q("SMAA", "SMAA"), Q("FXAA", "FXAA")}; };
    add(T_AA_HANDHELD, "renut_aa_handheld", false, aa(), 1, Tr(H_AA_HANDHELD));
    add(T_AA_DOCKED, "renut_aa_docked", false, aa(), 1, Tr(H_AA_DOCKED));
    add(T_UPSCALE, "banjo_renut_upscale_filter", false,
        {C("Nearest", "3", "3"), C("Bilinear", "0", "0"), C("FSR Full", "2", "2"), C("FSR Lite", "5", "5"),
         C("MAKO", "6", "6")}, 1,  // the user (2026-12-18): MAKO Scaler
        Tr(H_UPSCALE));
    // The user (2026-12-18, "add an option to change mako sharpness in the config"; "it doesn't need to be conditional"):
    // renut_mako_sharpness, 0.0 to 1.0 in tenths (MAKO's 0.8 by default), live; in the file only when changed.
    {
      std::vector<Choice> sharp;
      for (int t = 0; t <= 10; ++t) {
        const std::string v = t == 10 ? "1.0" : "0." + std::to_string(t);
        sharp.push_back(C(v, v, v));
      }
      add(T_MAKO_SHARP, "renut_mako_sharpness", false, std::move(sharp), 8, Tr(H_MAKO_SHARP), false);
    }
  } else {
    add(T_SMAA, "banjo_renut_smaa", false, on_off(), 0, Tr(H_SMAA));
  }
  // pgr4-nx (2026-12-11, the user: "please add this" (blacklight_reswitch's LSFG), "this will be another option in the
  // user menu through button combination"): frame generation (renut_engine/gpu/backend/lsfg_present.cpp; off by
  // default) and its network, both at once; a build without them keeps no rows.
  if (rex::cvar::GetFlagInfo("renut_lsfg_mode") && rex::cvar::GetFlagInfo("renut_lsfg_performance")) {
    add(T_LSFG, "renut_lsfg_mode", false,
        {C(Tr(C_OFF), "0", "0"), C("On (2x)", "1", "1")}, 0, Tr(H_LSFG));  // naughty-bear-nx (2026-12-20, the user:
    // "would just want a way to 2x frames"): 30 shown as 60 only; the base's 25 x2 and 20 x2 are no rows here
    add(T_LSFGQ, "renut_lsfg_performance", false,
        {C(Tr(C_LSFG_PERF), "true", "true"), C(Tr(C_LSFG_QUAL), "false", "false")}, 0, Tr(H_LSFGQ));
    // naughty-bear-nx (2026-12-20): the flow scale and the generated frame's sizes are not rows (their keys' defaults).
  }
  // katamari-nx (2026-11-24, the user: "Make sure 4xmsaa is on by default"): Katamari's default is 4x (its toml and
  // built-in settings), so the menu's reset gives 4x there; the base's default stays off (port 118).
#if defined(KATAMARI_BUILTIN_CONFIG)
  constexpr int kMsaaDefault = 2;
#else
  constexpr int kMsaaDefault = 0;
#endif
  add(T_MSAA, "msaa_level", false, {C(Tr(C_OFF), "1", "1"), C("2x", "2", "2"), C("4x", "4", "4")}, kMsaaDefault,
      Tr(H_MSAA));
  // Port 540 (pgr3-nx): MSAA and SMAA per console mode, when the per-mode keys rule (else the rows above stay as they
  // are: they write the keys that are read).
  {
    const ModeText& mode = kModeText[g_lang >= 0 && g_lang < kMenuLanguages ? g_lang : 0];
    SplitRow(s, "banjo_renut_smaa", banjo::renut_gpu::SmaaPerMode(), mode);
    SplitRow(s, "msaa_level", banjo::renut_gpu::MsaaPerMode(), mode);
  }
  // blur-nx (2026-11-18, the user: "make 4 core mode an option ... on by default and a warning that it is highly
  // reccomended to be left on").
  add(T_FOURCORE, "four_core_mode", true, on_off(), 0, Tr(H_FOURCORE));
  add(T_XBOXLAYOUT, "input_xbox_layout", false, on_off(), 0, Tr(H_XBOXLAYOUT));
  // naughty-bear-nx (2026-12-20): no rows for the sideways Joy-Con and the right stick as a racing game's throttle.
  // blur-nx (2026-11-18, the user: "add an option to the config please exposed to the user to change the button config
  // combo to open the menu"): input_menu_combo; any other set in the file shows as it is written.
  add(T_MENUBUTTONS, "input_menu_combo", false,
      {Q("A+B+X+Y+L+R", "A+B+X+Y+L+R"), Q("L+R+(-)", "L+R+MINUS"), Q("L+R+(+)", "L+R+PLUS"),
       Q("ZL+ZR+(-)", "ZL+ZR+MINUS"), Q(Tr(C_STICKS), "LSTICK+RSTICK")},
      0, TrS(H_MENUBUTTONS, file.c_str()));
  // blur-nx (2026-11-18, the user's requests): the menu's colour and font, both at once.
  if (!g_felt)  // naughty-bear-nx: the colour, font and opacity are the Classic look's
  add(T_MENUCOLOR, "menu_color", false,
      {Q(Tr(C_GREEN), "Green"), Q(Tr(C_YELLOW), "Yellow"), Q(Tr(C_RED), "Red"), Q(Tr(C_BLUE), "Blue"),
       Q(Tr(C_PURPLE), "Purple"), Q(Tr(C_PINK), "Pink"), Q(Tr(C_ORANGE), "Orange"), Q(Tr(C_WHITE), "White"),
       Q(Tr(C_RAINBOW), "Rainbow")},
      0, Tr(H_MENUCOLOR));
  for (Setting& x : s)  // the render targets are made anew for these: once, when the menu closes
    if (x.key == "banjo_renut_render_height_handheld" || x.key == "banjo_renut_render_height_docked" ||
        x.key == "banjo_renut_dynamic_resolution_handheld" || x.key == "banjo_renut_dynamic_resolution_docked" ||
        x.key == "msaa_level" || x.key == "msaa_level_handheld" || x.key == "msaa_level_docked")
      x.apply_on_close = true;
  if (!g_felt)
  add(T_MENUFONT, "menu_font", false,
      {Q(Tr(C_SYSTEM), "System"), Q(Tr(C_PIXEL), "Pixel"), Q("Roboto", "Roboto"), Q("Karla", "Karla"),
       Q("Cousine", "Cousine")},
      0, Tr(H_MENUFONT));
  // Port 180 (the user, 2026-11-18): menu_background_opacity, under the colour and the font; Right: more solid.
  {
    std::vector<Choice> opacity;
    for (int p = 0; p <= 100; p += 10)
      opacity.push_back(C(std::to_string(p) + " %", std::to_string(p), std::to_string(p)));
    if (!g_felt)
      add(T_MENUOPACITY, "menu_background_opacity", false, std::move(opacity), 8, Tr(H_MENUOPACITY));  // 80 %
  }
  if (g_game_rows)  // banjo-nx (2026-11-19): the game's own rows (game_menu.h)
    g_game_rows(s, g_lang, file);
  // naughty-bear-nx (2026-12-20): the picture's rows on the Graphics tab, the rest on Game.
  for (Setting& x : s) {
    const std::string& k = x.key;
    if (k.rfind("banjo_renut_render_height_", 0) == 0 || k.rfind("banjo_renut_dynamic_resolution", 0) == 0 ||
        k.rfind("renut_aa_", 0) == 0 || k == "banjo_renut_upscale_filter" || k == "renut_mako_sharpness" ||
        k.rfind("banjo_renut_smaa", 0) == 0 || k.rfind("msaa_level", 0) == 0 || k.rfind("renut_lsfg_", 0) == 0)
      x.page = 1;
  }
  return s;
}

struct XboxButton {
  const char* label;      // as it is (A, LB, ...), or
  int label_id;           // the table's (-1: none)
  const char* suffix;     // input_pN_<suffix>
  const char* by_letter;  // the default Switch button (as the file names it), by letter / by position
  const char* by_position;
};
const XboxButton kXboxButtons[] = {
    {"A", -1, "a", "A", "B"},
    {"B", -1, "b", "B", "A"},
    {"X", -1, "x", "X", "Y"},
    {"Y", -1, "y", "Y", "X"},
    {"LB", -1, "lb", "L", "L"},
    {"RB", -1, "rb", "R", "R"},
    {"LT", -1, "lt", "ZL", "ZL"},
    {"RT", -1, "rt", "ZR", "ZR"},
    {nullptr, X_START, "start", "PLUS", "PLUS"},
    {nullptr, X_BACK, "back", "MINUS", "MINUS"},
    {nullptr, X_LS, "ls", "LSTICK", "LSTICK"},
    {nullptr, X_RS, "rs", "RSTICK", "RSTICK"},
    {nullptr, C_DPAD_UP, "up", "UP", "UP"},
    {nullptr, C_DPAD_DOWN, "down", "DOWN", "DOWN"},
    {nullptr, C_DPAD_LEFT, "left", "LEFT", "LEFT"},
    {nullptr, C_DPAD_RIGHT, "right", "RIGHT", "RIGHT"},
};
constexpr const char* kResetKey = "#reset";

const char* XboxButtonName(const XboxButton& b) { return b.label ? b.label : Tr(b.label_id); }

std::vector<Setting> MakeControls(int player) {
  std::vector<Choice> buttons = {Q(Tr(C_DEFAULT), "")};
  for (const char* raw : {"A", "B", "X", "Y", "L", "R", "ZL", "ZR", "PLUS", "MINUS", "LSTICK", "RSTICK", "UP", "DOWN",
                          "LEFT", "RIGHT", "SL", "SR", "NONE"})
    buttons.push_back(Q(ButtonName(raw), raw));
  std::vector<Setting> s;
  for (const XboxButton& b : kXboxButtons) {
    Setting x;
    x.label = std::string("Xbox ") + XboxButtonName(b);
    x.key = "input_p" + std::to_string(player + 1) + "_" + b.suffix;
    x.restart = false;
    x.always_in_file = false;
    x.choices = buttons;
    x.default_choice = 0;
    x.help = TrSD(H_CONTROL, XboxButtonName(b), player + 1);
    s.push_back(std::move(x));
  }
  Setting reset;
  reset.label = Tr(R_RESET);
  reset.key = kResetKey;
  reset.choices = {C(Tr(R_PRESS), "", "")};
  reset.help = TrD(H_RESET, player + 1);
  s.push_back(std::move(reset));
  return s;
}

int FindChoice(const Setting& s, const std::string& raw) {
  for (size_t i = 0; i < s.choices.size(); ++i)
    if (rex::string::compare_case(s.choices[i].raw.c_str(), raw.c_str()) == 0)
      return int(i);
  return -1;
}

std::string CurrentRaw(const Setting& s) {
  if (s.key == "frame_cap") {
    const int fps = BlurFrameCapNow();
    return fps <= 0 ? "Off" : std::to_string(fps);
  }
  // The LSFG rows (2026-12-17): the value in force. A size key at 0 (never picked) follows renut_lsfg_max_height;
  // the flow scale's 3 runs as 4.
  if (s.key == "renut_lsfg_height_handheld" || s.key == "renut_lsfg_height_docked") {
    const int lines = std::atoi(rex::cvar::GetFlagByName(s.key).c_str());
    if (lines < 360 || lines > 1080)
      return rex::cvar::GetFlagByName("renut_lsfg_max_height");
  }
  if (s.key == "renut_lsfg_flow" && rex::cvar::GetFlagByName(s.key) == "3")
    return "4";
  // The user (2026-12-18): MAKO's sharpness as its row writes it (a tenth, one decimal): the key's own text may be 0.800000.
  if (s.key == "renut_mako_sharpness") {
    const std::string raw = rex::cvar::GetFlagByName(s.key);
    const double v = std::strtod(raw.c_str(), nullptr);
    const long tenths = std::lround(v * 10.0);
    if (tenths >= 0 && tenths <= 10 && std::fabs(v * 10.0 - double(tenths)) < 1e-6)
      return tenths == 10 ? "1.0" : "0." + std::to_string(tenths);
    return raw;  // another value: shown as it is (the row's custom text)
  }
  return rex::cvar::GetFlagByName(s.key);
}

const ImGuiKey kGamepadKeys[] = {
    ImGuiKey_GamepadFaceDown, ImGuiKey_GamepadFaceRight, ImGuiKey_GamepadFaceUp,   ImGuiKey_GamepadFaceLeft,
    ImGuiKey_GamepadDpadUp,   ImGuiKey_GamepadDpadDown,  ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight,
    ImGuiKey_GamepadL1,       ImGuiKey_GamepadR1,        ImGuiKey_GamepadL2,       ImGuiKey_GamepadR2,
    ImGuiKey_GamepadStart,    ImGuiKey_GamepadBack,      ImGuiKey_GamepadL3,       ImGuiKey_GamepadR3,
    ImGuiKey_Escape,          ImGuiKey_F8,               ImGuiKey_Enter,
};

bool Pressed(ImGuiKey a, ImGuiKey b = ImGuiKey_None, ImGuiKey c = ImGuiKey_None, bool repeat = true) {
  return ImGui::IsKeyPressed(a, repeat) || (b != ImGuiKey_None && ImGui::IsKeyPressed(b, repeat)) ||
         (c != ImGuiKey_None && ImGui::IsKeyPressed(c, repeat));
}

// The tabs' names in the menu's language (DrawTabs).
std::string TabName(int i) {
  if (i == 0) return "Game";      // naughty-bear-nx (2026-12-20): the settings' two tabs
  if (i == 1) return "Graphics";
  if (i == 3) return Tr(T_TAB_ACHIEVEMENTS);
  // naughty-bear-nx: one player, so "Controls" alone: the word that carries the player's number ("P%d", "J%d") and a
  // space beside it taken out (the numbered name where that leaves nothing).
  std::string f = Tr(T_TAB_CONTROLS);
  if (const size_t at = f.find("%d"); at != std::string::npos) {
    size_t a = f.rfind(' ', at), b = f.find(' ', at);
    a = a == std::string::npos ? 0 : a;
    b = b == std::string::npos ? f.size() : b;
    std::string out = f.substr(0, a) + (a == 0 && b < f.size() ? f.substr(b + 1) : f.substr(b));
    if (!out.empty())
      return out;
  }
  return TrD(T_TAB_CONTROLS, 1);
}

}  // namespace

const char* GameMenuText(int id) { return Tr(id); }  // banjo-nx (2026-11-19): game_menu.h
std::vector<GameMenuDialog::Setting> GameMenuSettingsRows(int language_row, const std::string& file) {
  const int saved = g_lang;
  g_lang = language_row >= 0 && language_row < kMenuLanguages ? language_row : 0;
  std::vector<GameMenuDialog::Setting> rows = MakeSettings(file);
  g_lang = saved;
  return rows;
}
std::string GameMenuCurrentRaw(const GameMenuDialog::Setting& s) { return CurrentRaw(s); }

// ---- Fonts ----------------------------------------------------------------------------------------------------------

void AddGameMenuFonts(ImFontAtlas* atlas) {
  if (!atlas)
    return;
  // blur-nx (2026-11-18, the user: "add a couple font options as well for the UI including the debug pixelly font but
  // keep the current as default"): menu_font, baked at start (the Switch's drawer has a fixed atlas). The others are
  // Dear ImGui's own (misc/fonts: game_menu_fonts.h, made by CMake), kept in the NRO.
  // The glyphs: Latin (with Latin Extended-A), Cyrillic, punctuation and the CJK forms the texts use; every character
  // of the menu's texts in its language at start (the language key, "System" the console's) and the languages' own
  // names; Japanese and Chinese: their common characters too (the game's achievements in them).
  static ImVector<ImWchar> s_ranges;
  {
    static const ImWchar kBase[] = {0x0020, 0x017F, 0x0400, 0x045F, 0x2010, 0x2027, 0x2190, 0x2193, 0x25B2, 0x25C0,
                                    0x3000, 0x303F, 0xFF01, 0xFF5E, 0};
    ImFontGlyphRangesBuilder builder;
    builder.AddRanges(kBase);
    const int lang = RowOfXLanguage(rex::system::EffectiveLanguage());
    for (int i = 0; i < kMenuTextCount; ++i)
      if (kMenuTextTable[lang][i])
        builder.AddText(kMenuTextTable[lang][i]);
    for (const char* n : kMenuLanguageNames)
      builder.AddText(n);
    if (lang == 8)
      builder.AddRanges(atlas->GetGlyphRangesJapanese());
    if (lang == 10 || lang == 11)
      builder.AddRanges(atlas->GetGlyphRangesChineseSimplifiedCommon());
    s_ranges.clear();
    builder.BuildRanges(&s_ranges);
    g_cjk_sizes_once = lang >= 8;
  }
  const ImWchar* kRanges = s_ranges.Data;
  const std::string& name = REXCVAR_GET(menu_font);
  auto is = [&](const char* n) { return rex::string::compare_case(name.c_str(), n) == 0; };
  ImFontConfig config;
  config.FontDataOwnedByAtlas = false;  // static data, or the system's shared memory
  config.OversampleH = 2;
  config.OversampleV = 1;
  const void* data = nullptr;
  int size = 0;
  float sizes[4] = {22.0f, 33.0f, 18.0f, 27.0f};  // the rows' and the smaller text's, for 720 and 1080 lines
  if (is("Pixel")) {
    // ProggyTiny (10 px) at 2x and 3x, whole pixels (the debug overlay's font).
    data = kMenuFontProggyTiny;
    size = int(sizeof(kMenuFontProggyTiny));
    config.OversampleH = 1;
    config.PixelSnapH = true;
    sizes[0] = 20.0f, sizes[1] = 30.0f, sizes[2] = 20.0f, sizes[3] = 30.0f;
  } else if (is("Roboto")) {
    data = kMenuFontRoboto, size = int(sizeof(kMenuFontRoboto));
  } else if (is("Karla")) {
    data = kMenuFontKarla, size = int(sizeof(kMenuFontKarla));
  } else if (is("Cousine")) {
    data = kMenuFontCousine, size = int(sizeof(kMenuFontCousine));
    sizes[0] = 20.0f, sizes[1] = 30.0f, sizes[2] = 17.0f, sizes[3] = 25.0f;
  }
  // naughty-bear-nx: Felt draws in the game's Nunito (Latin letters; the rest from Roboto and the console's fonts,
  // merged under it below), whatever menu_font says.
  g_felt = rex::string::compare_case(REXCVAR_GET(menu_style).c_str(), "Felt") == 0;
  if (g_felt) {
    data = kMenuFontNunito, size = int(sizeof(kMenuFontNunito));
    config.OversampleH = 2;
    config.PixelSnapH = false;
    sizes[0] = 27.0f, sizes[1] = 40.5f, sizes[2] = 21.0f, sizes[3] = 31.5f;
    g_felt_sizes = true;
  }
#if REX_PLATFORM_SWITCH
  const bool shared_fonts = REXCVAR_GET(menu_shared_fonts);  // port 700
  if (shared_fonts)
    plInitialize(0 /* PlServiceType_User */);  // for the shared fonts (System, and the merged ones)
  if (!data && shared_fonts) {  // System (the default): the console's shared font
    BlurPlFontData font{};
    if (plGetSharedFontByType(&font, 0 /* PlSharedFontType_Standard */) == 0 && font.address && font.size) {
      data = font.address;
      size = int(font.size);
    }
  }
#endif
  if (!data) {  // no system font (the PC): Roboto
    data = kMenuFontRoboto;
    size = int(sizeof(kMenuFontRoboto));
  }
  void* bytes = const_cast<void*>(data);
  g_size_main[0] = sizes[0], g_size_main[1] = sizes[1], g_size_text[0] = sizes[2], g_size_text[1] = sizes[3];
  // The console's fonts merged in for the glyphs the chosen one lacks (Cyrillic, CJK, the languages' own names): the
  // standard (Latin, Cyrillic, Japanese), Korean, and the two Chinese ones.
  auto add = [&](float px) {
    ImFont* f = atlas->AddFontFromMemoryTTF(bytes, size, px, &config, kRanges);
    if (g_felt) {  // naughty-bear-nx: what Nunito lacks (accents, Cyrillic) from Roboto
      ImFontConfig merge = config;
      merge.MergeMode = true;
      merge.FontDataOwnedByAtlas = false;
      atlas->AddFontFromMemoryTTF(const_cast<unsigned char*>(kMenuFontRoboto), int(sizeof(kMenuFontRoboto)), px * 0.92f,
                                  &merge, kRanges);
    }
#if REX_PLATFORM_SWITCH
    for (int type : {0 /* Standard */, 4 /* KO */, 1 /* ChineseSimplified */, 3 /* ChineseTraditional */}) {
      if (!REXCVAR_GET(menu_shared_fonts))  // port 700
        break;
      BlurPlFontData shared{};
      if (plGetSharedFontByType(&shared, type) != 0 || !shared.address || !shared.size || shared.address == data)
        continue;
      ImFontConfig merge = config;
      merge.MergeMode = true;
      merge.FontDataOwnedByAtlas = false;
      merge.PixelSnapH = false;
      merge.OversampleH = 2;
      atlas->AddFontFromMemoryTTF(shared.address, int(shared.size), px, &merge, kRanges);
    }
#endif
    return f;
  };
  // Japanese and Chinese (thousands of characters) at the 720-line sizes only; a 1080-line display scales them.
  g_font_small = add(sizes[0]);
  g_font_small_text = add(sizes[2]);
  g_font_large = g_cjk_sizes_once ? g_font_small : add(sizes[1]);
  g_font_large_text = g_cjk_sizes_once ? g_font_small_text : add(sizes[3]);
  if (g_felt) {  // naughty-bear-nx: the title's Chewy
    ImFontConfig title;
    title.FontDataOwnedByAtlas = false;
    title.OversampleH = 2;
    g_felt_title_small = atlas->AddFontFromMemoryTTF(const_cast<unsigned char*>(kMenuFontChewy), int(sizeof(kMenuFontChewy)),
                                                     54.0f, &title);
    g_felt_title_large = atlas->AddFontFromMemoryTTF(const_cast<unsigned char*>(kMenuFontChewy), int(sizeof(kMenuFontChewy)),
                                                     80.0f, &title);
  }
}

// ---- The dialog -----------------------------------------------------------------------------------------------------

GameMenuDialog::GameMenuDialog(rex::ui::ImGuiDrawer* drawer, std::filesystem::path config_path,
                               std::function<rex::Runtime*()> runtime,
                               std::function<rex::ui::ImmediateDrawer*()> immediate_drawer)
    : rex::ui::ImGuiDialog(drawer),
      config_path_(std::move(config_path)),
      runtime_(std::move(runtime)),
      immediate_drawer_(std::move(immediate_drawer)) {
  rex::ui::RegisterBind("bind_game_menu", "F8", "Open or close the game menu (A+B+X+Y+L+R on the Switch)",
                        [this] { Toggle(); });
}

GameMenuDialog::~GameMenuDialog() {
  rex::ui::UnregisterBind("bind_game_menu");
  if (state_ != State::kClosed)
    rex::ui::SetGameInputBlocked(false);
}

void GameMenuDialog::Toggle() {
  if (state_ == State::kClosed)
    Open();
  else if (state_ == State::kOpening || state_ == State::kOpen)
    BeginClose();
}

// pgr4-nx (2026-12-11, blacklight_reswitch's): the menu open, for frame generation's pause
// (renut_engine/gpu/backend/lsfg_present.cpp); the overlay always has a frame of its own, so its draws cannot tell.
std::atomic<bool> g_renut_game_menu_open{false};

// naughty-bear-nx (2026-12-19): the menu's font for the "Loading" spinner (loading_indicator.cpp); null before it is made.
ImFont* GameMenuFontFor(const ImGuiIO& io) { return MenuFont(io); }

// naughty-bear-nx (2026-12-19, the user: the FPS counter in "our fps counter style and position from main"): its first
// port's counter, a light green felt patch in the top-right corner with "30 fps" in the title's Chewy. Drawn on the
// foreground of the screen; false (nothing drawn) in the Classic look, which keeps the base's box.
int FpsCorner() {  // 0 top right, 1 top left, 2 bottom left, 3 bottom right
  const std::string& c = REXCVAR_GET(fps_counter_position);
  if (rex::string::compare_case(c.c_str(), "TopLeft") == 0) return 1;
  if (rex::string::compare_case(c.c_str(), "BottomLeft") == 0) return 2;
  if (rex::string::compare_case(c.c_str(), "BottomRight") == 0) return 3;
  return 0;
}
int FpsCounterCorner() { return FpsCorner(); }

bool DrawFeltFps(const ImGuiIO& io, float fps) {
  if (rex::string::compare_case(REXCVAR_GET(fps_counter_style).c_str(), "Basic") == 0)
    return false;
  ImFont* font = InAtlas(io, io.DisplaySize.y > 900.0f ? g_felt_title_large : g_felt_title_small);
  if (!font)
    font = ImGui::GetFont();
  const float s = FeltScale(io);
  const ImVec2 o((io.DisplaySize.x - 1280.0f * s) * 0.5f, (io.DisplaySize.y - 720.0f * s) * 0.5f);
  char text[16];
  std::snprintf(text, sizeof(text), "%.0f fps", fps);
  const float size = 32.5f * s;
  const ImVec2 m = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
  const float w = std::max(150.0f * s, m.x + 60.0f * s), h = 62.0f * s;
  const int corner = FpsCorner();
  const float ax = corner == 1 || corner == 2 ? o.x + 28.0f * s : o.x + 1252.0f * s - w;
  const float ay = corner >= 2 ? o.y + 720.0f * s - 28.0f * s - h : o.y + 22.0f * s;
  const ImVec2 a(ax, ay), b(a.x + w, a.y + h);
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  FeltPatch(dl, a, b, 20.0f * s, Rgba(185, 220, 120), s, Rgba(0, 0, 0, 72), Rgba(134, 181, 76));
  dl->AddText(font, size, ImVec2(a.x + (w - m.x) * 0.5f, a.y + (h - m.y) * 0.5f), Rgba(44, 93, 143), text);
  return true;
}

// naughty-bear-nx (2026-12-21, the user chose the mockup's "Port by HolyJoey" under the logo): on the game's main
// menu (naughtybear_live.cpp says when), centred under "Gold Edition", cream with a brown edge. Background draw list:
// under the port menu when that opens over it.
bool DrawPortCredit(const ImGuiIO& io) {
  ImFont* font = InAtlas(io, io.DisplaySize.y > 900.0f ? g_felt_title_large : g_felt_title_small);
  if (!font)
    font = ImGui::GetFont();
  const float s = FeltScale(io);
  const ImVec2 o((io.DisplaySize.x - 1280.0f * s) * 0.5f, (io.DisplaySize.y - 720.0f * s) * 0.5f);
  static constexpr char kText[] = "Port by HolyJoey";
  const float size = 26.0f * s;
  const ImVec2 m = font->CalcTextSizeA(size, FLT_MAX, 0.0f, kText);
  // Placed on the game's own 1280x720 frame (the logo x 160 to 545, "Gold Edition" down to y 157), as the Switch
  // shows it; the PC's window shows that frame a little zoomed, so there it sits a bit off.
  const ImVec2 p(o.x + 352.0f * s - m.x * 0.5f, o.y + 162.0f * s);
  ImDrawList* dl = ImGui::GetBackgroundDrawList();
  const float e = std::max(1.0f, 2.0f * s);
  for (int dx = -1; dx <= 1; ++dx)
    for (int dy = -1; dy <= 1; ++dy)
      if (dx || dy)
        dl->AddText(font, size, ImVec2(p.x + dx * e, p.y + dy * e), Rgba(90, 58, 26), kText);
  dl->AddText(font, size, p, Rgba(255, 246, 216), kText);
  return true;
}

// naughty-bear-nx (2026-12-20, the user chose the mockups' hybrid, "but should state the stitching things up"): the
// shader preparation's screen in the felt look. A red patch with two sewing buttons; on it a blue strip where a yellow
// thread is sewn along a dotted line by a needle, as far as the preparation has come; the title "Stitching things up"
// on a yellow patch, the percent on a green one (as the FPS counter's) pinned to the corner, a star. Drawn on a
// 1280x720 canvas scaled to the screen, over black (the user, 2026-12-20). False (nothing drawn) in the Classic look.
bool DrawFeltShaderPrep(const ImGuiIO& io, unsigned done, unsigned total) {
  if (!g_felt)
    return false;
  ImFont* chewy = InAtlas(io, io.DisplaySize.y > 900.0f ? g_felt_title_large : g_felt_title_small);
  ImFont* big = InAtlas(io, g_font_large);
  ImFont* text = InAtlas(io, io.DisplaySize.y > 900.0f ? g_font_large_text : g_font_small_text);
  if (!chewy || !big || !text)
    return false;
  total = std::max(1u, total);
  done = std::min(done, total);
  const float f = float(done) / float(total);
  const float s = FeltScale(io);
  const ImVec2 o((io.DisplaySize.x - 1280.0f * s) * 0.5f, (io.DisplaySize.y - 720.0f * s) * 0.5f);
  const auto P = [&](float x, float y) { return ImVec2(o.x + x * s, o.y + y * s); };
  ImDrawList* dl = ImGui::GetBackgroundDrawList();
  dl->AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize, Rgba(0, 0, 0));  // the user: "fully black"
  const auto centred = [&](ImFont* font, float px, ImVec2 c, ImU32 col, const char* t) {
    const ImVec2 m = font->CalcTextSizeA(px, FLT_MAX, 0.0f, t);
    dl->AddText(font, px, ImVec2(c.x - m.x * 0.5f, c.y - m.y * 0.5f), col, t);
  };

  // The red patch and what is sewn on it, turned a degree together
  int first = dl->VtxBuffer.Size;
  FeltPatch(dl, P(220, 190), P(1060, 560), 28.0f * s, Rgba(229, 88, 78), s, Rgba(0, 0, 0, 64));
  for (float bx : {257.0f, 1023.0f}) {  // the sewing buttons
    const ImVec2 c = P(bx, 523);
    dl->AddCircleFilled(c, 14.5f * s, Rgba(217, 169, 44), 24);
    dl->AddCircleFilled(c, 11.5f * s, Rgba(247, 201, 72), 24);
    for (float hx : {-4.0f, 4.0f})
      for (float hy : {-4.0f, 4.0f})
        dl->AddCircleFilled(ImVec2(c.x + hx * s, c.y + hy * s), 2.0f * s, Rgba(122, 90, 18), 8);
  }
  FeltText(dl, big, 34.0f * s, P(290, 266), Rgba(255, 255, 255), "Preparing shaders");
  // The blue strip: its shadow, the cloth, its stitched edge
  dl->AddRectFilled(P(260, 355), P(1020, 439), Rgba(44, 93, 143), 14.0f * s);
  dl->AddRectFilled(P(260, 350), P(1020, 434), Rgba(58, 111, 166), 14.0f * s);
  FeltStitch(dl, P(266, 358), P(1014, 426), 9.0f * s, Rgba(0, 0, 0, 70), s);
  const float x0 = 300.0f, x1 = 980.0f, y = 392.0f, sewn = (x1 - x0) * f;
  for (float x = x0 + sewn + 6.0f; x < x1; x += 10.0f)  // the holes still to sew
    dl->AddCircleFilled(P(x, y), 2.0f * s, Rgba(255, 255, 255, 90), 6);
  for (float x = x0; x < x0 + sewn; x += 34.0f) {  // the thread
    const float e = std::min(x + 24.0f, x0 + sewn);
    if (e - x < 4.0f)
      break;
    dl->AddRectFilled(P(x, y - 6.0f), P(e, y + 10.0f), Rgba(184, 144, 42), 8.0f * s);
    dl->AddRectFilled(P(x, y - 8.0f), P(e, y + 8.0f), Rgba(247, 201, 72), 8.0f * s);
  }
  {  // the needle at the end of the thread, the thread's end running from its eye
    const float k = 130.0f / 150.0f, nx = x0 + sewn - 14.0f, ny = 350.0f - 22.0f;
    const auto N = [&](float x, float yy) { return P(nx + x * k, ny + yy * k); };
    dl->AddBezierCubic(N(112, 26), N(132, 50), N(140, 70), N(118, 86), Rgba(247, 201, 72), 5.0f * k * s, 24);
    const ImVec2 needle[4] = {N(14, 72), N(120, 18), N(134, 17), N(126, 28)};
    dl->AddConvexPolyFilled(needle, 4, Rgba(232, 238, 245));
    dl->AddPolyline(needle, 4, Rgba(44, 93, 143), ImDrawFlags_Closed, 3.0f * k * s);
    dl->AddCircleFilled(N(112, 26), 2.6f * k * s, Rgba(58, 111, 166), 8);
  }
  char line[48];
  std::snprintf(line, sizeof(line), "%u of %u", done, total);
  FeltText(dl, text, 22.0f * s, P(290, 470), Rgba(255, 225, 221), line);
  {  // the tag
    const char* kTag = "Only on the first start";
    const float px = 18.0f * s;
    const ImVec2 m = text->CalcTextSizeA(px, FLT_MAX, 0.0f, kTag);
    const int tag_first = dl->VtxBuffer.Size;
    const ImVec2 b = P(990, 498), a(b.x - m.x - 32.0f * s, b.y - m.y - 12.0f * s);
    dl->AddRectFilled(a, b, Rgba(44, 93, 143), 14.0f * s);
    dl->AddText(text, px, ImVec2(a.x + 16.0f * s, a.y + 6.0f * s), Rgba(255, 255, 255), kTag);
    FeltTurn(dl, tag_first, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), 1.5f);
  }
  FeltTurn(dl, first, P(640, 375), -1.0f);

  // The title, askew
  first = dl->VtxBuffer.Size;
  FeltPatch(dl, P(256, 138), P(776, 238), 24.0f * s, Rgba(245, 220, 110), s, Rgba(44, 93, 143, 96));
  centred(chewy, 54.0f * s, P(516, 188), Rgba(44, 93, 143), "Stitching things up");
  FeltTurn(dl, first, P(516, 188), -3.0f);

  // The percent, pinned to the corner
  first = dl->VtxBuffer.Size;
  FeltPatch(dl, P(900, 146), P(1080, 230), 22.0f * s, Rgba(185, 220, 120), s, Rgba(0, 0, 0, 72), Rgba(134, 181, 76));
  std::snprintf(line, sizeof(line), "%u%%", unsigned(f * 100.0f));
  centred(chewy, 50.0f * s, P(990, 188), Rgba(44, 93, 143), line);
  FeltTurn(dl, first, P(990, 188), 4.0f);
  FeltStar(dl, P(1088, 138), 56.0f * s, 14.0f, Rgba(246, 196, 69));
  return true;
}

void GameMenuDialog::Open() {
  // The menu's language: the game's (the language key's choice, "System" the console's), as the game shows it: its own
  // data's language for that one (English when the game lacks it). The rows take it at their first open, and again
  // when it differs (the game's data may load after a first open).
  const int lang = UiLanguage();
  if (!loaded_ || lang != g_lang) {
    g_lang = lang;
    if (loaded_)
      Relabel();
  }
  LoadValues();
  rex::ui::SetGameInputBlocked(true);
  state_ = State::kOpening;
  g_renut_game_menu_open.store(true, std::memory_order_relaxed);
  scroll_to_row_ = true;
  draws_since_open_ = 0;  // port 436
  REXLOG_INFO("game menu: open");
}

void GameMenuDialog::BeginClose() {
  // The heavy live settings (the resolutions, MSAA) take their last choice now, once.
  for (Setting& s : settings_)
    if (s.apply_on_close && s.dirty)
      Apply(s);
  Save();
  state_ = State::kClosing;
  g_renut_game_menu_open.store(false, std::memory_order_relaxed);
  REXLOG_INFO("game menu: closed");
}

int GameMenuDialog::UiLanguage() const {
  uint32_t lang = rex::system::EffectiveLanguage();
  rex::Runtime* runtime = runtime_ ? runtime_() : nullptr;
  if (runtime && runtime->kernel_state()) {
    const auto db = runtime->kernel_state()->title_xdbf();
    if (db.is_valid())
      lang = uint32_t(db.GetExistingLanguage(static_cast<rex::system::XLanguage>(lang)));
  }
  return RowOfXLanguage(lang);
}

void GameMenuDialog::Relabel() {
  auto copy = [](std::vector<Setting>& to, const std::vector<Setting>& from) {
    for (size_t i = 0; i < to.size() && i < from.size(); ++i) {
      to[i].label = from[i].label;
      to[i].help = from[i].help;
      for (size_t j = 0; j < to[i].choices.size() && j < from[i].choices.size(); ++j)
        to[i].choices[j].label = from[i].choices[j].label;
    }
  };
  copy(settings_, MakeSettings(config_path_.filename().string()));
  for (int p = 0; p < 4; ++p)
    copy(controls_[p], MakeControls(p));
}

void GameMenuDialog::LoadValues() {
  if (!loaded_) {
    settings_ = MakeSettings(config_path_.filename().string());
    for (int p = 0; p < 4; ++p)
      controls_[p] = MakeControls(p);
  }
  auto load = [&](Setting& s) {
    if (s.key == kResetKey)
      return;
    // A * setting keeps what was chosen for the next start; the others show what the game runs with now.
    if (loaded_ && (s.restart || s.dirty))
      return;
    const std::string raw = CurrentRaw(s);
    s.value = FindChoice(s, raw);
    if (s.value < 0)
      s.custom = raw;
    if (!loaded_)
      s.running = s.value;
  };
  for (Setting& s : settings_)
    load(s);
  for (auto& player : controls_)
    for (Setting& s : player)
      load(s);
  loaded_ = true;
}

void GameMenuDialog::Change(Setting& s, int step) {
  if (s.key == kResetKey) {
    for (auto& player : controls_)
      if (&player.back() == &s)
        for (Setting& b : player)
          if (b.key != kResetKey && b.value != b.default_choice) {
            b.value = b.default_choice;
            b.dirty = true;
            Apply(b);
          }
    return;
  }
  const int n = int(s.choices.size());
  if (n == 0)
    return;
  s.value = s.value < 0 ? (step > 0 ? 0 : n - 1) : (s.value + step % n + n) % n;
  s.dirty = true;
  bumped_ = &s;
  bump_dir_ = step < 0 ? -1 : 1;
  bumped_at_ = ImGui::GetTime();
  if (!s.apply_on_close)
    Apply(s);
}

void GameMenuDialog::Apply(Setting& s) {
  if (s.restart || s.value < 0)
    return;  // read at start: written for the next one
  const Choice& c = s.choices[size_t(s.value)];
  if (s.key == "frame_cap") {
    BlurSetFrameCapLive(c.raw == "Off" ? 0 : c.raw == "Game" ? -2 : std::atoi(c.raw.c_str()));  // pgr3-nx: -2 "Game"
    return;
  }
  if (s.key == "menu_font") {  // the atlas made again before the next frame, with this font
    rex::cvar::SetFlagByName(s.key, c.raw);
    imgui_drawer()->RequestFontRebuild();
    return;
  }
  if (s.key == "input_menu_combo") {  // the driver's own copy (the key's string is read at start only), and the key
    rex::cvar::SetFlagByName(s.key, c.raw);  // (the row reads it back at the next opening: the first test showed the old)
#if REX_PLATFORM_SWITCH
    rex::input::nx::SetGameMenuCombo(c.raw);
#endif
    return;
  }
  if (!rex::cvar::SetFlagByName(s.key, c.raw))
    REXLOG_WARN("game menu: {} = {} not taken", s.key, c.raw);
#if REX_PLATFORM_SWITCH
  if (s.key.rfind("input_p", 0) == 0)
    rex::input::nx::RebuildButtonMaps();
#endif
}

void GameMenuDialog::Save() {
  std::vector<FileEdit> edits;
  auto collect = [&](Setting& s) {
    if (!s.dirty || s.key == kResetKey || s.value < 0)
      return;
    s.dirty = false;
    FileEdit e;
    e.key = s.key;
    if (!s.always_in_file && s.value == s.default_choice)
      e.remove = true;
    else
      e.toml = s.choices[size_t(s.value)].toml;
    edits.push_back(std::move(e));
  };
  for (Setting& s : settings_)
    collect(s);
  for (auto& player : controls_)
    for (Setting& s : player)
      collect(s);
  if (edits.empty())
    return;
  const bool ok = UpdateConfigFile(config_path_, edits);
  REXLOG_INFO("game menu: {} setting(s) written to {}{}", edits.size(), config_path_.string(), ok ? "" : ": FAILED");
#if REX_PLATFORM_SWITCH
  // The four-core option's file at once (the forwarder's NPDM), so the next start has the cores it says.
  for (const FileEdit& e : edits)
    if (e.key == "four_core_mode")
      REXLOG_INFO("game menu: four-core mode {}: {}", e.toml, RexSwitchApplyFourCoreMode(e.toml == "true" ? 1 : 0));
#endif
}

rex::system::AchievementManager* GameMenuDialog::Achievements() const {
  rex::Runtime* runtime = runtime_ ? runtime_() : nullptr;
  return runtime && runtime->kernel_state() ? &runtime->kernel_state()->achievements() : nullptr;
}

bool GameMenuDialog::AnyButtonDown() const {
  for (ImGuiKey k : kGamepadKeys)
    if (ImGui::IsKeyDown(k))
      return true;
  return false;
}

int GameMenuDialog::RowCount() const {
  if (tab_ == kAchievements) {
    rex::system::AchievementManager* manager = Achievements();
    return manager ? int(manager->ListAchievements().size()) : 0;
  }
  return int(const_cast<GameMenuDialog*>(this)->TabRows(tab_).size());
}

std::vector<GameMenuDialog::Setting*> GameMenuDialog::TabRows(int tab) {
  std::vector<Setting*> rows;
  if (tab == kP1) {
    for (Setting& s : controls_[0])
      rows.push_back(&s);
  } else if (tab == kGame || tab == kGraphics) {
    // MAKO's sharpness only while MAKO is the upscaler
    bool mako = false;
    for (const Setting& s : settings_)
      if (s.key == "banjo_renut_upscale_filter" && s.value >= 0 && size_t(s.value) < s.choices.size())
        mako = s.choices[size_t(s.value)].raw == "6";
    for (Setting& s : settings_)
      if (s.page == tab && (mako || s.key != "renut_mako_sharpness"))
        rows.push_back(&s);
  }
  return rows;
}

// naughty-bear-nx (2026-12-21): the main menu's "Port options" entry (naughtybear_live.cpp) opens the menu.
static std::atomic<bool> g_open_request{false};
extern "C" void NbRequestGameMenu() { g_open_request.store(true, std::memory_order_relaxed); }

void GameMenuDialog::OnDraw(ImGuiIO& io) {
  if (g_open_request.exchange(false, std::memory_order_relaxed) && state_ == State::kClosed)
    Open();
  if (const int test_s = REXCVAR_GET(game_menu_test_s); test_s > 0) {  // naughty-bear-nx: game_menu_test_s
    static int test_step = -1;
    const int now = int(ImGui::GetTime());
    if (test_step < 0 && now >= test_s && state_ == State::kClosed) {
      Open();
      test_step = 0;
      const std::vector<Setting*> game = TabRows(kGame);
      for (size_t i = 0; i < game.size(); ++i)
        if (game[i]->key == "frame_cap")
          row_[kGame] = int(i);
    } else if (test_step >= 0 && state_ == State::kOpen && REXCVAR_GET(game_menu_test_tab) >= 0) {
      tab_ = (REXCVAR_GET(game_menu_test_tab) + std::max(0, now - test_s) / 4) % kTabCount;
    } else if (test_step >= 0 && state_ == State::kOpen && now >= test_s + 1 + test_step &&
               size_t(row_[kGame]) < TabRows(kGame).size()) {
      Change(*TabRows(kGame)[size_t(row_[kGame])], +1);
      ++test_step;
    }
  }
  if (state_ == State::kClosed)
    return;
  rex::ui::NoteGameInputBlockDrawn();  // port 524 (lp3-nx): the input block holds while the menu is drawn
  // Port 436 (2026-11-30; Theft4-NX's U21): proof in the log that the menu is drawn and presented, not only open (its
  // first frame and its 120th), with the overlay's counts.
  if (++draws_since_open_ == 1 || draws_since_open_ == 120) {
#if BANJO_RENUT_RENDERER
    const std::string overlay = renut::gpu::OverlayDiag();
#else
    const std::string overlay = "not Renut's renderer";
#endif
    REXLOG_INFO("game menu: frame {} drawn ({:.0f}x{:.0f}); the overlay so far: {}", draws_since_open_, io.DisplaySize.x,
                io.DisplaySize.y, overlay);
  }
  if (state_ == State::kClosing) {
    // Nothing drawn; the game gets its controllers back once every button is up (the + that closed the menu too).
    if (!AnyButtonDown()) {
      rex::ui::SetGameInputBlocked(false);
      state_ = State::kClosed;
    }
    return;
  }
  if (state_ == State::kOpening && !AnyButtonDown())
    state_ = State::kOpen;  // the six buttons that opened it are up: from now on the presses are the menu's

  ImFont* font = MenuFont(io);
  if (font)
    ImGui::PushFont(font, MenuFontSize(io));
  const float scale = font ? 1.0f : std::max(1.0f, io.DisplaySize.y / 720.0f) * 1.55f;

  // ---- Input (the menu's own: the window takes no ImGui navigation) ----
  const int before_tab = tab_;
  if (state_ == State::kOpen) {
    // naughty-bear-nx (2026-12-19): - (which opens it) and B close it too, as its first port's menu.
    const ImGuiKey back = io.ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight;
    if (Pressed(ImGuiKey_GamepadStart, ImGuiKey_Escape, ImGuiKey_None, false) ||
        Pressed(ImGuiKey_GamepadBack, back, ImGuiKey_None, false)) {
      if (font)
        ImGui::PopFont();
      BeginClose();
      return;
    }
    if (Pressed(ImGuiKey_GamepadL1, ImGuiKey_PageUp, ImGuiKey_None, false))
      tab_ = (tab_ + kTabCount - 1) % kTabCount;
    if (Pressed(ImGuiKey_GamepadR1, ImGuiKey_PageDown, ImGuiKey_None, false))
      tab_ = (tab_ + 1) % kTabCount;
    const int rows = RowCount();
    int& row = row_[tab_];
    if (rows > 0) {
      if (Pressed(ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp, ImGuiKey_UpArrow)) {
        row = (row + rows - 1) % rows;
        scroll_to_row_ = true;
      }
      if (Pressed(ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown, ImGuiKey_DownArrow)) {
        row = (row + 1) % rows;
        scroll_to_row_ = true;
      }
      row = std::clamp(row, 0, rows - 1);
      if (tab_ != kAchievements) {
        Setting& s = *TabRows(tab_)[size_t(row)];
        // Confirm by the layout, as ImGui's own (ApplyEntry): the bottom button with the Xbox layout, else A.
        const ImGuiKey confirm = io.ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceRight : ImGuiKey_GamepadFaceDown;
        if (Pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft, ImGuiKey_LeftArrow))
          Change(s, -1);
        if (Pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight, ImGuiKey_RightArrow) ||
            Pressed(confirm, ImGuiKey_Enter, ImGuiKey_None, false))
          Change(s, +1);
      }
    }
  }
  if (tab_ != before_tab)
    scroll_to_row_ = true;

  // ---- The window ----
  // Sized to its contents (the user: "get rid of some white space at the bottom"): the tabs, the list in whole rows, the
  // footer; centred. The same height on every tab.
  SetTheme(REXCVAR_GET(menu_color), ImGui::GetTime());
  const float font_px = font ? MenuFontSize(io) : ImGui::GetFontSize() * scale;
  row_height_ = font_px * 1.75f;
  PickTextFont(io);
  ImVec2 pad(22.0f, 12.0f);
  float win_w = std::floor(io.DisplaySize.x * 0.88f);
  const float tabs_h = font_px * 2.4f + 6.0f;  // DrawTabs: the bar, the line under it, a gap
  float room_h = io.DisplaySize.y * 0.92f;
  ImVec2 win_pos(0.0f, 0.0f);
  if (g_felt) {
    // naughty-bear-nx: the felt patches on a 1280x720 canvas scaled to the screen (as the first port's menu); the
    // window, without a background of its own, inside the red one.
    row_height_ = font_px * 1.45f;
    const float s = std::min(io.DisplaySize.x / 1280.0f, io.DisplaySize.y / 720.0f);
    const ImVec2 o((io.DisplaySize.x - 1280.0f * s) * 0.5f, (io.DisplaySize.y - 720.0f * s) * 0.5f);
    const auto P = [&](float x, float y) { return ImVec2(o.x + x * s, o.y + y * s); };
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    bg->AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize, Rgba(20, 30, 50, 115));
    FeltPatch(bg, P(170, 104), P(1110, 690), 30.0f * s, Rgba(229, 88, 78), s);  // the red patch, as the pause menu
    const int first = bg->VtxBuffer.Size;
    FeltPatch(bg, P(200, 46), P(540, 138), 28.0f * s, Rgba(245, 220, 110), s);  // the title's, a little askew
    ImFont* title = InAtlas(io, io.DisplaySize.y > 900.0f ? g_felt_title_large : g_felt_title_small);
    if (!title)
      title = ImGui::GetFont();
    const char* kTitle = "Port options";
    const float title_px = 55.0f * s;
    const ImVec2 tm = title->CalcTextSizeA(title_px, FLT_MAX, 0.0f, kTitle);
    bg->AddText(title, title_px, ImVec2(P(370, 92).x - tm.x * 0.5f, P(370, 92).y - tm.y * 0.5f), Rgba(44, 106, 160), kTitle);
    FeltTurn(bg, first, P(370, 92), -2.0f);
    FeltStar(bg, P(1096, 110), 76.0f * s, 14.0f, Rgba(246, 196, 69));
    pad = ImVec2(10.0f * s, 4.0f * s);
    win_w = std::floor(870.0f * s);
    room_h = 528.0f * s;
    win_pos = P(205, 146);
  }
  const float footer = FooterHeight(win_w - 2.0f * pad.x);
  const float room = room_h - 2.0f * pad.y - tabs_h - footer;
  const float list = std::max(row_height_, std::floor(room / row_height_) * row_height_);
  const float win_h = 2.0f * pad.y + tabs_h + list + footer + 2.0f;
  if (!g_felt)
    win_pos = ImVec2(std::floor((io.DisplaySize.x - win_w) * 0.5f), std::floor((io.DisplaySize.y - win_h) * 0.5f));
  ImGui::SetNextWindowPos(win_pos, ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(win_w, win_h), ImGuiCond_Always);
  ImGui::SetNextWindowFocus();
  ImGui::PushStyleColor(ImGuiCol_WindowBg, g_felt ? ImVec4(0, 0, 0, 0) : BackgroundBlack());  // port 180
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Border, g_felt ? ImVec4(0, 0, 0, 0) : kAccent);
  ImGui::PushStyleColor(ImGuiCol_Text, kText);
  ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, kPanel);
  ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, kAccentDim);
  ImGui::PushStyleColor(ImGuiCol_PlotHistogram, kAccent);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, kAccentDark);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, g_felt ? 0.0f : 2.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoScrollWithMouse;
  if (ImGui::Begin("##blur_game_menu", nullptr, flags)) {
    if (!font)
      ImGui::SetWindowFontScale(scale);
    const float width = ImGui::GetContentRegionAvail().x;
    DrawTabs(width);
    // The Achievements tab has no help: its list takes the footer's help space (the window's height stays).
    const float footer_here = tab_ == kAchievements ? FooterKeysHeight() : footer;
    ImGui::BeginChild("##list", ImVec2(0.0f, list + footer - footer_here), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);
    if (!font)
      ImGui::SetWindowFontScale(scale);
    if (tab_ == kAchievements)
      DrawAchievements();
    else
      DrawSettingsRows(TabRows(tab_), tab_ == kP1, 0);
    ImGui::EndChild();
    DrawFooter(footer_here);
  }
  ImGui::End();
  ImGui::PopStyleVar(4);
  ImGui::PopStyleColor(8);
  if (font)
    ImGui::PopFont();
}

void GameMenuDialog::DrawTabs(float width) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float font = ImGui::GetFontSize();
  const float height = font * 1.9f;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  if (g_felt) {
    // naughty-bear-nx: L and R as the game's button prompts, the chosen tab on a yellow patch in the title's blue, a
    // stitched line under them. The same height as the Classic tabs (OnDraw's tabs_h).
    const float ball = font * 0.62f, cy = origin.y + height * 0.5f;
    FeltButton(dl, ImVec2(origin.x + ball + 2.0f, cy), ball, "L", Rgba(72, 78, 98), g_text_font, g_text_size * 0.9f);
    FeltButton(dl, ImVec2(origin.x + width - ball - 2.0f, cy), ball, "R", Rgba(72, 78, 98), g_text_font,
               g_text_size * 0.9f);
    const float room = width - 2.0f * (2.0f * ball + font * 0.6f);
    float size = g_text_size, sep = size * 1.2f, pad = size * 0.55f;
    auto total_at = [&](float sz, float sp) {
      float total = 0.0f;
      for (int i = 0; i < kTabCount; ++i)
        total += g_text_font->CalcTextSizeA(sz, FLT_MAX, 0.0f, TabName(i).c_str()).x + (i ? sp : 0.0f);
      return total;
    };
    if (const float total = total_at(size, sep); total > room) {
      size *= room / total;
      sep = size * 1.2f;
      pad = size * 0.55f;
    }
    float x = origin.x + 2.0f * ball + font * 0.6f + std::max(0.0f, (room - total_at(size, sep)) * 0.5f);
    for (int i = 0; i < kTabCount; ++i) {
      if (i) {
        dl->AddCircleFilled(ImVec2(x + sep * 0.5f, cy), size * 0.1f, Rgba(255, 255, 255, 150), 10);
        x += sep;
      }
      const std::string name = TabName(i);
      const ImVec2 ts = g_text_font->CalcTextSizeA(size, FLT_MAX, 0.0f, name.c_str());
      const ImVec2 a(x - pad, origin.y + height * 0.12f), b(x + ts.x + pad, origin.y + height * 0.88f);
      ImGui::SetCursorScreenPos(a);
      ImGui::PushID(i);
      ImGui::InvisibleButton("##tab", ImVec2(b.x - a.x, b.y - a.y));
      if (ImGui::IsItemClicked() && state_ == State::kOpen && tab_ != i) {
        tab_ = i;
        scroll_to_row_ = true;
      }
      ImGui::PopID();
      const ImVec2 tp(x, cy - ts.y * 0.5f);
      if (i == tab_) {
        dl->AddRectFilled(ImVec2(a.x, a.y + 3.0f), ImVec2(b.x, b.y + 3.0f), Rgba(0, 0, 0, 46), (b.y - a.y) * 0.45f);
        dl->AddRectFilled(a, b, Rgba(245, 220, 110), (b.y - a.y) * 0.45f);
        dl->AddText(g_text_font, size, tp, Rgba(44, 106, 160), name.c_str());
      } else {
        FeltText(dl, g_text_font, size, tp, Rgba(255, 255, 255), name.c_str());
      }
      x += ts.x;
    }
    // The stitches under the tabs
    const float ly = origin.y + height + 4.0f, dash = font * 0.38f, gap = font * 0.26f;
    for (float lx = origin.x + 4.0f; lx < origin.x + width - 4.0f; lx += dash + gap)
      dl->AddLine(ImVec2(lx, ly), ImVec2(std::min(lx + dash, origin.x + width - 4.0f), ly), Rgba(255, 255, 255, 205),
                  std::max(2.0f, font * 0.1f));
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + height + 6.0f + font * 0.5f));
    ImGui::Dummy(ImVec2(width, 0.0f));
    return;
  }
  // L and R at the ends, the tabs between them, as the mockup: names split by bars. The names in the rows' font when
  // they fit between L and R, else in the smaller text's (the console's first test: P3 and P4 ran off the right).
  const float hint_w = font * 1.6f;
  auto hint = [&](float x, const char* t) {
    const ImVec2 a(x, origin.y + height * 0.14f), b(x + hint_w, origin.y + height * 0.86f);
    dl->AddRect(a, b, U32(kAccentDim), 5.0f, 0, 2.0f);
    const ImVec2 ts = ImGui::CalcTextSize(t);
    dl->AddText(ImVec2(a.x + (hint_w - ts.x) * 0.5f, origin.y + (height - ts.y) * 0.5f), U32(kTextDim), t);
  };
  hint(origin.x, "L");
  hint(origin.x + width - hint_w, "R");
  const float room = width - 2.0f * (hint_w + font * 0.6f);
  ImFont* tab_font = ImGui::GetFont();
  float tab_size = font;
  float sep = font * 1.1f, pad = font * 0.45f;
  auto total_of = [&](ImFont* f, float size, float s) {
    float total = 0.0f;
    for (int i = 0; i < kTabCount; ++i)
      total += f->CalcTextSizeA(size, FLT_MAX, 0.0f, TabName(i).c_str()).x + (i ? s : 0.0f);
    return total;
  };
  if (total_of(tab_font, tab_size, sep) > room) {
    tab_font = g_text_font;
    tab_size = g_text_size;
    sep = tab_size * 1.1f;
    pad = tab_size * 0.45f;
  }
  const float total = total_of(tab_font, tab_size, sep);
  float x = origin.x + hint_w + font * 0.6f + std::max(0.0f, (room - total) * 0.5f);
  for (int i = 0; i < kTabCount; ++i) {
    if (i) {
      const ImVec2 bar(x + sep * 0.5f, origin.y + height * 0.22f);
      dl->AddLine(bar, ImVec2(bar.x, origin.y + height * 0.78f), U32(kAccentDim), 2.0f);
      x += sep;
    }
    const std::string name = TabName(i);
    const ImVec2 ts = tab_font->CalcTextSizeA(tab_size, FLT_MAX, 0.0f, name.c_str());
    const ImVec2 a(x - pad, origin.y + height * 0.1f), b(x + ts.x + pad, origin.y + height * 0.9f);
    ImGui::SetCursorScreenPos(a);
    ImGui::PushID(i);
    ImGui::InvisibleButton("##tab", ImVec2(b.x - a.x, b.y - a.y));
    if (ImGui::IsItemClicked() && state_ == State::kOpen && tab_ != i) {
      tab_ = i;
      scroll_to_row_ = true;
    }
    ImGui::PopID();
    if (i == tab_)
      dl->AddRectFilled(a, b, U32(kAccent), 6.0f);
    dl->AddText(tab_font, tab_size, ImVec2(x, origin.y + (height - ts.y) * 0.5f),
                i == tab_ ? U32(kBlack, 1.0f / kBlack.w) : U32(kText), name.c_str());
    x += ts.x;
  }
  // The thick line under the tabs (with Rainbow, the hues along it, turning).
  if (g_rainbow) {
    constexpr int kParts = 12;
    const float x0 = origin.x - 4.0f, w = width + 8.0f;
    for (int i = 0; i < kParts; ++i) {
      const ImU32 c0 = U32(Hue(g_rainbow_hue + float(i) / kParts)), c1 = U32(Hue(g_rainbow_hue + float(i + 1) / kParts));
      dl->AddRectFilledMultiColor(ImVec2(x0 + w * i / kParts, origin.y + height + 2.0f),
                                  ImVec2(x0 + w * (i + 1) / kParts, origin.y + height + 6.0f), c0, c1, c1, c0);
    }
  } else {
    dl->AddRectFilled(ImVec2(origin.x - 4.0f, origin.y + height + 2.0f),
                      ImVec2(origin.x + width + 4.0f, origin.y + height + 6.0f), U32(kAccent));
  }
  ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + height + 6.0f + font * 0.5f));
  ImGui::Dummy(ImVec2(width, 0.0f));
}

void GameMenuDialog::DrawSettingsRows(const std::vector<Setting*>& rows, bool controls, int player) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float width = ImGui::GetContentRegionAvail().x;
  const float font = ImGui::GetFontSize();
  const float pad = font * 0.7f;
  const float value_x = width * 0.52f;
  const float value_w = width - value_x - pad;
  const float arrow_w = font * 1.6f;
  const bool by_position = rex::cvar::GetFlagByName("input_xbox_layout") == "true";
  int& selected = row_[tab_];
  for (size_t i = 0; i < rows.size(); ++i) {
    Setting& s = *rows[i];
    const bool sel = int(i) == selected;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(int(i));
    ImGui::InvisibleButton("##row", ImVec2(width, row_height_));
    if (ImGui::IsItemClicked() && state_ == State::kOpen) {
      const float mx = ImGui::GetIO().MousePos.x - p.x;
      if (s.key != kResetKey && mx >= value_x && mx < value_x + arrow_w)
        Change(s, -1);
      else if (mx >= value_x + value_w - arrow_w || (sel && mx >= value_x) || s.key == kResetKey)
        Change(s, +1);
      selected = int(i);
    }
    if (sel && scroll_to_row_) {
      // Whole rows: the chosen one in the middle where the list allows.
      const int visible = std::max(1, int(ImGui::GetWindowHeight() / row_height_ + 0.01f));
      const int first = std::clamp(int(i) - visible / 2, 0, std::max(0, int(rows.size()) - visible));
      ImGui::SetScrollY(float(first) * row_height_);
      scroll_to_row_ = false;
    }
    ImGui::PopID();
    if (g_felt) {
      // naughty-bear-nx: the first port's rows. The chosen one on a darker band with a star, its name in gold; the value
      // on a pill (green for On, dark for Off, blue for the rest); on the chosen row the gold arrows beside the pill
      // and a dot for each value under it; a change gives the pill a bump and nudges the arrow of the way it went.
      std::string value;
      if (s.key == kResetKey) {
        value = s.choices[0].label;
      } else if (s.value < 0) {
        value = s.custom;
      } else if (controls && s.value == 0) {
        const XboxButton& xb = kXboxButtons[i < std::size(kXboxButtons) ? i : 0];
        value = TrS(C_DEFAULT_OF, ButtonName(by_position ? xb.by_position : xb.by_letter).c_str());
      } else {
        value = s.choices[size_t(s.value)].label;
      }
      const std::string raw = s.value >= 0 && size_t(s.value) < s.choices.size() ? s.choices[size_t(s.value)].raw : "";
      const bool pending = s.restart && s.value != s.running;
      const bool warn = s.key == "four_core_mode" && s.value != s.default_choice;
      const size_t n = s.choices.size();
      const bool arrows = sel && s.key != kResetKey;
      const bool dots = arrows && n > 1 && n <= 12;
      const float rh = row_height_, cy = p.y + rh * 0.5f;
      if (sel) {
        dl->AddRectFilled(ImVec2(p.x, p.y + 1.0f), ImVec2(p.x + width, p.y + rh - 1.0f), Rgba(0, 0, 0, 36), rh * 0.36f);
        FeltStar(dl, ImVec2(p.x + font * 0.62f, cy), font * 0.78f, 0.0f, Rgba(255, 224, 102));
      }
      const float name_x = p.x + font * (sel ? 1.25f : 0.55f);
      FeltText(dl, ImGui::GetFont(), font, ImVec2(name_x, cy - font * 0.55f),
               sel ? Rgba(255, 224, 102) : Rgba(255, 255, 255), s.label.c_str());
      if (s.restart) {
        const float lw = ImGui::CalcTextSize(s.label.c_str()).x;
        FeltText(dl, ImGui::GetFont(), font, ImVec2(name_x + lw + font * 0.12f, cy - font * 0.55f), Rgba(255, 224, 102),
                 "*");
      }
      float bump = 0.0f;
      if (bumped_ == &s && bumped_at_ >= 0.0) {
        const double bt = (ImGui::GetTime() - bumped_at_) / 0.18;
        if (bt >= 0.0 && bt < 1.0)
          bump = float(std::sin(bt * 3.14159265));
      }
      const float ts = g_text_size;
      const ImVec2 m = g_text_font->CalcTextSizeA(ts, FLT_MAX, 0.0f, value.c_str());
      const float pill_h = ts * 1.3f, pill_w = m.x + ts * 1.35f;
      const float right = p.x + width - font * 1.15f, left = right - pill_w;
      const float top = cy - pill_h * 0.5f - (dots ? ts * 0.22f : 0.0f);
      ImU32 pill = Rgba(58, 127, 184);
      if (warn)
        pill = Rgba(214, 120, 34);
      else if (pending)
        pill = Rgba(196, 140, 40);
      else if (raw == "true")
        pill = Rgba(92, 174, 60);
      else if (raw == "false")
        pill = Rgba(0, 0, 0, 64);
      const float bx = 3.0f * bump * ts / 19.0f, by = 2.0f * bump * ts / 19.0f;
      dl->AddRectFilled(ImVec2(left - bx, top - by), ImVec2(right + bx, top + pill_h + by), pill, pill_h * 0.5f + by);
      dl->AddText(g_text_font, ts, ImVec2(left + (pill_w - m.x) * 0.5f, top + (pill_h - m.y) * 0.5f),
                  Rgba(255, 255, 255), value.c_str());
      if (pending) {
        const char* tag = Tr(F_NEXT);
        const ImVec2 tsz = g_text_font->CalcTextSizeA(ts * 0.85f, FLT_MAX, 0.0f, tag);
        FeltText(dl, g_text_font, ts * 0.85f, ImVec2(left - font * 1.0f - tsz.x, cy - tsz.y * 0.5f),
                 Rgba(255, 240, 170), tag);
      }
      if (arrows) {
        const ImU32 gold = Rgba(255, 200, 60), lit = Rgba(255, 240, 170);
        const float ch = pill_h * 0.8f, mid = top + pill_h * 0.5f;
        const float nudge_l = bump_dir_ < 0 ? bump * ts * 0.26f : 0.0f, nudge_r = bump_dir_ > 0 ? bump * ts * 0.26f : 0.0f;
        FeltChevron(dl, ImVec2(left - ts * 0.8f - nudge_l, mid), -1.0f, ch, nudge_l > 0.0f ? lit : gold);
        FeltChevron(dl, ImVec2(right + ts * 0.8f + nudge_r, mid), 1.0f, ch, nudge_r > 0.0f ? lit : gold);
      }
      if (dots) {
        const float gap = ts * 0.6f, dy = top + pill_h + ts * 0.36f;
        const float x0 = left + pill_w * 0.5f - gap * float(n - 1) * 0.5f;
        for (size_t c = 0; c < n; ++c) {
          const bool on = int(c) == s.value;
          const ImVec2 at(x0 + gap * float(c), dy);
          dl->AddCircleFilled(ImVec2(at.x, at.y + 1.0f), ts * 0.16f, Rgba(0, 0, 0, 50), 10);
          dl->AddCircleFilled(at, ts * (on ? 0.18f : 0.14f), on ? Rgba(255, 224, 102) : Rgba(255, 255, 255, 120), 10);
        }
      }
      continue;
    }
    // The row: a band and a bar for the chosen one, a thin line under the others.
    const ImVec2 a(p.x, p.y + 2.0f), b(p.x + width, p.y + row_height_ - 2.0f);
    if (sel) {
      dl->AddRectFilled(a, b, U32(kAccentDark), 6.0f);
      dl->AddRectFilled(a, ImVec2(a.x + 5.0f, b.y), U32(kAccent), 2.0f);
    } else {
      dl->AddLine(ImVec2(a.x + pad, b.y + 1.0f), ImVec2(b.x - pad, b.y + 1.0f), U32(kAccentDim, 0.35f), 1.0f);
    }
    const float ty = p.y + (row_height_ - font) * 0.5f;
    std::string label = s.label;
    dl->AddText(ImVec2(p.x + pad * 1.6f, ty), U32(sel ? kText : kTextDim), label.c_str());
    if (s.restart) {
      const float lw = ImGui::CalcTextSize(label.c_str()).x;
      dl->AddText(ImVec2(p.x + pad * 1.6f + lw + font * 0.15f, ty), U32(kAccent), "*");
    }
    // The value, between its arrows.
    std::string value;
    if (s.key == kResetKey) {
      value = s.choices[0].label;
    } else if (s.value < 0) {
      value = s.custom;
    } else if (controls && s.value == 0) {
      // "Default (B)": the Switch button the layout gives this Xbox button.
      const XboxButton& xb = kXboxButtons[i < std::size(kXboxButtons) ? i : 0];
      value = TrS(C_DEFAULT_OF, ButtonName(by_position ? xb.by_position : xb.by_letter).c_str());
    } else {
      value = s.choices[size_t(s.value)].label;
    }
    const bool pending = s.restart && s.value != s.running;
    const bool warn = s.key == "four_core_mode" && s.value != s.default_choice;  // Off: the warning's colour
    const ImVec2 vs = ImGui::CalcTextSize(value.c_str());
    const float vx = p.x + value_x + (value_w - vs.x) * 0.5f;
    // naughty-bear-nx: the chosen row's value a little up, for its dots under it
    const bool dots = sel && s.key != kResetKey && s.choices.size() > 1 && s.choices.size() <= 12;
    const float vy = dots ? ty - font * 0.14f : ty;
    dl->AddText(ImVec2(vx, vy), U32(warn ? kWarn : pending ? kPending : (sel ? kAccent : kText)), value.c_str());
    if (sel && s.key != kResetKey) {
      // naughty-bear-nx (2026-12-19, the user: "we can swap values but there no indicators for changing", in the game's
      // style): the arrow of the way a change went is nudged out for 0.18 s, and a dot for each value sits under the
      // value (the one shown filled), as the game's own selectors.
      float push_l = 0.0f, push_r = 0.0f;
      if (bumped_ == &s && bumped_at_ >= 0.0) {
        const double t = (ImGui::GetTime() - bumped_at_) / 0.18;
        if (t >= 0.0 && t < 1.0) {
          const float out = float(std::sin(t * 3.14159265)) * font * 0.28f;
          (bump_dir_ < 0 ? push_l : push_r) = out;
        }
      }
      const float cy = vy + font * 0.5f;
      const float h = font * 0.32f;
      const float lx = p.x + value_x + arrow_w * 0.35f - push_l, rx = p.x + value_x + value_w - arrow_w * 0.35f + push_r;
      dl->AddTriangleFilled(ImVec2(lx, cy), ImVec2(lx + h * 1.3f, cy - h), ImVec2(lx + h * 1.3f, cy + h), U32(kAccent));
      dl->AddTriangleFilled(ImVec2(rx, cy), ImVec2(rx - h * 1.3f, cy - h), ImVec2(rx - h * 1.3f, cy + h), U32(kAccent));
      const size_t n = s.choices.size();
      if (n > 1 && n <= 12) {
        const float gap = font * 0.5f, dy = p.y + row_height_ - font * 0.32f;
        const float x0 = p.x + value_x + value_w * 0.5f - gap * float(n - 1) * 0.5f;
        for (size_t c = 0; c < n; ++c) {
          const bool on = int(c) == s.value;
          dl->AddCircleFilled(ImVec2(x0 + gap * float(c), dy), on ? font * 0.14f : font * 0.1f,
                              on ? U32(kAccent) : U32(kAccentDim), 12);
        }
      }
    }
    if (pending) {
      const char* tag = Tr(F_NEXT);
      const ImVec2 tsz = TextSize(tag);
      const float tx = std::min(vx + vs.x + font * 0.6f, p.x + width - tsz.x - pad);
      dl->AddText(g_text_font, g_text_size, ImVec2(tx, ty + (font - g_text_size) * 0.7f), U32(kPending, 0.85f), tag);
    }
  }
  (void)player;
}

void GameMenuDialog::DrawAchievements() {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float width = ImGui::GetContentRegionAvail().x;
  const float font = ImGui::GetFontSize();
  const float pad = font * 0.7f;
  rex::system::AchievementManager* manager = Achievements();
  if (!manager) {
    ImGui::TextColored(kTextDim, "%s", Tr(A_NOT_LOADED));
    return;
  }
  if (!icons_) {
    rex::ui::ImmediateDrawer* immediate = immediate_drawer_ ? immediate_drawer_() : nullptr;
    rex::Runtime* runtime = runtime_ ? runtime_() : nullptr;
    if (immediate && runtime)
      icons_ = std::make_unique<rex::ui::AchievementIconCache>(immediate, runtime);
  }
  const auto list = manager->ListAchievements();
  int unlocked = 0, earned = 0, total = 0;
  for (const auto& a : list) {
    total += int(a.gamerscore);
    if (manager->IsUnlocked(a.id)) {
      ++unlocked;
      earned += int(a.gamerscore);
    }
  }
  if (list.empty()) {
    ImGui::TextColored(kTextDim, "%s", Tr(A_NONE));
    return;
  }
  // The summary and its bar.
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    char line[96];
    std::snprintf(line, sizeof(line), "%s", TrDD(A_UNLOCKED_OF, unlocked, int(list.size())).c_str());
    dl->AddText(ImVec2(p.x + pad, p.y), U32(kText), line);
    std::snprintf(line, sizeof(line), "%dG / %dG", earned, total);
    const float gw = ImGui::CalcTextSize(line).x;
    dl->AddText(ImVec2(p.x + width - pad - gw, p.y), U32(kAccent), line);
    const float by = p.y + font * 1.35f, bh = font * 0.32f;
    dl->AddRectFilled(ImVec2(p.x + pad, by), ImVec2(p.x + width - pad, by + bh), U32(kAccentDark), bh * 0.5f);
    const float frac = float(unlocked) / float(list.size());
    if (frac > 0.0f)
      dl->AddRectFilled(ImVec2(p.x + pad, by), ImVec2(p.x + pad + (width - 2.0f * pad) * frac, by + bh), U32(kAccent),
                        bh * 0.5f);
    ImGui::Dummy(ImVec2(width, font * 2.1f));
  }
  const float row_h = font * 2.9f;
  const float icon = row_h - font * 0.6f;
  int& selected = row_[tab_];
  ImGui::BeginChild("##ach", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);
  ImDrawList* cl = ImGui::GetWindowDrawList();
  const float cw = ImGui::GetContentRegionAvail().x;
  for (size_t i = 0; i < list.size(); ++i) {
    const auto& a = list[i];
    const bool got = manager->IsUnlocked(a.id);
    const bool sel = int(i) == selected;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(int(i));
    ImGui::InvisibleButton("##a", ImVec2(cw, row_h));
    if (ImGui::IsItemClicked() && state_ == State::kOpen)
      selected = int(i);
    if (sel && scroll_to_row_) {
      const int visible = std::max(1, int(ImGui::GetWindowHeight() / row_h + 0.01f));
      const int first = std::clamp(int(i) - visible / 2, 0, std::max(0, int(list.size()) - visible));
      ImGui::SetScrollY(float(first) * row_h);
      scroll_to_row_ = false;
    }
    ImGui::PopID();
    const ImVec2 ra(p.x, p.y + 2.0f), rb(p.x + cw, p.y + row_h - 2.0f);
    if (sel) {
      cl->AddRectFilled(ra, rb, U32(kAccentDark), 6.0f);
      cl->AddRectFilled(ra, ImVec2(ra.x + 5.0f, rb.y), U32(kAccent), 2.0f);
    } else if (got) {
      cl->AddRectFilled(ra, rb, U32(kPanel), 6.0f);
    }
    // The game's own image (its default.xex's), dimmed while locked.
    const ImVec2 ia(p.x + pad * 1.4f, p.y + (row_h - icon) * 0.5f), ib(ia.x + icon, ia.y + icon);
    rex::ui::ImmediateTexture* tex = icons_ ? icons_->GetIcon(a) : nullptr;
    if (tex)
      cl->AddImage(reinterpret_cast<ImTextureID>(tex), ia, ib, ImVec2(0, 0), ImVec2(1, 1),
                   got ? IM_COL32_WHITE : IM_COL32(90, 110, 95, 255));
    else
      cl->AddRect(ia, ib, U32(kAccentDim), 4.0f, 0, 2.0f);
    cl->AddRect(ia, ib, U32(got ? kAccent : kAccentDim), 4.0f, 0, got ? 2.0f : 1.0f);
    const float tx = ib.x + pad;
    const float text_w = p.x + cw - pad - tx;
    char score[16];
    std::snprintf(score, sizeof(score), "%uG", a.gamerscore);
    const float sw = ImGui::CalcTextSize(score).x;
    cl->AddText(ImVec2(p.x + cw - pad - sw, p.y + font * 0.35f), U32(got ? kAccent : kTextDim), score);
    cl->AddText(ImVec2(tx, p.y + font * 0.35f), U32(got ? kText : kTextDim), a.label.c_str());
    const std::string& desc = got ? a.description : a.unachieved_description;
    const char* tag = got ? Tr(A_UNLOCKED) : nullptr;
    const float tw = tag ? TextSize(tag).x + pad : 0.0f;
    cl->AddText(g_text_font, g_text_size, ImVec2(tx, p.y + font * 1.55f), U32(kTextDim, got ? 1.0f : 0.8f), desc.c_str(),
                nullptr, text_w - tw);
    if (tag)
      cl->AddText(g_text_font, g_text_size, ImVec2(p.x + cw - pad - TextSize(tag).x, p.y + font * 1.55f), U32(kAccent), tag);
  }
  ImGui::EndChild();
}

namespace {
// The footer's texts, in the menu's language.
#define kNote Tr(F_NOTE)
#define kKeysList Tr(F_KEYS)
#define kKeysScroll Tr(F_KEYS_SCROLL)
}  // namespace

// The chosen row's help (and whether it is the four-core warning).
static const std::string* HelpOf(const std::vector<GameMenuDialog::Setting*>& rows, int row, bool* warning) {
  if (warning)
    *warning = false;
  if (row < 0 || size_t(row) >= rows.size())
    return nullptr;
  if (warning)
    *warning = rows[size_t(row)]->key == "four_core_mode";
  return &rows[size_t(row)]->help;
}

// The footer: the chosen row's help, then the * note (the Settings tab) and the buttons, on one line when they fit
// side by side, else on two. Its height is the same on every tab (the window's too): the tallest help of any row, and
// the note's line whether shown or not. Little padding (the user: "get rid of some white space at the bottom").
float GameMenuDialog::FooterHeight(float width) const {
  const float font = ImGui::GetFontSize();
  const float line = g_text_size * 1.3f;
  float help_h = line;
  auto taller = [&](const std::vector<Setting>& rows) {
    for (const Setting& s : rows)
      if (!s.help.empty())
        help_h = std::max(help_h, TextSize(s.help.c_str(), width - font * 0.6f).y + g_text_size * 0.3f);
  };
  taller(settings_);
  taller(controls_[0]);
  const bool one_line = g_felt || TextSize(kNote).x + TextSize(kKeysList).x + font * 1.5f <= width;
  return font * 0.55f + help_h + line * (one_line ? 1.0f : 2.0f) + (g_felt ? line * 0.35f : 0.0f);
}

float GameMenuDialog::FooterKeysHeight() const {
  return ImGui::GetFontSize() * 0.55f + g_text_size * 1.3f;
}

void GameMenuDialog::DrawFooter(float height) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float width = ImGui::GetContentRegionAvail().x;
  const float font = ImGui::GetFontSize();
  const float line = g_text_size * 1.3f;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  // naughty-bear-nx (2026-12-21, the user: the note looked bogus with nothing to restart for): the * note only once a
  // setting read at start has been changed.
  bool restart_pending = false;
  for (const Setting& s : settings_)
    restart_pending = restart_pending || (s.restart && s.value != s.running);
  if (g_felt) {
    // naughty-bear-nx: stitches, the help in the first port's pale pink, the * note, and the buttons as the game's
    // prompts: Change (the D-pad's left and right, and A), Back (B).
    const float dash = font * 0.38f, gap = font * 0.26f, ly = p.y + font * 0.2f;
    for (float lx = p.x + 4.0f; lx < p.x + width - 4.0f; lx += dash + gap)
      dl->AddLine(ImVec2(lx, ly), ImVec2(std::min(lx + dash, p.x + width - 4.0f), ly), Rgba(255, 255, 255, 205),
                  std::max(2.0f, font * 0.1f));
    bool warning = false;
    const std::string* help = HelpOf(TabRows(tab_), row_[tab_], &warning);
    if (help && !help->empty())
      FeltText(dl, g_text_font, g_text_size, ImVec2(p.x + font * 0.3f, p.y + font * 0.45f),
               warning ? Rgba(255, 214, 120) : Rgba(255, 233, 227), help->c_str(), width - font * 0.6f, false);
    const float cy = p.y + height - line * 0.5f, ball = g_text_size * 0.68f;
    if (tab_ == kGame && restart_pending)
      FeltText(dl, g_text_font, g_text_size, ImVec2(p.x + font * 0.3f, cy - g_text_size * 0.6f), Rgba(255, 224, 102), kNote);
    const char* change = "Change";
    const char* back = "Back";
    const float cw = TextSize(change).x, bw = TextSize(back).x;
    float x = p.x + width - font * 0.3f - (tab_ == kAchievements ? 0.0f : cw + 8.0f + 4.0f * ball + 6.0f + font * 0.9f) -
              (bw + 8.0f + 2.0f * ball);
    if (tab_ != kAchievements) {
      FeltText(dl, g_text_font, g_text_size, ImVec2(x, cy - g_text_size * 0.6f), Rgba(255, 255, 255), change);
      x += cw + 8.0f;
      FeltDPad(dl, ImVec2(x + ball, cy), ball);
      x += 2.0f * ball + 6.0f;
      FeltButton(dl, ImVec2(x + ball, cy), ball, "A", Rgba(76, 175, 58), g_text_font, g_text_size * 0.85f);
      x += 2.0f * ball + font * 0.9f;
    }
    FeltText(dl, g_text_font, g_text_size, ImVec2(x, cy - g_text_size * 0.6f), Rgba(255, 255, 255), back);
    x += bw + 8.0f;
    FeltButton(dl, ImVec2(x + ball, cy), ball, "B", Rgba(217, 58, 43), g_text_font, g_text_size * 0.85f);
    ImGui::Dummy(ImVec2(width, height));
    return;
  }
  dl->AddLine(ImVec2(p.x - 4.0f, p.y + font * 0.2f), ImVec2(p.x + width + 4.0f, p.y + font * 0.2f), U32(kAccentDim), 2.0f);
  bool warning = false;
  const std::string* help = HelpOf(TabRows(tab_), row_[tab_], &warning);
  if (help && !help->empty())
    dl->AddText(g_text_font, g_text_size, ImVec2(p.x + font * 0.3f, p.y + font * 0.45f),
                U32(warning ? kWarn : kTextDim), help->c_str(), nullptr, width - font * 0.6f);
  // The * note and the buttons, at the bottom.
  const char* keys = tab_ == kAchievements ? kKeysScroll : kKeysList;
  const bool note = tab_ == kGame && restart_pending;
  const bool one_line = TextSize(kNote).x + TextSize(kKeysList).x + font * 1.5f <= width;
  const float keys_y = p.y + height - line + (line - g_text_size) * 0.5f;
  dl->AddText(g_text_font, g_text_size, ImVec2(p.x + width - TextSize(keys).x - font * 0.3f, keys_y), U32(kTextDim),
              keys);
  if (note)
    dl->AddText(g_text_font, g_text_size, ImVec2(p.x + font * 0.3f, one_line ? keys_y : keys_y - line), U32(kAccent),
                kNote);
  ImGui::Dummy(ImVec2(width, height));
}

}  // namespace blur
