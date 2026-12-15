// The small system calls of the runtime on the Switch: time, folders, environment, text, and what doesn't exist here.

#include <rex/chrono.h>
#include <rex/platform/file.h>
#include <rex/platform/locale.h>
#include <rex/platform/process.h>
#include <rex/string/text.h>

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <format>

#include <mutex>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <switch.h>

#include "base/logger.h"
#include "base/message_box.h"
#include "base/platform/host_file_sync.h"
#include "stats_nx.h"

// Everything of the port lives here. Without "sdmc:" in front: std::filesystem takes such a path for a relative one,
// and the SD card is the default device anyway.
static constexpr const char* kFolder = "/switch/naughty-bear";

extern "C" char** environ;

namespace rex {

// --- Time -------------------------------------------------------------------------------------------------------

u64 Clock::GetHostTickFrequency() noexcept {
    return armGetSystemTickFreq();
}

// The system stops the whole process while the HOME menu is open or the console sleeps. The game mustn't see that time
// pass, or its level timers would run out meanwhile. Some thread reads the clock many times a second while the game
// runs, so a gap of more than a second between two reads is such a pause, and is taken out.
static std::atomic<u64> g_last_tick{0};
static std::mutex g_pause_mutex;

u64 Clock::GetHostTickCount() noexcept {
    const u64 now = armGetSystemTick();
    u64 last = g_last_tick.load(std::memory_order_acquire);
    const s64 gap = static_cast<s64>(now - last);
    if (last != 0 && gap > static_cast<s64>(armGetSystemTickFreq())) {
        std::lock_guard lock(g_pause_mutex);
        last = g_last_tick.load(std::memory_order_acquire);
        if (static_cast<s64>(now - last) > static_cast<s64>(armGetSystemTickFreq())) {
            nx::g_stats.paused_ticks.fetch_add(now - last, std::memory_order_relaxed);
            g_last_tick.store(now, std::memory_order_release); // after the line above: who sees this sees that too
        }
    } else if (gap > 0) {
        // Moves forward only; a thread that lost the race has an older time, which is just as good
        g_last_tick.compare_exchange_strong(last, now, std::memory_order_acq_rel);
    }
    return now - nx::g_stats.paused_ticks.load(std::memory_order_acquire);
}

u64 Clock::QueryHostSystemTime() noexcept {
    constexpr u64 kSeconds1601To1970 = 11644473600;
    timeval now;
    gettimeofday(&now, nullptr);
    return (static_cast<u64>(now.tv_sec) + kSeconds1601To1970) * 10000000 + now.tv_usec * 10;
}

u64 Clock::QueryHostUptimeMillis() {
    return armTicksToNs(armGetSystemTick()) / 1000000;
}

// --- Log --------------------------------------------------------------------------------------------------------

namespace log {

std::tm ToLocalTime(std::time_t time) {
    std::tm local{};
    localtime_r(&time, &local);
    return local;
}

int OpenCrashFile(const std::filesystem::path& path) {
    return open(path.c_str(), O_WRONLY | O_APPEND);
}

void CloseCrashFile(int fd) {
    if (fd >= 0) close(fd);
}

} // namespace log

namespace detail {

void ShowNativeMessageBox(MessageType type, std::string_view message) {
    std::fprintf(stderr, "[%s] %.*s\n", type == MessageType::kError ? "ERROR" : "INFO", static_cast<int>(message.size()),
                 message.data());
    if (type != MessageType::kError) return;
    ErrorApplicationConfig config;
    errorApplicationCreate(&config, "Naughty Bear could not continue.", std::string(message).c_str());
    errorApplicationShow(&config);
}

} // namespace detail

// --- Text -------------------------------------------------------------------------------------------------------

namespace string {

// Only used for debug output of the game, which is English here: no table for the Japanese characters
std::string ShiftJISToUTF8(const std::string_view source) {
    std::string result(source);
    for (char& c : result)
        if (static_cast<u8>(c) >= 0x80) c = '?';
    return result;
}

std::string UTF8ToShiftJIS(const std::string_view source) {
    return ShiftJISToUTF8(source);
}

} // namespace string

namespace platform {

// --- Folders ----------------------------------------------------------------------------------------------------

std::filesystem::path GetExecutablePath() {
    return std::filesystem::path(kFolder) / "naughty-bear.nro";
}

std::filesystem::path GetLibraryFolder() {
    return kFolder;
}

std::filesystem::path GetUserFolder() {
    return kFolder;
}

std::filesystem::path GetUserConfigFolder(std::string_view) {
    return kFolder;
}

bool IsPackagedApp() {
    return false;
}

bool IsDirectoryWritable(const std::filesystem::path& dir) {
    static std::atomic<u32> counter{0};
    const std::filesystem::path file = dir / std::format(".rex_write_check_{}", counter.fetch_add(1));
    const int fd = open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return false;
    close(fd);
    unlink(file.c_str());
    return true;
}

namespace detail {

bool FlushHostFile(const std::filesystem::path& path) {
    const int fd = open(path.c_str(), O_WRONLY);
    if (fd < 0) return false;
    const bool flushed = fsync(fd) == 0;
    close(fd);
    return flushed;
}

std::error_code ReplaceHostFile(const std::filesystem::path& from, const std::filesystem::path& to, bool) {
    // Horizon doesn't rename over an existing file
    unlink(to.c_str());
    if (rename(from.c_str(), to.c_str()) != 0) return {errno, std::generic_category()};
    return {};
}

u32 GetHostProcessId() {
    return 1;
}

} // namespace detail

// --- Environment, console, language -----------------------------------------------------------------------------

std::optional<std::string> GetEnvironmentValue(std::string_view name) {
    const char* value = getenv(std::string(name).c_str());
    if (!value) return std::nullopt;
    return value;
}

bool SetEnvironmentValue(std::string_view name, std::string_view value) {
    return setenv(std::string(name).c_str(), std::string(value).c_str(), 1) == 0;
}

bool UnsetEnvironmentValue(std::string_view name) {
    return unsetenv(std::string(name).c_str()) == 0;
}

std::vector<std::pair<std::string, std::string>> EnumerateEnvironment() {
    std::vector<std::pair<std::string, std::string>> result;
    for (char** entry = environ; entry && *entry; entry++) {
        const std::string_view text(*entry);
        if (const size_t equals = text.find('='); equals != text.npos)
            result.emplace_back(text.substr(0, equals), text.substr(equals + 1));
    }
    return result;
}

bool IsTerminal(FILE*) {
    return false;
}

bool EnableANSIEscapes(FILE*) {
    return false;
}

void SetUTF8OutputCodePage() {}

std::vector<HostLocale> GetPreferredLocales() {
    u64 code = 0;
    if (R_FAILED(setInitialize())) return {};
    const ::Result rc = setGetSystemLanguage(&code);
    setExit();
    if (R_FAILED(rc)) return {};
    // Up to 8 letters such as "en-US" or "zh-Hans"
    const std::string tag(reinterpret_cast<const char*>(&code), strnlen(reinterpret_cast<const char*>(&code), 8));
    const size_t dash = tag.find('-');
    HostLocale locale;
    locale.language = tag.substr(0, dash);
    if (dash != tag.npos && tag.size() - dash - 1 == 2) locale.country = tag.substr(dash + 1);
    return {locale};
}

// --- Processes: the Switch runs one -----------------------------------------------------------------------------

struct detail::LockHandle {};

Result<InstanceLock> InstanceLock::Acquire(std::string_view) {
    return InstanceLock(std::make_unique<detail::LockHandle>());
}

InstanceLock::InstanceLock(std::unique_ptr<detail::LockHandle> handle) : handle_(std::move(handle)) {}
InstanceLock::InstanceLock(InstanceLock&&) noexcept = default;
InstanceLock& InstanceLock::operator=(InstanceLock&&) noexcept = default;
InstanceLock::~InstanceLock() = default;

[[nodiscard]] Result<void> Relaunch(std::span<const std::string>) {
    return Err<void>(ErrorCategory::kPlatform, "the Switch can't start the program again");
}

[[nodiscard]] Result<void> Relaunch(const std::filesystem::path&, std::span<const std::string>, const std::filesystem::path&) {
    return Relaunch({});
}

bool CanRelaunch() {
    return false;
}

Result<OpenFileLimit> RaiseOpenFileLimit() {
    return OpenFileLimit{};
}

std::string DescribeResourceUse() {
    u64 total = 0, used = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    return std::format("memory {} of {} MB", used >> 20, total >> 20);
}

} // namespace platform
} // namespace rex
