// Controllers: handheld, Joy-Cons and Pro Controllers as Xbox 360 pads, with rumble.
//
// Buttons go by position: the bottom button is A on the 360 and B on the Switch.

#include <rex/driver_context.h>
#include <rex/driver_module.h>
#include <rex/driver_registration.h>
#include <rex/hid/input_driver.h>
#include <rex/hid/pad.h>

#include <array>
#include <atomic>
#include <mutex>

#include <switch.h>

#include "../src/port_menu.h"

namespace nx {

using namespace rex::hid;
using rex::DriverRegistration;
using rex::DriverType;
using rex::i16;
using rex::u16;
using rex::u32;
using rex::u64;
using rex::u8;

// Both libnx and the runtime have a PadState
using SwitchPad = ::PadState;
using XboxPad = rex::hid::PadState;

static constexpr u32 kPlayers = 4;

static rex::Error NotConnected() {
    return rex::Error(rex::ErrorCategory::kNotFound, "the pad disconnected");
}

static i16 ToThumb(s32 value) {
    return static_cast<i16>(std::clamp(value, -32767, 32767));
}

class InputDriver final : public IInputDriver {
public:
    std::string_view GetName() const override { return "nx"; }

    rex::Result<void> Initialize(rex::IDriverContext&) override {
        padConfigureInput(kPlayers, HidNpadStyleSet_NpadStandard);
        // The first player is the handheld or controller 1, whichever is in use
        padInitializeDefault(&players_[0].pad);
        for (u32 i = 1; i < kPlayers; i++) padInitialize(&players_[i].pad, static_cast<HidNpadIdType>(HidNpadIdType_No1 + i));
        for (u32 i = 0; i < kPlayers; i++) {
            const auto id = static_cast<HidNpadIdType>(HidNpadIdType_No1 + i);
            hidInitializeVibrationDevices(players_[i].full_key, 2, id, HidNpadStyleTag_NpadFullKey);
            hidInitializeVibrationDevices(players_[i].dual, 2, id, HidNpadStyleTag_NpadJoyDual);
        }
        hidInitializeVibrationDevices(handheld_, 2, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld);
        ready_ = true;
        return rex::Ok();
    }

    void Shutdown() override {
        std::lock_guard lock(mutex_);
        if (!ready_) return;
        for (Player& player : players_) Vibrate(player, {});
        ready_ = false;
    }

    u64 GetDeviceRevision() const override {
        auto* self = const_cast<InputDriver*>(this);
        std::lock_guard lock(mutex_);
        for (Player& player : self->players_) self->Update(player);
        return revision_;
    }

    void EnumerateDevices(std::vector<PadDevice>& out) override {
        std::lock_guard lock(mutex_);
        out.clear();
        if (!ready_) return;
        for (u32 i = 0; i < kPlayers; i++) {
            Update(players_[i]);
            if (!players_[i].connected) continue;
            PadDevice device;
            device.id = PadDeviceID{i + 1};
            const u32 style = padGetStyleSet(&players_[i].pad);
            device.name = style & HidNpadStyleTag_NpadFullKey ? "Pro Controller" : "Joy-Con";
            device.info.type = style & HidNpadStyleTag_NpadFullKey ? PadType::kSwitchPro : PadType::kSwitchJoyCon;
            device.identity.serial = std::to_string(i + 1);
            out.push_back(std::move(device));
        }
    }

    rex::Result<XboxPad> GetDeviceState(PadDeviceID id) override {
        std::lock_guard lock(mutex_);
        Player* player = Find(id);
        if (!player) return std::unexpected(NotConnected());
        Update(*player);
        if (!player->connected) return std::unexpected(NotConnected());
        return player->state;
    }

    u16 TakeDevicePresses(PadDeviceID id) override {
        std::lock_guard lock(mutex_);
        Player* player = Find(id);
        return player ? std::exchange(player->presses, u16{0}) : u16{0};
    }

    rex::Result<PadCapabilities> GetDeviceCapabilities(PadDeviceID id) override {
        std::lock_guard lock(mutex_);
        const Player* player = Find(id);
        if (!player || !player->connected) return std::unexpected(NotConnected());
        PadCapabilities capabilities;
        capabilities.supported.buttons = 0xF3FF;
        capabilities.supported.left_trigger = 0xFF;
        capabilities.supported.right_trigger = 0xFF;
        capabilities.supported.thumb_lx = -1;
        capabilities.supported.thumb_ly = -1;
        capabilities.supported.thumb_rx = -1;
        capabilities.supported.thumb_ry = -1;
        capabilities.motors = {0xFFFF, 0xFFFF};
        return capabilities;
    }

    rex::Result<void> SetDeviceVibration(PadDeviceID id, const PadVibration& vibration) override {
        std::lock_guard lock(mutex_);
        Player* player = Find(id);
        if (!player || !player->connected) return std::unexpected(NotConnected());
        Vibrate(*player, vibration);
        return rex::Ok();
    }

private:
    struct Player {
        SwitchPad pad{};
        bool connected = false;
        XboxPad state;
        u16 presses = 0;
        HidVibrationDeviceHandle full_key[2]{};
        HidVibrationDeviceHandle dual[2]{};
    };

