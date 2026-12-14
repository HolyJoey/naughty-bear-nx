// Faults on the Switch: first the runtime's own handlers (write watches), then the __try blocks of the game, and for
// everything else a crash report in the log.

#include "fault_nx.h"

#include <rex/platform/exception_handler.h>
#include <rex/platform/process.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/ppc/seh.h>

#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <format>
#include <mutex>

#include <unistd.h>

#include <switch.h>

#include "base/crash_report.h"
#include "base/logger.h"

extern "C" char __start__[], __end__[];

namespace rex::platform {

namespace {

struct HandlerSlot {
    ExceptionHandler::Handler handler;
    void* data;
};

std::mutex g_handlers_mutex;
std::array<std::atomic<HandlerSlot*>, 8> g_handlers;

thread_local SEHThreadState t_seh;
thread_local const nx::Fault* t_reporting = nullptr; // the backtrace starts here

[[noreturn]] void Die(u64 pc, u64 address) {
    svcBreak(BreakReason_Panic, pc, address);
    svcExitProcess();
    __builtin_unreachable();
}

HostThreadContext ContextOf(const nx::Fault& fault) {
    HostThreadContext context;
    std::memcpy(context.x, fault.x, sizeof context.x);
    context.sp = fault.sp;
    context.pc = fault.pc;
    context.pstate = fault.pstate;
    context.fpsr = fault.fpsr;
    context.fpcr = fault.fpcr;
    static_assert(sizeof context.v == sizeof fault.v);
    std::memcpy(context.v, fault.v, sizeof context.v);
    return context;
}

void Apply(const HostThreadContext& context, nx::Fault& fault) {
    std::memcpy(fault.x, context.x, sizeof fault.x);
    fault.sp = context.sp;
    fault.pc = context.pc;
    std::memcpy(fault.v, context.v, sizeof fault.v);
}

bool IsIllegalInstruction(const nx::Fault& fault) {
    return fault.esr >> 26 == 0;
}

bool IsAccessViolation(const nx::Fault& fault) {
    const u32 kind = fault.esr >> 26;
    return fault.IsDataAbort() || (kind & 0x3E) == 0x20; // 0x20: fetching an instruction
}

[[noreturn]] void ResumeScope(SEHScope& scope) {
    t_seh.top = scope.outer;
    longjmp(scope.env, 1);
}

void OnFault(nx::Fault& fault) {
    HostThreadContext context = ContextOf(fault);
    Exception exception;
    if (IsAccessViolation(fault)) {
        using Operation = Exception::AccessViolationOperation;
        const Operation operation =
            !fault.IsDataAbort() ? Operation::kUnknown : fault.IsWrite() ? Operation::kWrite : Operation::kRead;
        exception.InitializeAccessViolation(&context, fault.address, operation);
    } else if (IsIllegalInstruction(fault)) {
        exception.InitializeIllegalInstruction(&context);
    }
    if (exception.GetCode() != Exception::Code::kInvalidException) {
        for (auto& entry : g_handlers) {
            const HandlerSlot* slot = entry.load(std::memory_order_acquire);
            if (slot && slot->handler(&exception, slot->data)) {
                Apply(context, fault);
                return;
            }
        }
    }

    SEHScope* scope = t_seh.top;
    if (scope && scope->host_depth == t_seh.host_depth && rex::ppc::IsRecompiledCode(fault.pc)) {
        t_seh.code = static_cast<u32>(IsAccessViolation(fault)        ? SEHException::kAccessViolation
                                      : IsIllegalInstruction(fault) ? SEHException::kIllegalInstruction
                                                                    : SEHException::kUnknown);
        t_seh.info[0] = fault.IsWrite() ? 1 : 0;
        t_seh.info[1] = fault.address;
        ResumeScope(*scope);
    }

    if (detail::IsCrashReporterInstalled()) {
        if (!detail::BeginReport()) {
            detail::WaitForOtherReport();
        } else {
            detail::UseRawOutput();
            t_reporting = &fault;
            detail::FaultReport report;
            report.kind = IsAccessViolation(fault)      ? "access violation"
                          : IsIllegalInstruction(fault) ? "illegal instruction"
                                                        : "exception";
            report.code = fault.esr;
            report.pc = fault.pc;
            report.context = &context;
            if (IsAccessViolation(fault)) {
                report.fault_address = fault.address;
                report.access = !fault.IsDataAbort() ? "execute" : fault.IsWrite() ? "write" : "read";
            }
            detail::ReportFault(report);
            detail::EndReport();
        }
    }
    Die(fault.pc, fault.address);
}

} // namespace

// --- Exception handlers -----------------------------------------------------------------------------------------

void ExceptionHandler::Install(Handler fn, void* data) {
    nx::SetFaultHandler(OnFault);
    std::lock_guard lock(g_handlers_mutex);
    for (auto& entry : g_handlers) {
        if (entry.load()) continue;
        entry.store(new HandlerSlot{fn, data}, std::memory_order_release);
        return;
    }
    std::abort();
}

void ExceptionHandler::Uninstall(Handler fn, void* data) {
    std::lock_guard lock(g_handlers_mutex);
    for (auto& entry : g_handlers) {
        const HandlerSlot* slot = entry.load();
        // The slot itself stays allocated: another thread may be reading it right now
        if (slot && slot->handler == fn && slot->data == data) entry.store(nullptr, std::memory_order_release);
    }
}

// --- __try blocks -----------------------------------------------------------------------------------------------

SEHThreadState& GetSEHThreadState() {
    return t_seh;
}

int SEHFilter(u32, void*) {
    return 0;
}

[[noreturn]] void SEHRethrow() {
    if (SEHScope* scope = t_seh.top; scope && scope->host_depth == t_seh.host_depth) ResumeScope(*scope);
    detail::WriteRaw(std::format("exception {:#x} at {:#x} left the last __try block", t_seh.code, t_seh.info[1]));
    detail::LogBacktrace();
    Die(0, t_seh.info[1]);
}

void SEHInitialize() {
    nx::SetFaultHandler(OnFault);
}

// --- Crash reports ----------------------------------------------------------------------------------------------

void PrepareThreadForCrash() {}

namespace detail {

[[nodiscard]] Result<void> InstallPlatform() {
    nx::SetFaultHandler(OnFault);
    return Ok();
}

void UninstallPlatform() {}

bool IsReadable(u64 address, u64 size) {
    const u64 end = address + size;
    while (address < end) {
        MemoryInfo info;
        u32 page;
        if (R_FAILED(svcQueryMemory(&info, &page, address)) || !(info.perm & Perm_R)) return false;
        address = info.addr + info.size;
    }
    return true;
}

void WriteRaw(std::string_view text) {
    svcOutputDebugString(text.data(), text.size());
    for (const int fd : {STDERR_FILENO, log::GetLoggerInstance().GetCrashFD()}) {
        if (fd < 0) continue;
        (void)write(fd, text.data(), text.size());
        (void)write(fd, "\n", 1);
        (void)fsync(fd);
    }
}

// The offset is the address in the .elf, for addr2line
std::string_view DescribeCode(u64 address, std::span<char> out) {
    const auto start = reinterpret_cast<u64>(__start__);
    if (address < start || address >= reinterpret_cast<u64>(__end__)) return {};
    const auto result = std::format_to_n(out.data(), static_cast<std::ptrdiff_t>(out.size()), "elf+{:#x}", address - start);
    return {out.data(), std::min(static_cast<size_t>(result.size), out.size())};
}

void LogBacktrace() {
    u32 index = 0;
    auto frame = reinterpret_cast<const u64*>(__builtin_frame_address(0));
    if (t_reporting) {
        WriteBacktraceFrame(index++, t_reporting->pc);
        WriteBacktraceFrame(index++, t_reporting->x[30]);
        frame = reinterpret_cast<const u64*>(t_reporting->x[29]);
    }
    while (index < 32 && frame && reinterpret_cast<u64>(frame) % 8 == 0 && IsReadable(reinterpret_cast<u64>(frame), 16)) {
        if (!frame[1]) break;
        WriteBacktraceFrame(index++, frame[1]);
        const auto next = reinterpret_cast<const u64*>(frame[0]);
        if (next <= frame) break;
        frame = next;
    }
}

} // namespace detail

bool IsDebuggerAttached() {
    u64 attached = 0;
    svcGetInfo(&attached, InfoType_DebuggerAttached, INVALID_HANDLE, 0);
    return attached != 0;
}

void Break() {
    if (IsDebuggerAttached()) __builtin_debugtrap();
}

} // namespace rex::platform
