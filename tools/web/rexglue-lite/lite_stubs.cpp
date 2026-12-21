// What the light recompiler needs from rexglue's platform layer but never really uses: no other process to lock out,
// one thread id, no debugger.
#include <rex/platform/process.h>
#include <rex/platform/thread.h>

namespace rex::platform {
namespace detail {
struct LockHandle {};
}  // namespace detail
InstanceLock::InstanceLock(std::unique_ptr<detail::LockHandle> handle) : handle_(std::move(handle)) {}
InstanceLock::InstanceLock(InstanceLock&& other) noexcept = default;
InstanceLock& InstanceLock::operator=(InstanceLock&& other) noexcept = default;
InstanceLock::~InstanceLock() = default;
Result<InstanceLock> InstanceLock::Acquire(std::string_view) {
  return InstanceLock(std::make_unique<detail::LockHandle>());
}
u32 GetCallerSystemThreadID() { return 1; }
void Break() {}
}  // namespace rex::platform

#if defined(__wasi__)
// One thread, which ends with the program: its thread_local objects need no destructors run.
extern "C" int __cxa_thread_atexit(void (*)(void*), void*, void*) { return 0; }
#endif
