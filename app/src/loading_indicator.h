// naughty-bear-nx (2026-12-19): the "Loading" spinner at the start and while the game stalls (loading_indicator.cpp).
#pragma once

namespace rex::ui {
class ImGuiDrawer;
}

// From RenutApp::OnCreateDialogs.
void RegisterLoadingIndicator(rex::ui::ImGuiDrawer* drawer);
