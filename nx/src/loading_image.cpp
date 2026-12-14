#include "loading_image.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include <stb_image.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <imstb_truetype.h>

namespace nx {

namespace {

uint32_t BigEndian(const uint8_t* p, int count) {
    uint32_t value = 0;
    for (int i = 0; i < count; i++) value = value << 8 | p[i];
    return value;
}

// nxeart is an STFS package: blocks of 4 KB, with blocks of hashes in between. Takes one file out of it.
std::vector<uint8_t> FileFromPackage(const std::vector<uint8_t>& package, const char* name) {
    constexpr size_t kBlock = 0x1000, kFirst = 0xC000, kPerHashBlock = 170, kEntry = 0x40;
    std::vector<uint8_t> result;
    if (package.size() < kFirst + kBlock || std::memcmp(package.data(), "PIRS", 4)) return result;
    for (size_t at = kFirst; at < kFirst + kBlock; at += kEntry) {
        const uint8_t* entry = &package[at];
        const size_t length = entry[0x28] & 0x3F;
        if (length != std::strlen(name) || std::memcmp(entry, name, length)) continue;
        const size_t first = entry[0x2F] | entry[0x30] << 8 | entry[0x31] << 16;
        const size_t size = BigEndian(entry + 0x34, 4);
        if (size > package.size()) return result;
        for (size_t block = first; result.size() < size; block++) {
            // One hash block per 170, and one of the next level before the second of them
            const size_t hashes = block / kPerHashBlock + (block >= kPerHashBlock ? 1 : 0);
            const size_t start = kFirst + (block + hashes) * kBlock;
            const size_t count = std::min(kBlock, size - result.size());
            if (start + count > package.size()) return {};
            result.insert(result.end(), package.begin() + start, package.begin() + start + count);
        }
        return result;
    }
    return result;
}

void Blend(uint32_t& pixel, uint32_t color, float alpha) {
    const uint32_t a = static_cast<uint32_t>(std::clamp(alpha, 0.0f, 1.0f) * 256);
    uint32_t result = 0xFF000000;
    for (int shift = 0; shift < 24; shift += 8) {
        const uint32_t from = pixel >> shift & 0xFF, to = color >> shift & 0xFF;
        result |= ((from * (256 - a) + to * a) >> 8) << shift;
    }
    pixel = result;
}

} // namespace

bool LoadingImage::LoadArt(const char* nxeart_path) {
    std::vector<uint8_t> package;
    if (FILE* file = std::fopen(nxeart_path, "rb")) {
        std::fseek(file, 0, SEEK_END);
        const long size = std::ftell(file);
        std::fseek(file, 0, SEEK_SET);
        if (size > 0 && size < 0x1000000) package.resize(static_cast<size_t>(size));
        if (std::fread(package.data(), 1, package.size(), file) != package.size()) package.clear();
        std::fclose(file);
    }
    const std::vector<uint8_t> jpeg = FileFromPackage(package, "nxebg.jpg");
    int width = 0, height = 0, channels = 0;
    stbi_uc* image = jpeg.empty() ? nullptr
                                  : stbi_load_from_memory(jpeg.data(), static_cast<int>(jpeg.size()), &width, &height, &channels, 4);
    if (!image) return false;

    // Smooth scaling to the size of the screen
    std::vector<uint32_t> art(kScreenWidth * kScreenHeight);
    for (int y = 0; y < kScreenHeight; y++) {
        const float sy = std::max(0.0f, (y + 0.5f) * height / kScreenHeight - 0.5f);
        const int y0 = static_cast<int>(sy), y1 = std::min(y0 + 1, height - 1);
        for (int x = 0; x < kScreenWidth; x++) {
            const float sx = std::max(0.0f, (x + 0.5f) * width / kScreenWidth - 0.5f);
            const int x0 = static_cast<int>(sx), x1 = std::min(x0 + 1, width - 1);
            const float fx = sx - x0, fy = sy - y0;
            uint32_t pixel = 0xFF000000;
            for (int c = 0; c < 3; c++) {
                const auto at = [&](int px, int py) { return static_cast<float>(image[(static_cast<size_t>(py) * width + px) * 4 + c]); };
                const float top = at(x0, y0) * (1 - fx) + at(x1, y0) * fx, bottom = at(x0, y1) * (1 - fx) + at(x1, y1) * fx;
                pixel |= static_cast<uint32_t>(top * (1 - fy) + bottom * fy + 0.5f) << (c * 8);
            }
            art[static_cast<size_t>(y) * kScreenWidth + x] = pixel;
        }
    }
    stbi_image_free(image);
    // Darker towards the bottom, where the text is
    for (int y = kScreenHeight - 200; y < kScreenHeight; y++)
        for (int x = 0; x < kScreenWidth; x++)
            Blend(art[static_cast<size_t>(y) * kScreenWidth + x], 0, 0.8f * (y - (kScreenHeight - 200)) / 200);
    art_ = std::move(art);
    return true;
}

bool LoadingImage::SetFont(const void* ttf) {
    const auto* data = static_cast<const unsigned char*>(ttf);
    has_font_ = data && stbtt_InitFont(&font_, data, stbtt_GetFontOffsetForIndex(data, 0));
    return has_font_;
}

float LoadingImage::TextWidth(float size, const std::string& text) const {
    if (!has_font_) return 0;
    const float scale = stbtt_ScaleForPixelHeight(&font_, size);
    float width = 0;
    for (unsigned char c : text) {
        int advance = 0, bearing = 0;
        stbtt_GetCodepointHMetrics(&font_, c, &advance, &bearing);
        width += advance * scale;
    }
    return width;
}

void LoadingImage::Text(Target target, float x, float y, float size, const std::string& text) const {
    if (!has_font_) return;
    const float scale = stbtt_ScaleForPixelHeight(&font_, size);
    for (unsigned char c : text) {
        int width = 0, height = 0, left = 0, top = 0, advance = 0, bearing = 0;
        unsigned char* glyph = stbtt_GetCodepointBitmap(&font_, scale, scale, c, &width, &height, &left, &top);
        for (int gy = 0; gy < height; gy++)
            for (int gx = 0; gx < width; gx++) {
                const int px = static_cast<int>(x) + left + gx, py = static_cast<int>(y) + top + gy;
                if (px < 0 || py < 0 || px >= kScreenWidth || py >= kScreenHeight) continue;
                Blend(target.pixels[static_cast<size_t>(py) * target.stride + px], 0xFFFFFF, glyph[gy * width + gx] / 255.0f);
            }
        stbtt_FreeBitmap(glyph, nullptr);
        stbtt_GetCodepointHMetrics(&font_, c, &advance, &bearing);
        x += advance * scale;
    }
}

void LoadingImage::Draw(uint32_t* pixels, size_t pixels_per_row, double seconds, const std::string& note,
                        const std::string& details) const {
    for (int y = 0; y < kScreenHeight; y++) {
        uint32_t* row = pixels + static_cast<size_t>(y) * pixels_per_row;
        if (art_.empty()) std::fill_n(row, kScreenWidth, 0xFF000000u);
        else std::copy_n(&art_[static_cast<size_t>(y) * kScreenWidth], kScreenWidth, row);
    }
    const Target target{pixels, pixels_per_row};
    constexpr float kRight = kScreenWidth - 60, kBaseline = kScreenHeight - 48;
    Text(target, 60, kBaseline, 22, details);
    if (!note.empty()) {
        Text(target, 60, kBaseline - 34, 30, note);
        return;
    }
    // Eight dots in a circle, in the yellow of the game's logo, the bright one goes round once a second
    constexpr float kCenterX = kRight - 18, kCenterY = kBaseline - 10, kRadius = 16, kDot = 4.2f;
    for (int i = 0; i < 8; i++) {
        const double angle = i * M_PI / 4;
        const float cx = kCenterX + kRadius * static_cast<float>(std::sin(angle)), cy = kCenterY - kRadius * static_cast<float>(std::cos(angle));
        const double behind = std::fmod(seconds - i / 8.0 + 1000.0, 1.0);
        const float bright = 0.2f + 0.8f * static_cast<float>(1.0 - behind);
        for (int y = static_cast<int>(cy - kDot - 1); y <= static_cast<int>(cy + kDot + 1); y++)
            for (int x = static_cast<int>(cx - kDot - 1); x <= static_cast<int>(cx + kDot + 1); x++)
                Blend(pixels[static_cast<size_t>(y) * pixels_per_row + x], 0x20C8FF, bright * (kDot + 0.5f - std::hypot(x - cx, y - cy)));
    }
    const std::string text = "Loading";
    Text(target, kCenterX - 38 - TextWidth(32, text), kBaseline, 32, text);
}

} // namespace nx
