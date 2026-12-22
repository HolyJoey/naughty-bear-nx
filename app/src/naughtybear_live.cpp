// naughty-bear-nx (2026-12-19, from the main project's nx/src/hooks.cpp and port_menu.cpp): the port has no Xbox LIVE,
// so its messages are hidden, always (the user: "just always on in background", no setting):
//   - "Not connected to Xbox LIVE" (the HUD and the menus) and the leaderboard sign-in text become spaces where the game
//     unpacks its packages, so every length and place in the game's text tables stays the same;
//   - the prompt "You must be signed in to Xbox LIVE if you want your score to be saved to the leaderboards.", shown
//     before each episode to a player signed in on the console only, is answered: it has one answer, OK (A);
//   - choosing Multiplayer or Leaderboards, which are online only, says that they aren't available in this port.
// The three game functions are the same as in the main project (the same default.xex).

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/input/input.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

// naughty-bear-nx (2026-12-20, the user: the camera turns too fast): the right stick's speed in percent, read live.
REXCVAR_DEFINE_INT32(nb_camera_speed, 100, "Input",
                     "How fast the right stick turns the camera, in percent of the game's own (25 to 150; 100: "
                     "unchanged). Scales the stick the game reads")
    .range(25, 150);

namespace {

struct LiveText {
  const char* text;
  std::array<uint8_t, 256> bytes;  // UTF-16BE, as the game keeps its texts
  size_t length;
};

constexpr LiveText MakeLiveText(const char* text) {
  LiveText t{text, {}, 0};
  for (const char* c = text; *c; c++) {
    t.bytes[t.length++] = 0;
    t.bytes[t.length++] = static_cast<uint8_t>(*c);
  }
  return t;
}

constexpr LiveText kLiveTexts[] = {
    MakeLiveText("Not connected to Xbox LIVE"),
    MakeLiveText("You must be signed in to Xbox LIVE if you want your score to be saved to the leaderboards."),
};

// Spaces in place of the texts in a piece the game has just unpacked; from a little before it (before bytes of the
// last piece, when this one follows it) for a text split between two pieces.
void HideLiveTexts(uint8_t* data, uint32_t size, uint32_t before) {
  uint8_t* const lo = data - std::min<uint32_t>(before, 256);
  uint8_t* const hi = data + size;
  for (const LiveText& t : kLiveTexts) {
    uint8_t* from = lo;
    while (true) {
      uint8_t* found = std::search(from, hi, t.bytes.data(), t.bytes.data() + t.length);
      if (found == hi)
        break;
      for (size_t i = 0; i < t.length; i += 2) {
        found[i] = 0;
        found[i + 1] = ' ';
      }
      REXLOG_INFO("naughty bear: hid \"{}\"", t.text);
      from = found + t.length;
    }
  }
  // 2026-12-21: texts replaced; first the main menu's entry, renamed in each of the game's languages (Japanese uses the English), only where
  // its text is the whole string (a 32-bit length before it, with the zero), spaces after it so the table's lengths
  // stay. Choosing it opens the port menu (OnTextKey).
  struct Rename {
    const char16_t* from;
    const char16_t* to;  // no longer than `from`
  };
  static constexpr Rename kRenames[] = {
      {u"Downloadable Content", u"Port options"},
      {u"Contenu T\u00e9l\u00e9chargeable", u"Options du portage"},
      {u"Inhalte zum Herunterladen", u"Port-Optionen"},
      {u"Contenuto scaricabile", u"Opzioni del port"},
      {u"Descarga de contenido", u"Opciones del port"},
      {u"Descarga de contenido ", u"Opciones del port"},
      // 2026-12-22 (the user): the game's multiplayer is online only, so choosing it says so instead of asking for a
      // sign-in to Xbox LIVE
      {u"You must be signed-in to Xbox LIVE to be Naughty with other players.",
       u"Online multiplayer isn't available in this port."},
      {u"Vous devez \u00eatre enregistr\u00e9 au Xbox LIVE pour \u00eatre m\u00e9chant avec d'autres joueurs.",
       u"Le multijoueur en ligne n'est pas disponible dans ce portage."},
      {u"Du musst bei Xbox LIVE angemeldet sein, um zu anderen Spielern gemein sein zu k\u00f6nnen.",
       u"Der Online-Mehrspielermodus ist in diesem Port nicht verf\u00fcgbar."},
      {u"Devi essere connesso a Xbox LIVE per essere pestifero con gli altri giocatori.",
       u"Il multiplayer online non \u00e8 disponibile in questo port."},
      {u"Tienes que iniciar sesi\u00f3n en Xbox LIVE para jugar como Naughty.",
       u"El multijugador online no est\u00e1 disponible en este port."},
      // and the leaderboards, online too
      {u"You need to be signed into Xbox LIVE to access the leaderboards.",
       u"Online leaderboards aren't available in this port."},
      {u"Vous devez \u00eatre enregistr\u00e9 comme membre du Xbox LIVE pour acc\u00e9der aux classements.",
       u"Les classements en ligne ne sont pas disponibles dans ce portage."},
      {u"Du musst bei Xbox LIVE angemeldet sein, um auf die Bestenlisten zugreifen zu k\u00f6nnen.",
       u"Die Online-Bestenlisten sind in diesem Port nicht verf\u00fcgbar."},
      {u"Devi essere connesso a Xbox LIVE per poter accedere alle classifiche.",
       u"Le classifiche online non sono disponibili in questo port."},
      {u"Debes iniciar sesi\u00f3n en Xbox LIVE para acceder a los marcadores.",
       u"Los marcadores online no est\u00e1n disponibles en este port."},
  };
  for (const Rename& r : kRenames) {
    uint8_t pat[2 * 96];
    size_t n = 0;
    for (const char16_t* c = r.from; *c; c++) {
      pat[n++] = uint8_t(*c >> 8);
      pat[n++] = uint8_t(*c);
    }
    const size_t chars = n / 2;
    for (uint8_t* from = lo;;) {
      uint8_t* found = std::search(from, hi, pat, pat + n);
      if (found == hi)
        break;
      if (found - lo >= 4 && found[-4] == 0 && found[-3] == 0 && found[-2] == 0 && found[-1] == chars + 1 &&
          found + n + 2 <= hi && found[n] == 0 && found[n + 1] == 0) {
        // A menu entry starts at its left; a message is centred, so its spaces go half before it
        const size_t length = std::char_traits<char16_t>::length(r.to);
        const size_t before_it = chars > 32 ? (chars - length) / 2 : 0;
        for (size_t i = 0; i < chars; i++) {
          const char16_t c = i >= before_it && i - before_it < length ? r.to[i - before_it] : u' ';
          found[2 * i] = uint8_t(c >> 8);
          found[2 * i + 1] = uint8_t(c);
        }
        REXLOG_INFO("naughty bear: text {} replaced ({} characters)", int(&r - kRenames), chars);
      }
      from = found + n;
    }
  }
}

// The prompt's text key, and when it came up (0: none up)
// present.cpp: the display keeps its last frame while held (3 s at most).
extern "C" void RenutHoldPresentation(int ms);  // 0: let go
extern "C" void NbRequestGameMenu();          // game_menu.cpp
constexpr char kLivePrompt[] = "$$sharedmenu_trc_leaderboards_disclaimer";
std::atomic<int64_t> g_live_prompt_at{0};

int64_t NowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// 2026-12-21 (the user: the main menu's "Downloadable Content" only says to join Xbox LIVE; the Gold Edition has its
// episodes 8 to 10 built in): the entry is "Port options" instead, and choosing it answers the game's Xbox LIVE
// Marketplace message (as the leaderboard prompt) and opens the port menu once that message is gone.
constexpr char kDlcPrompt[] = "$$sharedmenu_trc_downloadable_content_requirements_join";
std::atomic<bool> g_dlc_prompt{false};

bool IsKey(const uint8_t* text, const char* key, size_t size) {  // size: with the terminating zero
  for (size_t i = 0; i < size; i++)
    if (text[2 * i] != 0 || text[2 * i + 1] != static_cast<uint8_t>(key[i]))
      return false;
  return true;
}

// 2026-12-21 (the user: "Port by HolyJoey" on the main menu): whether the game's main menu is up. Its entries' keys are
// set each time it comes up, "Play Game" last; any other screen's key takes it down. A message over it (an Xbox LIVE
// one, the "Port options" entry's) takes it down until the message goes.
std::atomic<bool> g_main_menu{false};
std::atomic<bool> g_main_menu_under_prompt{false};

bool StartsWith(const uint8_t* text, const char* key) {
  for (size_t i = 0; key[i]; i++)
    if (text[2 * i] != 0 || text[2 * i + 1] != static_cast<uint8_t>(key[i]))
      return false;
  return true;
}

void NoteMainMenu(const uint8_t* text) {
  static constexpr char kPlayGame[] = "$$startmenu_playgame";
  if (IsKey(text, kPlayGame, sizeof kPlayGame)) {
    g_main_menu = true;
  } else if (StartsWith(text, "$$sharedmenu_trc_")) {
    if (g_main_menu.exchange(false))
      g_main_menu_under_prompt = true;
  } else if (!StartsWith(text, "$$startmenu_") && !StartsWith(text, "$$pausemenu_select")) {
    g_main_menu = false;
    g_main_menu_under_prompt = false;
  }
}

void OnTextKey(const uint8_t* text) {
  if (text[0] != 0 || text[1] != '$')
    return;
  NoteMainMenu(text);
  const bool dlc = IsKey(text, kDlcPrompt, sizeof kDlcPrompt);
  if (!dlc && !IsKey(text, kLivePrompt, sizeof kLivePrompt))
    return;
  g_dlc_prompt = dlc;
  g_live_prompt_at = NowNs();
  RenutHoldPresentation(3000);  // 2026-12-20: not seen at all, the last frame stays until it is gone
  REXLOG_INFO("naughty bear: answering the Xbox LIVE prompt");
}

// A pressed and let go in turn, a tenth of a second each (the game reads the pad many times a frame), until the game
// takes the prompt away; at most 3 seconds, for a prompt that somehow stays.
constexpr uint16_t kButtonA = 0x1000;  // XINPUT_GAMEPAD_A

[[maybe_unused]] const bool kInstalled = [] {
  rex::input::SetStateFilter([](uint32_t user_index, rex::input::X_INPUT_STATE* state) {
    // 2026-12-20 (the user: the camera turns too fast): the right stick scaled by nb_camera_speed (100: unchanged).
    if (const int32_t pct = REXCVAR_GET(nb_camera_speed); pct != 100) {
      auto scale = [pct](int16_t v) {
        const int32_t s = int32_t(v) * pct / 100;
        return int16_t(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
      };
      state->gamepad.thumb_rx = scale(state->gamepad.thumb_rx);
      state->gamepad.thumb_ry = scale(state->gamepad.thumb_ry);
    }
    const int64_t seen = g_live_prompt_at.load(std::memory_order_relaxed);
    if (user_index != 0 || !seen)
      return;
    const int64_t now = NowNs();
    if (now - seen > 3'000'000'000) {
      g_live_prompt_at = 0;
      RenutHoldPresentation(0);
      return;
    }
    if (((now - seen) / 100'000'000) % 2 == 0) {  // 2026-12-20: down from the first read on
      state->gamepad.buttons = uint16_t(state->gamepad.buttons | kButtonA);
      state->packet_number = state->packet_number + 1;  // a new state: the game reads it as a change
    }
  });
  return true;
}();

}  // namespace

extern "C" bool NbMainMenuShowing() { return g_main_menu.load(std::memory_order_relaxed); }

extern "C" REX_FUNC(__imp__sub_82B63988);
extern "C" REX_FUNC(__imp__sub_829DF6C0);
extern "C" REX_FUNC(__imp__sub_8259BD38);

// Unpacks one piece of a game package (r4 bytes) to where the pointer at r6 points, and moves that pointer on.
// Afterwards the piece's Xbox LIVE texts are hidden.
REX_HOOK_RAW(sub_82B63988) {
  const uint32_t size = ctx.r4.u32;
  const uint32_t where = ctx.r6.u32;
  const uint32_t start = __builtin_bswap32(*reinterpret_cast<const uint32_t*>(base + where));
  __imp__sub_82B63988(ctx, base);
  thread_local uint32_t last_end = 0;  // a piece that follows the last one belongs to the same package
  const uint32_t before = start == last_end ? 256 : 0;
  last_end = start + size;
  HideLiveTexts(base + start, size, before);
}

// Gives the text to show for a UI string: "$$key" becomes the text of that key in the player's language. Called when a
// screen or prompt puts up its texts: the Xbox LIVE prompt is seen here.
REX_HOOK_RAW(sub_829DF6C0) {
  if (ctx.r5.u32)
    OnTextKey(base + ctx.r5.u32);
  __imp__sub_829DF6C0(ctx, base);
}

// The scripts' PopUserPrompt: a prompt has been answered and is going away
REX_HOOK_RAW(sub_8259BD38) {
  if (g_live_prompt_at.exchange(0))
    RenutHoldPresentation(250);  // its fade-out too
  if (g_main_menu_under_prompt.exchange(false))
    g_main_menu = true;
  if (g_dlc_prompt.exchange(false))
    NbRequestGameMenu();  // game_menu.cpp: opens at its next frame
  __imp__sub_8259BD38(ctx, base);
}