    Player* Find(PadDeviceID id) {
        return ready_ && id.value >= 1 && id.value <= kPlayers ? &players_[id.value - 1] : nullptr;
    }

    void Update(Player& player) {
        if (!ready_) return;
        padUpdate(&player.pad);
        const bool connected = padIsConnected(&player.pad);
        if (connected != player.connected) {
            player.connected = connected;
            revision_++;
        }
        XboxPad state;
        if (connected) {
            static constexpr std::pair<u64, u16> kButtons[] = {
                {HidNpadButton_B, kPadA},          {HidNpadButton_A, kPadB},
                {HidNpadButton_Y, kPadX},          {HidNpadButton_X, kPadY},
                {HidNpadButton_Plus, kPadStart},   {HidNpadButton_Minus, kPadBack},
                {HidNpadButton_L, kPadLeftShoulder}, {HidNpadButton_R, kPadRightShoulder},
                {HidNpadButton_StickL, kPadLeftThumb}, {HidNpadButton_StickR, kPadRightThumb},
                {HidNpadButton_Up, kPadDPadUp},    {HidNpadButton_Down, kPadDPadDown},
                {HidNpadButton_Left, kPadDPadLeft}, {HidNpadButton_Right, kPadDPadRight},
            };
            // The other way round: by letter
            static constexpr std::pair<u64, u16> kLetters[] = {
                {HidNpadButton_A, kPadA}, {HidNpadButton_B, kPadB}, {HidNpadButton_X, kPadX}, {HidNpadButton_Y, kPadY}};
            const u64 buttons = padGetButtons(&player.pad);
            for (auto [from, to] : kButtons)
                if (buttons & from) state.buttons = static_cast<u16>(state.buttons | to);
            if (menu::NintendoLayout()) {
                state.buttons &= static_cast<u16>(~(kPadA | kPadB | kPadX | kPadY));
                for (auto [from, to] : kLetters)
                    if (buttons & from) state.buttons = static_cast<u16>(state.buttons | to);
            }
            state.left_trigger = buttons & HidNpadButton_ZL ? 0xFF : 0;
            state.right_trigger = buttons & HidNpadButton_ZR ? 0xFF : 0;
            const HidAnalogStickState left = padGetStickPos(&player.pad, 0);
            const HidAnalogStickState right = padGetStickPos(&player.pad, 1);
            state.thumb_lx = ToThumb(left.x);
            state.thumb_ly = ToThumb(left.y);
            state.thumb_rx = ToThumb(right.x);
            state.thumb_ry = ToThumb(right.y);
        }
        // The port's menu: its buttons, and while it is open the game gets none
        if (&player == &players_[0] && menu::OnButtons(state.buttons)) state = XboxPad{};
        if (&player == &players_[0]) state.buttons = static_cast<u16>(state.buttons | menu::AnswerPrompt());
        player.presses = static_cast<u16>(player.presses | (state.buttons & ~player.state.buttons));
        player.state = state;
    }

    void Vibrate(Player& player, const PadVibration& vibration) {
        // The 360's left motor is heavy and slow, the right one light and fast. Each side of the Switch plays both.
        HidVibrationValue value{};
        value.freq_low = 160.0f;
        value.freq_high = 320.0f;
        value.amp_low = static_cast<float>(vibration.left_motor) / 65535.0f * 0.7f;
        value.amp_high = static_cast<float>(vibration.right_motor) / 65535.0f * 0.7f;
        const HidVibrationValue values[2] = {value, value};
        const bool handheld = &player == &players_[0] && padIsHandheld(&player.pad);
        const bool full_key = padGetStyleSet(&player.pad) & HidNpadStyleTag_NpadFullKey;
        hidSendVibrationValues(handheld ? handheld_ : full_key ? player.full_key : player.dual, values, 2);
    }

    mutable std::mutex mutex_;
    bool ready_ = false;
    u64 revision_ = 1;
    Player players_[kPlayers];
    HidVibrationDeviceHandle handheld_[2]{};
};

static std::unique_ptr<rex::IDriver> CreateInputDriver() {
    return std::make_unique<InputDriver>();
}

class InputProvider final : public rex::Module, public rex::IDriverModule {
public:
    REX_MODULE_NAME("rexhid-nx")
    REX_SERVES(::rex::IDriverModule)
    rex::Result<void> Connect(rex::IInterfaceFactory&) override {
        rex::memory::SetTagName(rex::hid::kHID, "HID");
        return rex::Ok();
    }
    std::span<const DriverRegistration> GetDrivers() const override {
        static constexpr std::array<DriverRegistration, 1> kDrivers = {
            DriverRegistration{DriverType::kInput, "nx", {}, &CreateInputDriver}};
        return kDrivers;
    }
};

} // namespace nx

REX_DECLARE_MODULE(nx::InputProvider)
