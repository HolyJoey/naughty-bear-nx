// The loading screen as pixels, without anything of the Switch in it, so that tests/loading can draw it on the PC.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <imstb_truetype.h>

namespace nx {

constexpr int kScreenWidth = 1280, kScreenHeight = 720;

class LoadingImage {
public:
    // The background of the game's own Xbox 360 dashboard theme, from the player's copy. Without it the screen is black.
    bool LoadArt(const char* nxeart_path);
    bool SetFont(const void* ttf);

    // `seconds` moves the indicator. With `note` there is nothing to wait for: the note is shown in its place.
    void Draw(uint32_t* pixels, size_t pixels_per_row, double seconds, const std::string& note, const std::string& details) const;

private:
    struct Target {
        uint32_t* pixels;
        size_t stride;
    };
    void Text(Target target, float x, float y, float size, const std::string& text) const;
    float TextWidth(float size, const std::string& text) const;

    std::vector<uint32_t> art_;
    stbtt_fontinfo font_{};
    bool has_font_ = false;
};

} // namespace nx
