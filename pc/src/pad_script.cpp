// Scripted controller for testing.
//
// With NBNX_PAD_SCRIPT set to a text file, player 1 is played from that file. Commands run one after the other, and
// the file is read on as it grows, so a test can be a saved script or be steered live (echo "A" >> script).
//
//   A                 presses a button for 0.2 s, then lets go for 0.2 s
//   A+X 1.5           holds several buttons for 1.5 s
//   LY=1 2            left stick up for 2 s (LX LY RX RY from -1 to 1, LT RT from 0 to 1)
//   LY=1+A 0.5        everything can be combined
//   WAIT 3            does nothing for 3 s
//   # comment
//
// Buttons: A B X Y LB RB START BACK L3 R3 UP DOWN LEFT RIGHT

#include "generated/default/naughtybear_funcs.h"

#include <rex/ppc/hook.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>

namespace {

using Clock = std::chrono::steady_clock;

struct Pad {
    u16 buttons = 0;
    u8 triggers[2] = {};
    i16 sticks[4] = {};
};

const std::pair<const char*, u16> kButtons[] = {
    {"UP", 0x0001},    {"DOWN", 0x0002}, {"LEFT", 0x0004}, {"RIGHT", 0x0008}, {"START", 0x0010},
    {"BACK", 0x0020},  {"L3", 0x0040},   {"R3", 0x0080},   {"LB", 0x0100},    {"RB", 0x0200},
    {"A", 0x1000},     {"B", 0x2000},    {"X", 0x4000},    {"Y", 0x8000},
};

class PadScript {
public:
    explicit PadScript(const char* path) : path_(path) {}

    Pad Poll(u32& packet) {
        std::lock_guard lock(mutex_);
        const auto now = Clock::now();
        while (now >= until_) {
            if (release_ > 0) { // let go between two presses
                pad_ = {};
                Hold(now, std::exchange(release_, 0.0));
            } else if (!Next(now)) {
                pad_ = {};
                until_ = now + std::chrono::milliseconds(50); // look for new lines again soon
            }
            packet_++;
        }
        packet = packet_;
        return pad_;
    }

private:
    void Hold(Clock::time_point now, double seconds) {
        until_ = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
    }

    bool Next(Clock::time_point now) {
        std::ifstream file(path_);
        file.seekg(position_);
        std::string line;
        while (std::getline(file, line)) {
            if (file.eof()) return false; // still being written
            position_ = file.tellg();
            std::istringstream words(line);
            std::string what;
            double seconds = 0.2;
            if (!(words >> what) || what[0] == '#') continue;
            words >> seconds;
            pad_ = {};
            release_ = 0.2;
            if (what == "WAIT") {
                release_ = 0;
            } else if (!Parse(what)) {
                std::fprintf(stderr, "pad script: can't read '%s'\n", line.c_str());
                continue;
            }
            std::fprintf(stderr, "pad script: %s\n", line.c_str());
            Hold(now, seconds);
            return true;
        }
        return false;
    }

    bool Parse(const std::string& what) {
        std::istringstream parts(what);
        std::string part;
        while (std::getline(parts, part, '+')) {
            if (const auto equals = part.find('='); equals != std::string::npos) {
                const std::string axis = part.substr(0, equals);
                const double value = std::atof(part.c_str() + equals + 1);
                static const char* const kAxes[] = {"LX", "LY", "RX", "RY"};
                const auto found = std::find(std::begin(kAxes), std::end(kAxes), axis);
                if (found != std::end(kAxes))
                    pad_.sticks[found - kAxes] = static_cast<i16>(std::clamp(value, -1.0, 1.0) * 32767);
                else if (axis == "LT" || axis == "RT")
                    pad_.triggers[axis == "RT"] = static_cast<u8>(std::clamp(value, 0.0, 1.0) * 255);
                else
                    return false;
                continue;
            }
            const auto found = std::find_if(std::begin(kButtons), std::end(kButtons), [&](auto& b) { return part == b.first; });
            if (found == std::end(kButtons)) return false;
            pad_.buttons |= found->second;
        }
        return true;
    }

    std::string path_;
    std::mutex mutex_;
    std::streamoff position_ = 0;
    Clock::time_point until_{};
    double release_ = 0;
    u32 packet_ = 0;
    Pad pad_;
};

PadScript* Script() {
    static PadScript* const script = [] {
        const char* path = std::getenv("NBNX_PAD_SCRIPT");
        return path && *path ? new PadScript(path) : nullptr;
    }();
    return script;
}

} // namespace

REX_EXTERN(__imp__sub_830B3EF0);

// The Switch program's menu, in its PC build: it sees the buttons first, and while it has them the game gets none
extern "C" __attribute__((weak)) bool nxMenuFilter(u16 buttons);
extern "C" __attribute__((weak)) u16 nxAnswerPrompt();

// XInputGetState(user, XINPUT_STATE*): every controller read in the game goes through here
REX_HOOK_RAW(sub_830B3EF0) {
    const u32 user = ctx.r3.u32;
    const u32 state = ctx.r4.u32;
    PadScript* script = Script();
    if (!script || user != 0 || !state) {
        __imp__sub_830B3EF0(ctx, base);
        return;
    }
    u32 packet = 0;
    Pad pad = script->Poll(packet);
    if (nxMenuFilter && nxMenuFilter(pad.buttons)) pad = {};
    if (nxAnswerPrompt) pad.buttons = static_cast<u16>(pad.buttons | nxAnswerPrompt());
    REX_STORE_U32(state, packet);
    REX_STORE_U16(state + 4, pad.buttons);
    REX_STORE_U8(state + 6, pad.triggers[0]);
    REX_STORE_U8(state + 7, pad.triggers[1]);
    for (u32 i = 0; i < 4; i++) REX_STORE_U16(state + 8 + i * 2, static_cast<u16>(pad.sticks[i]));
    ctx.r3.u64 = 0; // ERROR_SUCCESS
}
