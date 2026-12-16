// The port's own menu: press − (the 360's Back). It changes a few settings and saves them in naughtybear.toml.
#pragma once

#include <cstdint>

namespace rex {
class SettingsRegistry;
}
namespace rex::ui {
class IUISystem;
}

namespace nx::menu {

void Register(rex::SettingsRegistry& settings); // OnConfigure, before the settings file is read
void Install(rex::ui::IUISystem& ui);           // OnInit

// Player 1's buttons (360 bits), from where the game's input comes from. True while the menu has them: the game then
// gets none.
bool OnButtons(uint16_t buttons);

bool NintendoLayout(); // A and B by their letters instead of their places

// A UI text the game is about to draw (UTF-16BE, guest memory). With the setting on, the prompt that asks to sign in to
// Xbox LIVE for the leaderboards is answered OK for the player: AnswerPrompt gives the button to add to player 1's.
void OnTextKey(const uint8_t* text);
void OnPromptClosed();
uint16_t AnswerPrompt();

// Called with each piece of the game's packages as it is unpacked (guest memory, `size` bytes at `data`; `before` bytes of
// the same package lie just before it). Takes the Xbox LIVE texts out when the setting is on.
void OnUnpacked(uint8_t* data, uint32_t size, uint32_t before);

} // namespace nx::menu

// The scripted pad of the PC build passes its buttons through here
extern "C" bool nxMenuFilter(uint16_t buttons);
extern "C" uint16_t nxAnswerPrompt();

// For the game's hooks (hooks.cpp), which are compiled with the game, without the port's headers
extern "C" void nxOnUnpacked(uint8_t* data, uint32_t size, uint32_t before);
extern "C" void nxOnTextKey(const uint8_t* text);
extern "C" void nxOnPromptClosed();
