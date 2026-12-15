// The port's own menu: press both sticks in. It changes a few settings and saves them in naughtybear.toml.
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

} // namespace nx::menu

// The scripted pad of the PC build passes its buttons through here
extern "C" bool nxMenuFilter(uint16_t buttons);
