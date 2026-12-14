// Files on the SD card.

#include "filesystem/host_file.h"

#include <rex/chrono.h>
#include <rex/filesystem/file_open.h>
#include <rex/filesystem/file_system_error.h>
#include <rex/logging/log_category.h>
#include <rex/memory/virtual_memory.h>
#include <rex/string/text.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <format>
#include <mutex>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <switch.h>

#include "files_nx.h"
#include "stats_nx.h"

static std::atomic<u64> g_last_write{0};

void nxWaitForWrites() {
    constexpr u64 kQuiet = 1000000000, kLongest = 8000000000; // ns
    const u64 start = armTicksToNs(armGetSystemTick());
    for (;;) {
        const u64 now = armTicksToNs(armGetSystemTick());
        if (now - g_last_write.load() >= kQuiet || now - start >= kLongest) return;
        svcSleepThread(50000000);
    }
}

namespace rex::filesystem {

namespace {

// There is no read at an offset, so seeking and reading must stay together
std::mutex& MutexOf(int fd) {
    static std::array<std::mutex, 64> mutexes;
    return mutexes[static_cast<unsigned>(fd) % mutexes.size()];
}

u64 ToFileTime(time_t seconds) {
    return WinSystemClock::ToFileTime(WinSystemClock::from_sys(std::chrono::sys_seconds{std::chrono::seconds{seconds}}));
}

HostFileStat FromStat(std::filesystem::path name, const struct stat& st) {
    HostFileStat info;
    info.name = std::move(name);
    info.directory = S_ISDIR(st.st_mode);
    info.size = info.directory ? 0 : static_cast<u64>(st.st_size);
    info.create_time = ToFileTime(st.st_ctime);
    info.access_time = ToFileTime(st.st_atime);
    info.write_time = ToFileTime(st.st_mtime);
    return info; // no device and file numbers here
}

rex::Error HostError(std::string_view what, const std::filesystem::path& path) {
    return BuildError(FileSystemError::kIO,
                      std::format("{} '{}' failed, {}", what, string::PathToUTF8(path), std::strerror(errno)));
}

FileSystemError CodeOf(int error) {
    switch (error) {
    case ENOENT:
    case ENOTDIR:
        return FileSystemError::kNotFound;
    case EEXIST:
    case ENOTEMPTY:
        return FileSystemError::kExists;
    case EACCES:
    case EPERM:
    case EROFS:
        return FileSystemError::kAccessDenied;
    case EBUSY:
        return FileSystemError::kSharingViolation;
    default:
        return FileSystemError::kIO;
    }
}

} // namespace

HostFile::HostFile(Key, std::filesystem::path path, NativeHandle native) : path_(std::move(path)), native_(native) {}

HostFile::~HostFile() {
    close(native_);
}

Result<std::unique_ptr<HostFile>> HostFile::OpenExisting(const std::filesystem::path& path, Access access) {
    constexpr Access kRead = Access::kReadAccess | Access::kAllAccess | Access::kReadData;
    constexpr Access kWrite = Access::kWriteAccess | Access::kAllAccess | Access::kWriteData | Access::kAppendData;
    const bool reads = (access & kRead) != Access::kNone;
    const bool writes = (access & kWrite) != Access::kNone;
    const int fd = open(path.c_str(), writes ? (reads ? O_RDWR : O_WRONLY) : O_RDONLY);
    if (fd == -1) {
        const int error = errno;
        return Err<std::unique_ptr<HostFile>>(
            BuildError(CodeOf(error), std::format("cannot open host file '{}', {}", string::PathToUTF8(path), std::strerror(error))));
    }
    return std::make_unique<HostFile>(Key{}, path, fd);
}

Result<size_t> HostFile::Read(u64 offset, std::span<u8> buffer) {
    const u64 start = nx::Now();
    std::lock_guard lock(MutexOf(native_));
    if (lseek(native_, static_cast<off_t>(offset), SEEK_SET) < 0) return Err<size_t>(HostError("seek", path_));
    size_t done = 0;
    while (done < buffer.size()) {
        const ssize_t count = read(native_, buffer.data() + done, buffer.size() - done);
        if (count < 0) return Err<size_t>(HostError("read", path_));
        if (count == 0) break;
        done += static_cast<size_t>(count);
    }
    nx::g_stats.bytes_read += done;
    // Includes waiting for another thread that reads the same file
    if (const u64 ms = (nx::Now() - start) / 1000000; ms >= 100)
        REXLOG_WARN("Slow read: {} KB of '{}' took {} ms", done >> 10, string::PathToUTF8(path_.filename()), ms);
    return done;
}

Result<size_t> HostFile::Write(u64 offset, std::span<const u8> buffer) {
    std::lock_guard lock(MutexOf(native_));
    if (lseek(native_, static_cast<off_t>(offset), SEEK_SET) < 0) return Err<size_t>(HostError("seek", path_));
    g_last_write = armTicksToNs(armGetSystemTick());
    size_t done = 0;
    while (done < buffer.size()) {
        const ssize_t count = write(native_, buffer.data() + done, buffer.size() - done);
        if (count <= 0) return Err<size_t>(HostError("write", path_));
        done += static_cast<size_t>(count);
    }
    return done;
}

Result<void> HostFile::SetLength(u64 length) {
    std::lock_guard lock(MutexOf(native_));
    if (ftruncate(native_, static_cast<off_t>(length)) < 0) return Err(HostError("set length of", path_));
    return Ok();
}

Result<void> HostFile::Flush() const {
    if (fsync(native_) < 0) return Err(HostError("flush", path_));
    return Ok();
}

[[nodiscard]] Result<void> HostCreateNew(const std::filesystem::path& path) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd == -1) {
        const int error = errno;
        return Err(BuildError(CodeOf(error), std::format("cannot create host file '{}', {}", string::PathToUTF8(path), std::strerror(error))));
    }
    close(fd);
    return Ok();
}

