// The "window" on the Switch: the whole screen, 1280x720 in the hand and 1920x1080 in the dock.

#include <rex/driver_context.h>
#include <rex/driver_module.h>
#include <rex/driver_registration.h>
#include <rex/logging/log_category.h>
#include <rex/platform/sync.h>
#include <rex/platform/thread.h>
#include <rex/ui/dialog.h>
#include <rex/ui/ui_driver.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/window.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>

#include <switch.h>

#include "../platform/stats_nx.h"

namespace nx {

using namespace rex::ui;
using rex::DriverRegistration;
using rex::DriverType;
using rex::ErrorCategory;
using rex::f32;
using rex::i32;
using rex::u32;

class UIDriver final : public IUIDriver {
public:
    std::string_view GetName() const override { return "nx"; }

    rex::Result<void> Initialize(rex::IDriverContext&) override {
        wake_ = rex::platform::Event::CreateAutoResetEvent(false);
        docked_ = appletGetOperationMode() == AppletOperationMode_Console;
        focused_ = true;
        // Leaving through the HOME menu gives time to save first
        appletLockExit();
        locked_ = true;
        return rex::Ok();
    }

    void Shutdown() override {
        open_ = false;
        if (std::exchange(locked_, false)) appletUnlockExit();
    }

    bool HasDisplay() const override { return true; }

    rex::Result<void> OpenWindow(const WindowConfig&) override {
        open_ = true;
        return rex::Ok();
    }
    void CloseUIWindow() override { open_ = false; }

    WindowSize GetWindowSize() const override {
        if (!open_) return {};
        return docked_ ? WindowSize{1920, 1080} : WindowSize{1280, 720};
    }
    f32 GetContentScale() const override { return docked_ ? 1.5f : 1.0f; }
    bool HasFocus() const override { return focused_; }

    rex::Result<rex::NativeWindow> GetNativeWindow() const override {
        rex::NativeWindow window;
        window.type = rex::NativeWindow::Type::kVi;
        window.window = nwindowGetDefault();
        return window;
    }

    bool WaitEvents(IUIEventListener& listener, u32 timeout_ms) override {
        // Messages of the system come without a way to wait for them together with wake_, so look every 10 ms
        for (u32 waited = 0;; waited += 10) {
            if (!Poll(listener)) return false;
            if (waited >= timeout_ms) return true;
            const auto step = std::chrono::milliseconds(std::min<u32>(timeout_ms - waited, 10));
            if (rex::platform::Wait(wake_.get(), false, step) == rex::platform::WaitResult::kSuccess) return Poll(listener);
        }
    }
    void WakeUp() override {
        if (wake_) wake_->Set();
    }

    rex::Result<u32> ShowMessageBox(rex::MessageType type, std::string_view title, std::string_view body,
                                    std::span<const std::string>) override {
        REXUI_WARN("{}: {}", title, body);
        ErrorApplicationConfig config;
        errorApplicationCreate(&config, type == rex::MessageType::kError ? "Naughty Bear could not continue." : "Naughty Bear",
                               std::string(body).c_str());
        if (const Result rc = errorApplicationShow(&config); R_FAILED(rc))
            return rex::Err<u32>(ErrorCategory::kPlatform, "the message could not be shown");
        return 0u;
    }
    rex::Result<std::vector<std::filesystem::path>> ShowFileDialog(const FileDialogConfig&) override {
        return rex::Err<std::vector<std::filesystem::path>>(ErrorCategory::kPlatform, "no file dialog on the Switch");
    }

    std::vector<Monitor> GetDisplays() override {
        Monitor monitor;
        monitor.name = docked_ ? "TV" : "Handheld";
        monitor.width = docked_ ? 1920 : 1280;
        monitor.height = docked_ ? 1080 : 720;
        return {monitor};
    }
    std::vector<rex::platform::HostLocale> GetPreferredLocales() override { return rex::platform::GetPreferredLocales(); }

    // A screen has none of this
    void SetTitle(std::string_view) override {}
    void SetSize(u32, u32) override {}
    void SetLimits(u32, u32, AspectRatio) override {}
    void SetFullscreen(bool, bool, i32, u32, u32) override {}
    void RaiseWindow() override {}
    void SetCursorShape(bool, CursorShape) override {}
    void SetPointerMode(rex::PointerMode) override {}
    void CaptureMouse(bool) override {}
    void SetTextInputActive(bool) override {}
    std::string GetClipboardText() override { return {}; }
    void SetClipboardText(std::string_view) override {}

private:
    bool Poll(IUIEventListener& listener) {
        const bool running = appletMainLoop();
        const bool docked = appletGetOperationMode() == AppletOperationMode_Console;
        if (docked != docked_.exchange(docked)) listener.OnUIEvent(UISetupEvent(UIEvent::Type::kResize));
        const bool focused = appletGetFocusState() == AppletFocusState_InFocus;
        if (focused != focused_.exchange(focused)) {
            // While the HOME menu is open or the console sleeps the system stops the process, game threads and all
            REXUI_INFO("{}; the game's clock has left out {:.1f} s of pauses so far", focused ? "Back in focus" : "Out of focus",
                       static_cast<double>(nx::g_stats.paused_ticks.load()) / armGetSystemTickFreq());
            listener.OnUIEvent(UISetupEvent(UIEvent::Type::kFocus));
        }
        if (!running) listener.OnUIEvent(UIEvent(UIEvent::Type::kClose));
        return running;
    }

    std::unique_ptr<rex::platform::Event> wake_;
    std::atomic<bool> open_{false};
    std::atomic<bool> docked_{false};
    std::atomic<bool> focused_{true};
    bool locked_ = false;
};

static std::unique_ptr<rex::IDriver> CreateUIDriver() {
    return std::make_unique<UIDriver>();
}

class UIProvider final : public rex::Module, public rex::IDriverModule {
public:
    REX_MODULE_NAME("rexui-nx")
    REX_SERVES(::rex::IDriverModule)
    rex::Result<void> Connect(rex::IInterfaceFactory&) override {
        rex::memory::SetTagName(rex::ui::kUI, "UI");
        return rex::Ok();
    }
    std::span<const DriverRegistration> GetDrivers() const override {
        static constexpr std::array<DriverRegistration, 1> kDrivers = {
            DriverRegistration{DriverType::kUI, "nx", {}, &CreateUIDriver}};
        return kDrivers;
    }
};

} // namespace nx

REX_DECLARE_MODULE(nx::UIProvider)
