// Draws the loading screen into two picture files: main <nxeart> <font.ttf> <output folder>
#include "../../src/loading_image.h"

#include <cstdio>
#include <fstream>
#include <iterator>

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    nx::LoadingImage image;
    std::ifstream file(argv[2], std::ios::binary);
    const std::string font{std::istreambuf_iterator<char>(file), {}};
    std::printf("art %d, font %d\n", image.LoadArt(argv[1]), image.SetFont(font.data()));
    std::vector<uint32_t> pixels(nx::kScreenWidth * nx::kScreenHeight);
    for (int i = 0; i < 2; i++) {
        image.Draw(pixels.data(), nx::kScreenWidth, 0.3, i ? "The game is running, but the port can't draw it yet." : "",
                   i ? "30.0 fps, slowest frame 41 ms, 212 MB in use" : "");
        std::ofstream out(std::string(argv[3]) + (i ? "/running.ppm" : "/loading.ppm"), std::ios::binary);
        out << "P6 " << nx::kScreenWidth << " " << nx::kScreenHeight << " 255\n";
        for (uint32_t pixel : pixels) out.write(reinterpret_cast<const char*>(&pixel), 3);
    }
}