[[nodiscard]] Result<void> HostMove(const std::filesystem::path& from, const std::filesystem::path& to, bool replace_existing) {
    struct stat st{};
    int error = 0;
    if (stat(to.c_str(), &st) == 0) {
        // Horizon doesn't rename over an existing file
        if (!replace_existing || S_ISDIR(st.st_mode)) error = EEXIST;
        else if (stat(from.c_str(), &st) != 0 || unlink(to.c_str()) != 0) error = errno;
    }
    if (!error && rename(from.c_str(), to.c_str()) != 0) error = errno;
    if (!error) return Ok();
    return Err(BuildError(CodeOf(error), std::format("cannot move '{}' to '{}', {}", string::PathToUTF8(from),
                                                     string::PathToUTF8(to), std::strerror(error))));
}

std::optional<HostFileStat> HostStat(const std::filesystem::path& path) {
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) return std::nullopt;
    return FromStat(path.filename(), st);
}

#ifdef __SWITCH__
// The names and sizes of a whole folder at once. A stat() per file opens each of them, which takes a minute for the
// 5,600 files of the game. Times don't come along; nothing looks at those of files found this way.
std::vector<HostFileStat> HostList(const std::filesystem::path& path) {
    const u64 start = nx::Now();
    std::vector<HostFileStat> result;
    FsFileSystem* sd = nullptr;
    char sd_path[FS_MAX_PATH];
    FsDir dir;
    if (fsdevTranslatePath(path.c_str(), &sd, sd_path) < 0 || !sd ||
        R_FAILED(fsFsOpenDirectory(sd, sd_path, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir)))
        return result;
    std::vector<FsDirectoryEntry> entries(128);
    s64 count = 0;
    while (R_SUCCEEDED(fsDirRead(&dir, &count, entries.size(), entries.data())) && count > 0) {
        for (s64 i = 0; i < count; i++) {
            HostFileStat info;
            info.name = entries[i].name;
            info.directory = entries[i].type == FsDirEntryType_Dir;
            info.size = info.directory ? 0 : static_cast<u64>(entries[i].file_size);
            info.create_time = info.access_time = info.write_time = ToFileTime(0);
            result.push_back(std::move(info));
        }
    }
    fsDirClose(&dir);
    if (const u64 ms = (nx::Now() - start) / 1000000; ms >= 50)
        REXLOG_INFO("Listing '{}': {} files, {} ms", string::PathToUTF8(path), result.size(), ms);
    return result;
}
#else
std::vector<HostFileStat> HostList(const std::filesystem::path& path) {
    std::vector<HostFileStat> result;
    DIR* dir = opendir(path.c_str());
    if (!dir) return result;
    while (const dirent* entry = readdir(dir)) {
        if (!std::strcmp(entry->d_name, ".") || !std::strcmp(entry->d_name, "..")) continue;
        struct stat st{};
        if (stat((path / entry->d_name).c_str(), &st) == 0) result.push_back(FromStat(entry->d_name, st));
    }
    closedir(dir);
    return result;
}
#endif

} // namespace rex::filesystem

namespace rex::memory {

namespace {

// Nothing can be mapped from a file here: this reads the range, and writes it back when it was opened for writing
class LoadedFile final : public MappedMemory {
public:
    LoadedFile(void* data, size_t size, std::filesystem::path path, size_t offset, bool writes)
        : MappedMemory(data, size), path_(std::move(path)), offset_(offset), writes_(writes) {}
    ~LoadedFile() override { Close(0); }

    void Close(u64 truncate_size) override {
        if (!data_) return;
        Flush();
        free(data_);
        data_ = nullptr;
        if (truncate_size && writes_) truncate(path_.c_str(), static_cast<off_t>(truncate_size));
    }

    void Flush() override {
        if (!writes_ || !data_) return;
        const int fd = open(path_.c_str(), O_WRONLY);
        if (fd < 0) return;
        if (lseek(fd, static_cast<off_t>(offset_), SEEK_SET) >= 0) {
            for (size_t done = 0; done < size_;) {
                const ssize_t count = write(fd, GetData() + done, size_ - done);
                if (count <= 0) break;
                done += static_cast<size_t>(count);
            }
        }
        close(fd);
    }

private:
    std::filesystem::path path_;
    size_t offset_;
    bool writes_;
};

} // namespace

std::unique_ptr<MappedMemory> MappedMemory::Open(const std::filesystem::path& path, Mode mode, size_t offset, size_t length) {
    const int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) return nullptr;
    struct stat st{};
    if (!length && fstat(fd, &st) == 0 && static_cast<size_t>(st.st_size) > offset) length = static_cast<size_t>(st.st_size) - offset;
    u8* data = length ? static_cast<u8*>(calloc(1, length)) : nullptr;
    bool ok = data && lseek(fd, static_cast<off_t>(offset), SEEK_SET) >= 0;
    for (size_t done = 0; ok && done < length;) {
        const ssize_t count = read(fd, data + done, length - done);
        if (count == 0) break;
        ok = count > 0;
        done += static_cast<size_t>(count);
    }
    close(fd);
    if (!ok) {
        free(data);
        return nullptr;
    }
    return std::make_unique<LoadedFile>(data, length, path, offset, mode == Mode::kReadWrite);
}

// For traces of the CPU, a debugging tool
std::unique_ptr<ChunkedMappedMemoryWriter> ChunkedMappedMemoryWriter::Open(const std::filesystem::path&, size_t, bool) {
    return nullptr;
}

} // namespace rex::memory
