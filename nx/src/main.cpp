// Naughty Bear on the Switch.

#include <rex/logging/log_category.h>

#include <cstdio>
#include <filesystem>

#include <switch.h>

#include "app.h"
#include "dkvk/dkvk.h"
#include "platform/files_nx.h"
#include "src/loading_screen.h"

static int Fail(const char* message, const char* details) {
    ErrorApplicationConfig config;
    errorApplicationCreate(&config, message, details);
    errorApplicationShow(&config);
    return 1;
}

static int Entry(const rex::CLIArgList& args) {
    NaughtyBearNX app;
    const u64 start = nx::Now();
    const auto seconds = [&] { return static_cast<double>(nx::Now() - start) / 1e9; };
    if (app.Init(args)) {
        nx::LogSystem();
        REXLOG_INFO("Runtime ready after {:.1f} s", seconds());
        if (app.LaunchTitle()) {
            REXLOG_INFO("Game started after {:.1f} s", seconds());
            app.Run();
            // The game's threads can't be stopped while they run game code, so the process ends around them.
            // All that matters by then is a save in progress.
            REXLOG_INFO("Quitting");
            nxWaitForWrites();
            rex::log::Flush();
            appletUnlockExit();
            svcExitProcess();
        }
    }
    nx::StopLoadingScreen();
    return app.Shutdown();
}

int main(int argc, char** argv) {
    const AppletType type = appletGetAppletType();
    if (type != AppletType_Application && type != AppletType_SystemApplication)
        return Fail("Not enough memory.",
                    "Naughty Bear needs the memory of a full game. Hold R while you start any game, then open it from the "
                    "Homebrew Menu that appears.");
    std::error_code error;
    if (!std::filesystem::exists(FOLDER "/game/default.xex", error))
        return Fail("The game files are missing.",
                    "Copy the files of your own copy of Naughty Bear to " FOLDER "/game on the SD card, so that "
                    "default.xex is directly in that folder.");
    std::freopen(FOLDER "/output.log", "w", stderr); // what the runtime prints before its log file is open
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    u64 cores = 0;
    svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    std::fprintf(stderr, "Cores this process may use: %#llx%s\n", static_cast<unsigned long long>(cores),
                 cores & 8 ? " (the fourth too: the sound goes there)" : "");
    // A test (see SharedMemory::CompareWithCopy): every 150 pictures the GPU's copy of memory is checked
    if (std::filesystem::exists(FOLDER "/check-copy", error)) setenv("REX_CHECK_COPY", "1", 1);
    // A test: tables of float4 rows (bones) with NaN, infinity or huge values are logged at each draw
    if (std::filesystem::exists(FOLDER "/check-bones", error)) setenv("REX_CHECK_BONES", "1", 1);
    nx::StartLoadingScreen();
    dkvk::Setup({
        .shader_file = FOLDER "/shaders.bin",
        .new_shader_file = FOLDER "/new-shaders.bin",
        .log = [](const char* message) { REXLOG_INFO("dkvk: {}", message); },
        .has_picture = [] { return nx::g_stats.frames > 0; },
        .take_screen = nx::GiveScreen,
        .capture_dir = FOLDER "/capture",
        .trail_file = FOLDER "/trail",
        .profile_file = FOLDER "/profile",
        .safe_file = FOLDER "/safe-gpu",
        .quarter_file = FOLDER "/quarter-test",
    });
    return rex::app::detail::RunGuarded(
        [&] { return rex::app::detail::RunEntry(Entry, rex::CLIArgList::Parse(argc, argv)); });
}
