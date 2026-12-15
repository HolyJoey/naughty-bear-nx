// Sound: the mixer's 48 kHz stereo to the Switch's audio output.

#include <rex/apu/audio_driver.h>
#include <rex/driver_context.h>
#include <rex/driver_module.h>
#include <rex/driver_registration.h>
#include <rex/logging/log_category.h>
#include <rex/platform/thread.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <format>
#include <memory>

#include <switch.h>

namespace nx {

using rex::DriverRegistration;
using rex::DriverType;
using rex::ErrorCategory;
using rex::f32;
using rex::i16;
using rex::u32;

class AudioDriver final : public rex::apu::IAudioDriver {
public:
    std::string_view GetName() const override { return "nx"; }

    rex::Result<void> Initialize(rex::IDriverContext&) override {
        if (const Result rc = audoutInitialize(); R_FAILED(rc))
            return rex::Err(ErrorCategory::kPlatform, std::format("audoutInitialize failed: {:#x}", rc));
        initialized_ = true;
        return rex::Ok();
    }

    void Shutdown() override {
        CloseDevice();
        if (std::exchange(initialized_, false)) audoutExit();
    }

    rex::Result<u32> OpenDevice(u32, rex::apu::AudioFill fill) override {
        CloseDevice();
        if (const Result rc = audoutStartAudioOut(); R_FAILED(rc))
            return rex::Err<u32>(ErrorCategory::kPlatform, std::format("audoutStartAudioOut failed: {:#x}", rc));
        fill_ = std::move(fill);
        samples_.reset(new (std::align_val_t{0x1000}) Samples[kBuffers]);
        stop_ = false;
        rex::platform::Thread::CreationParameters parameters;
        parameters.stack_size = 0x20000;
        parameters.initial_priority = rex::platform::ThreadPriority::kHighest;
        thread_ = rex::platform::Thread::Create(parameters, [this] { Play(); });
        if (!thread_) {
            audoutStopAudioOut();
            return rex::Err<u32>(ErrorCategory::kPlatform, "no thread for the sound");
        }
        // Started so that the fourth core is ours (a forwarder whose NPDM allows it): the sound goes there, out of the
        // game's way. Otherwise it shares the three cores like every other thread.
        u64 cores = 0;
        if (R_SUCCEEDED(svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && (cores & 8))
            thread_->SetAffinityMask(8);
        return kChannels;
    }

    void CloseDevice() override {
        if (!thread_) return;
        stop_ = true;
        (void)rex::platform::Wait(thread_.get(), false);
        thread_.reset();
        audoutStopAudioOut();
        fill_ = nullptr;
    }

    bool IsDeviceLost() const override { return false; }

private:
    static constexpr u32 kChannels = 2;
    static constexpr u32 kFrames = 512; // 10.7 ms, two of the game's sound frames
    static constexpr u32 kBuffers = 4;

    // The sound system wants whole pages
    struct alignas(0x1000) Samples {
        i16 data[kFrames * kChannels];
    };
    struct PageDelete {
        void operator()(Samples* samples) const { ::operator delete[](samples, std::align_val_t{0x1000}); }
    };

    void Fill(u32 index) {
        std::array<f32, kFrames * kChannels> mixed{};
        fill_(mixed, kChannels);
        i16* out = samples_.get()[index].data;
        for (f32 sample : mixed) *out++ = static_cast<i16>(std::lrintf(std::clamp(sample, -1.0f, 1.0f) * 32767.0f));
        armDCacheFlush(samples_.get()[index].data, sizeof(Samples));
        AudioOutBuffer& buffer = buffers_[index];
        buffer = {};
        buffer.buffer = samples_.get()[index].data;
        buffer.buffer_size = sizeof(Samples);
        buffer.data_size = kFrames * kChannels * sizeof(i16);
        audoutAppendAudioOutBuffer(&buffer);
    }

    void Play() {
        for (u32 i = 0; i < kBuffers; i++) Fill(i);
        while (!stop_) {
            AudioOutBuffer* released = nullptr;
            u32 count = 0;
            // The timeout is only there to notice `stop_` while the console sleeps
            if (R_FAILED(audoutWaitPlayFinish(&released, &count, 100000000))) continue;
            while (released && count && !stop_) {
                Fill(static_cast<u32>(released - buffers_));
                if (R_FAILED(audoutGetReleasedAudioOutBuffer(&released, &count))) break;
            }
        }
    }

    bool initialized_ = false;
    std::atomic<bool> stop_{false};
    rex::apu::AudioFill fill_;
    std::unique_ptr<Samples[], PageDelete> samples_;
    AudioOutBuffer buffers_[kBuffers]{};
    std::unique_ptr<rex::platform::Thread> thread_;
};

static std::unique_ptr<rex::IDriver> CreateAudioDriver() {
    return std::make_unique<AudioDriver>();
}

class AudioProvider final : public rex::Module, public rex::IDriverModule {
public:
    REX_MODULE_NAME("rexapu-nx")
    REX_SERVES(::rex::IDriverModule)
    rex::Result<void> Connect(rex::IInterfaceFactory&) override {
        rex::memory::SetTagName(rex::apu::kAPU, "APU");
        return rex::Ok();
    }
    std::span<const DriverRegistration> GetDrivers() const override {
        static constexpr std::array<DriverRegistration, 1> kDrivers = {
            DriverRegistration{DriverType::kAudio, "nx", {}, &CreateAudioDriver}};
        return kDrivers;
    }
};

} // namespace nx

REX_DECLARE_MODULE(nx::AudioProvider)
