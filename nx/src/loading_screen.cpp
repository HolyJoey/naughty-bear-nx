#include "loading_screen.h"

#include <rex/logging/log_category.h>

#include <atomic>
#include <format>
#include <string>
#include <thread>

#include <switch.h>

#include "app.h"
#include "loading_image.h"
#include "platform/saltynx_nx.h"

namespace nx {

namespace {

std::thread g_thread;
std::atomic<bool> g_stop{false};
std::atomic<bool> g_give_screen{false}, g_screen_free{false};

u64 ProcessMemory(InfoType type) {
    u64 value = 0;
    svcGetInfo(&value, type, CUR_PROCESS_HANDLE, 0);
    return value >> 20;
}

// What happened since the last call
class Progress {
public:
    std::string Take() {
        const u64 now = Now(), frames = g_stats.frames, read = g_stats.bytes_read;
        const double seconds = static_cast<double>(now - time_) / 1e9;
        std::string text = std::format("{:.1f} fps, slowest frame {} ms, read {:.1f} MB", static_cast<double>(frames - frames_) / seconds,
                                       g_stats.slowest_frame.exchange(0) / 1000000, static_cast<double>(read - read_) / 1048576);
        time_ = now;
        frames_ = frames;
        read_ = read;
        return text;
    }

private:
    u64 time_ = Now(), frames_ = 0, read_ = 0;
};

void Run() {
    Framebuffer screen{};
    bool has_screen = R_SUCCEEDED(framebufferCreate(&screen, nwindowGetDefault(), kScreenWidth, kScreenHeight, PIXEL_FORMAT_RGBA_8888, 2)) &&
                            R_SUCCEEDED(framebufferMakeLinear(&screen));
    LoadingImage image;
    const auto draw = [&](double seconds, const std::string& note, const std::string& details) {
        if (!has_screen) return;
        u32 stride = 0;
        auto* pixels = static_cast<u32*>(framebufferBegin(&screen, &stride));
        image.Draw(pixels, stride / sizeof(u32), seconds, note, details);
        framebufferEnd(&screen);
    };
    const bool has_fonts = R_SUCCEEDED(plInitialize(PlServiceType_User));
    PlFontData font;
    if (has_fonts && R_SUCCEEDED(plGetSharedFontByType(&font, PlSharedFontType_Standard))) image.SetFont(font.address);
    draw(0, "", "");
    const bool has_art = image.LoadArt(FOLDER "/game/nxeart");

    const u64 start = Now();
    u64 next_log = start, frames_then = 0;
    bool running = false, stuck = false;
    Progress progress;
    std::string details;
    while (!g_stop) {
        if (g_give_screen && !g_screen_free) {
            framebufferClose(&screen);
            has_screen = false;
            g_screen_free = true;
            g_screen_free.notify_all();
        }
        const u64 now = Now();
        const u64 frames = g_stats.frames;
        if (!running && frames) {
            running = true;
            REXLOG_INFO("First frame of the game, {:.1f} s after the loading screen{}", static_cast<double>(now - start) / 1e9,
                        has_art ? "" : " (no nxeart, so no picture)");
            progress.Take();
            next_log = now + 5000000000;
        }
        if (running && now >= next_log) {
            details = progress.Take();
            REXLOG_INFO("{}; game memory {} MB, process {} of {} MB{}", details, g_stats.guest_memory >> 20,
                        ProcessMemory(InfoType_UsedMemorySize), ProcessMemory(InfoType_TotalMemorySize),
                        appletGetOperationMode() == AppletOperationMode_Console ? ", docked" : "");
            REXLOG_INFO("Watched memory, all so far: {} set, {} ended, faults: {} writes, {} reads", g_stats.watches_set.load(),
                        g_stats.watches_ended.load(), g_stats.watch_writes.load(), g_stats.watch_reads.load());
            next_log = now + 5000000000;
            saltynx::Retry();
        }
        // A level that loads can take a moment, a game that hangs never comes back
        const u64 last = g_stats.last_frame;
        const bool late = running && now > last && now - last > 5000000000;
        if (late && !stuck) REXLOG_WARN("No new frame for 5 s, after frame {}", frames);
        if (stuck && frames != frames_then) REXLOG_WARN("Frames again");
        if (late != stuck) frames_then = frames;
        stuck = late;

        draw(static_cast<double>(now - start) / 1e9, "", details);
        svcSleepThread(has_screen ? 50000000 : 500000000);
    }
    if (has_fonts) plExit();
    if (!g_screen_free) framebufferClose(&screen);
    g_screen_free = true;
    g_screen_free.notify_all();
}

} // namespace

void StartLoadingScreen() {
    g_thread = std::thread(Run);
}

void GiveScreen() {
    g_give_screen = true;
    g_screen_free.wait(false);
}

void StopLoadingScreen() {
    g_stop = true;
    if (g_thread.joinable()) g_thread.join();
}

void LogSystem() {
    const u32 version = hosversionGet();
    REXLOG_INFO("Naughty Bear " PORT_BUILD ", system {}.{}.{}{}, {}, process {} of {} MB", HOSVER_MAJOR(version), HOSVER_MINOR(version),
                HOSVER_MICRO(version), hosversionIsAtmosphere() ? " Atmosphere" : "",
                appletGetOperationMode() == AppletOperationMode_Console ? "docked" : "handheld", ProcessMemory(InfoType_UsedMemorySize),
                ProcessMemory(InfoType_TotalMemorySize));
    REXLOG_INFO("Status Monitor: {}", saltynx::Status());
}

} // namespace nx
