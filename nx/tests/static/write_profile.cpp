// In the counting build (NX_PROFILE=generate): writes the counts every 20 seconds, since test runs end with a kill.

#include <chrono>
#include <thread>

extern "C" int __llvm_profile_write_file(void);

static const bool started = [] {
    std::thread([] {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(20));
            __llvm_profile_write_file();
        }
    }).detach();
    return true;
}();
