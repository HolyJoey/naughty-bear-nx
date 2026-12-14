// Threads and waiting on the Switch: events, semaphores, mutants, timers and threads with the rules of Windows and the
// Xbox 360.
//
// All objects share one small lock. Whoever signals an object also finishes the waits it satisfies (it takes the
// signal on the waiter's behalf and wakes only that thread). So no thread wakes up for nothing, a pulse can't be missed,
// and a wait for several objects takes all of them at once or none.

#include <rex/platform/sync.h>
#include <rex/platform/thread.h>
#include <rex/platform/timer.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <mutex>
#include <span>

#include <pthread.h>
#include <switch.h>

namespace rex::platform {

namespace {

// --- The lock ---------------------------------------------------------------------------------------------------
// Not a libnx Mutex: that one is handed over to the next thread in line, and a suspended thread must never get it.

class SmallLock {
public:
    void lock() {
        u32 expected = 0;
        if (state_.compare_exchange_strong(expected, 1, std::memory_order_acquire)) return;
        while (state_.exchange(2, std::memory_order_acquire) != 0)
            svcWaitForAddress(&state_, ArbitrationType_WaitIfEqual, 2, -1);
    }
    void unlock() {
        // Wakes all: a single woken thread could be a suspended one, and the rest would sleep on
        if (state_.exchange(0, std::memory_order_release) == 2) svcSignalToAddress(&state_, SignalType_Signal, 0, -1);
    }

private:
    std::atomic<u32> state_{0};
};

constinit SmallLock g_lock;
using Guard = std::lock_guard<SmallLock>;

// --- Objects and waits ------------------------------------------------------------------------------------------

class Object;
struct ThreadState;

struct Wait_ {
    std::span<Object* const> objects;
    bool all = false;
    bool alertable = false;
    ThreadState* thread = nullptr;
    WaitResult result = WaitResult::kTimeout;
    size_t index = 0;
    std::atomic<u32> done{0};

    void Finish(WaitResult why, size_t which) {
        result = why;
        index = which;
        done.store(1, std::memory_order_release);
        svcSignalToAddress(&done, SignalType_Signal, 0, 1);
    }
};

// Everything here is called with g_lock held
class Object {
public:
    virtual ~Object() = default;
    virtual bool IsSignaledFor(const ThreadState* thread) const = 0;
    // Takes the signal for a wait that ends. True when a mutant was abandoned by its owner.
    virtual bool Take(ThreadState* thread) = 0;

    void AddWaiter(Wait_* wait) { waiters_.push_back(wait); }
    void RemoveWaiter(Wait_* wait) { std::erase(waiters_, wait); }

    // Finishes the waits this object's signal allows, oldest first
    void Wake();

private:
    std::vector<Wait_*> waiters_;
};

struct ThreadState final : Object {
    bool IsSignaledFor(const ThreadState*) const override { return finished; }
    bool Take(ThreadState*) override { return false; }

    Handle handle = 0;
    u64 id = 0;
    Thread* face = nullptr; // the Thread object others hold, null once it's gone
    bool started = false;
    bool finished = false;
    bool paused = false; // stopped by the kernel, as opposed to waiting at its start
    u32 suspend_count = 0;
    std::atomic<u32> gate{0};
    i32 priority = ThreadPriority::kNormal;
    u64 affinity = 7;
    std::deque<rex::MoveOnlyFunction<void()>> callbacks;
    Wait_* waiting = nullptr;
    std::vector<class MutantObject*> owned;
};

bool TryTake(Wait_& wait, WaitResult& result, size_t& index) {
    if (wait.objects.empty()) return false;
    if (wait.all) {
        for (Object* object : wait.objects)
            if (!object->IsSignaledFor(wait.thread)) return false;
        result = WaitResult::kSuccess;
        index = 0;
        for (size_t i = 0; i < wait.objects.size(); i++) {
            if (wait.objects[i]->Take(wait.thread) && result == WaitResult::kSuccess) {
                result = WaitResult::kAbandoned;
                index = i;
            }
        }
        return true;
    }
    for (size_t i = 0; i < wait.objects.size(); i++) {
        if (!wait.objects[i]->IsSignaledFor(wait.thread)) continue;
        result = wait.objects[i]->Take(wait.thread) ? WaitResult::kAbandoned : WaitResult::kSuccess;
        index = i;
        return true;
    }
    return false;
}

void Unregister(Wait_& wait) {
    for (Object* object : wait.objects) object->RemoveWaiter(&wait);
    wait.thread->waiting = nullptr;
}

void Object::Wake() {
    for (size_t i = 0; i < waiters_.size();) {
        Wait_* wait = waiters_[i];
        WaitResult result;
        size_t index;
        if (!TryTake(*wait, result, index)) {
            i++;
            continue;
        }
        Unregister(*wait); // also takes it out of waiters_
        wait->Finish(result, index);
    }
}

// --- The calling thread -----------------------------------------------------------------------------------------

thread_local std::shared_ptr<ThreadState> t_state;
thread_local std::unique_ptr<Thread> t_own_face; // for threads Thread::Create didn't start
thread_local bool t_catches_exit = false;

void Finished(ThreadState& state);

struct ForeignThreadEnd {
    bool armed = false;
    ~ForeignThreadEnd() {
        if (armed && t_state) Finished(*t_state);
    }
};
thread_local ForeignThreadEnd t_foreign_end;

ThreadState& Self() {
    if (!t_state) {
        auto state = std::make_shared<ThreadState>();
        state->handle = threadGetCurHandle();
        svcGetThreadId(&state->id, CUR_THREAD_HANDLE);
        state->started = true;
        t_state = std::move(state);
        t_foreign_end.armed = true;
    }
    return *t_state;
}

// Runs the queued callbacks. Called without the lock.
bool RunCallbacks(ThreadState& self) {
    bool ran = false;
    for (;;) {
        rex::MoveOnlyFunction<void()> callback;
        {
            Guard guard(g_lock);
            if (self.callbacks.empty()) return ran;
            callback = std::move(self.callbacks.front());
            self.callbacks.pop_front();
        }
        callback();
        ran = true;
    }
}

constexpr s64 kForever = -1;

s64 ToNs(std::chrono::milliseconds timeout) {
    if (timeout >= std::chrono::milliseconds(INT64_MAX / 1000000)) return kForever;
    return std::max<s64>(timeout.count(), 0) * 1000000;
}

// Signals an object in the same step as the wait starts (SignalAndWait)
using Before = bool (*)(Object*);

std::pair<WaitResult, size_t> WaitFor(std::span<Object* const> objects, bool all, bool alertable, s64 timeout_ns,
                                      Object* to_signal = nullptr, Before signal = nullptr) {
    ThreadState& self = Self();
    Wait_ wait;
    wait.objects = objects;
    wait.all = all;
    wait.alertable = alertable;
    wait.thread = &self;
    {
        Guard guard(g_lock);
        if (signal && !signal(to_signal)) return {WaitResult::kFailed, 0};
        if (alertable && !self.callbacks.empty()) {
            wait.result = WaitResult::kUserCallback;
            wait.done = 1;
        } else if (WaitResult result; TryTake(wait, result, wait.index)) {
            return {result, wait.index};
        } else if (timeout_ns == 0) {
            return {WaitResult::kTimeout, 0};
        } else {
            for (Object* object : objects) object->AddWaiter(&wait);
            self.waiting = &wait;
        }
    }

    const u64 start = armGetSystemTick();
    while (!wait.done.load(std::memory_order_acquire)) {
        s64 left = kForever;
        if (timeout_ns != kForever) {
            left = timeout_ns - static_cast<s64>(armTicksToNs(armGetSystemTick() - start));
            if (left <= 0) {
                Guard guard(g_lock);
                if (!wait.done.load(std::memory_order_relaxed)) {
                    Unregister(wait);
                    wait.result = WaitResult::kTimeout;
                    wait.done = 1;
                }
                break;
            }
        }
        svcWaitForAddress(&wait.done, ArbitrationType_WaitIfEqual, 0, left);
    }
    {
        // Finish() still touches the wait after setting done. Once the lock is ours, it is through.
        Guard guard(g_lock);
    }
    if (wait.result == WaitResult::kUserCallback) RunCallbacks(self);
    return {wait.result, wait.index};
}

Object* ObjectOf(WaitHandle* handle) {
    return static_cast<Object*>(handle->GetNativeHandle());
}

// --- Event, semaphore, mutant -----------------------------------------------------------------------------------

class EventObject final : public Event, public Object {
public:
    EventObject(bool manual, bool signaled) : manual_(manual), signaled_(signaled) {}

    void* GetNativeHandle() const override { return const_cast<Object*>(static_cast<const Object*>(this)); }

    bool Set() override {
        Guard guard(g_lock);
        return SetLocked();
    }
    bool SetLocked() {
        const bool before = std::exchange(signaled_, true);
        Wake();
        return before;
    }
    bool Reset() override {
        Guard guard(g_lock);
        return std::exchange(signaled_, false);
    }
    bool Pulse() override {
        Guard guard(g_lock);
        const bool before = SetLocked();
        signaled_ = false;
        return before;
    }

    bool IsSignaledFor(const ThreadState*) const override { return signaled_; }
    bool Take(ThreadState*) override {
        if (!manual_) signaled_ = false;
        return false;
    }

private:
    const bool manual_;
    bool signaled_;
};

class SemaphoreObject final : public Semaphore, public Object {
public:
    SemaphoreObject(int count, int maximum) : count_(count), maximum_(maximum) {}

    void* GetNativeHandle() const override { return const_cast<Object*>(static_cast<const Object*>(this)); }

    bool Release(int release_count, int* out_previous_count) override {
        Guard guard(g_lock);
        return ReleaseLocked(release_count, out_previous_count);
    }
    bool ReleaseLocked(int release_count, int* out_previous_count) {
        if (release_count < 1 || release_count > maximum_ - count_) return false;
        if (out_previous_count) *out_previous_count = count_;
        count_ += release_count;
        Wake();
        return true;
    }

    bool IsSignaledFor(const ThreadState*) const override { return count_ > 0; }
    bool Take(ThreadState*) override {
        count_--;
        return false;
    }

private:
    int count_;
    const int maximum_;
};

class MutantObject final : public Mutant, public Object {
public:
    explicit MutantObject(bool initial_owner) {
        if (!initial_owner) return;
        ThreadState& self = Self();
        Guard guard(g_lock);
        Take(&self);
    }
    ~MutantObject() override {
        Guard guard(g_lock);
        if (owner_) std::erase(owner_->owned, this);
    }

    void* GetNativeHandle() const override { return const_cast<Object*>(static_cast<const Object*>(this)); }

    bool Release() override {
        ThreadState& self = Self();
        Guard guard(g_lock);
        return ReleaseLocked(self);
    }
    bool ReleaseLocked(ThreadState& self) {
        if (owner_ != &self) return false;
        if (--count_ == 0) {
            std::erase(self.owned, this);
            owner_ = nullptr;
            Wake();
        }
        return true;
    }
    // The owner ended. It takes this out of its own list.
    void Abandon() {
        owner_ = nullptr;
        count_ = 0;
        abandoned_ = true;
        Wake();
    }

    bool IsSignaledFor(const ThreadState* thread) const override { return !owner_ || owner_ == thread; }
    bool Take(ThreadState* thread) override {
        if (count_++ == 0) {
            owner_ = thread;
            thread->owned.push_back(this);
        }
        return std::exchange(abandoned_, false);
    }

private:
    ThreadState* owner_ = nullptr;
    u32 count_ = 0;
    bool abandoned_ = false;
};

void Finished(ThreadState& state) {
    Guard guard(g_lock);
    for (MutantObject* mutant : std::exchange(state.owned, {})) mutant->Abandon();
    state.callbacks.clear();
    state.finished = true;
    state.Wake();
}

// --- Timer ------------------------------------------------------------------------------------------------------

class TimerObject final : public Timer, public Object {
public:
    explicit TimerObject(bool manual) : manual_(manual) {}
    ~TimerObject() override { Stop(); }

    void* GetNativeHandle() const override { return const_cast<Object*>(static_cast<const Object*>(this)); }

    bool SetOnceAfter(rex::HundredNanoseconds rel_time, std::function<void()> callback) override {
        return SetOnceAt(SteadyClock::now() + std::chrono::duration_cast<SteadyClock::duration>(rel_time), std::move(callback));
    }
    bool SetOnceAt(WindowsClock::time_point due_time, std::function<void()> callback) override {
        return SetOnceAt(ToSteady(due_time), std::move(callback));
    }
    bool SetOnceAt(SteadyClock::time_point due_time, std::function<void()> callback) override {
        return Arm(due_time, {}, std::move(callback));
    }
    bool SetRepeatingAfter(rex::HundredNanoseconds rel_time, std::chrono::milliseconds period,
                           std::function<void()> callback) override {
        return SetRepeatingAt(SteadyClock::now() + std::chrono::duration_cast<SteadyClock::duration>(rel_time), period,
                              std::move(callback));
    }
    bool SetRepeatingAt(WindowsClock::time_point due_time, std::chrono::milliseconds period,
                        std::function<void()> callback) override {
        return SetRepeatingAt(ToSteady(due_time), period, std::move(callback));
    }
    bool SetRepeatingAt(SteadyClock::time_point due_time, std::chrono::milliseconds period,
                        std::function<void()> callback) override {
        return Arm(due_time, period, std::move(callback));
    }
    bool Cancel() override {
        Stop();
        return true;
    }
    bool Reset() override {
        Stop();
        Guard guard(g_lock);
        callback_ = nullptr;
        signaled_ = false;
        return true;
    }

    bool IsSignaledFor(const ThreadState*) const override { return signaled_; }
    bool Take(ThreadState*) override {
        if (!manual_) signaled_ = false;
        return false;
    }

private:
    static SteadyClock::time_point ToSteady(WindowsClock::time_point due_time) {
        return SteadyClock::now() + std::chrono::duration_cast<SteadyClock::duration>(due_time - WindowsClock::now());
    }

    bool Arm(SteadyClock::time_point due, std::chrono::milliseconds period, std::function<void()> callback) {
        Stop();
        {
            Guard guard(g_lock);
            callback_ = std::move(callback);
            signaled_ = false;
        }
        auto item = period.count() > 0 ? QueueTimerRecurring(&Fire, this, due, period) : QueueTimerOnce(&Fire, this, due);
        std::lock_guard lock(item_mutex_);
        item_ = std::move(item);
        return true;
    }

    // Returns once the callback no longer runs. Never called with a lock: the callback takes g_lock itself.
    void Stop() {
        std::shared_ptr<TimerQueueWaitItem> item;
        {
            std::lock_guard lock(item_mutex_);
            item = item_.lock();
            item_.reset();
        }
        if (item) item->Disarm();
    }

    static void Fire(void* userdata) {
        auto* timer = static_cast<TimerObject*>(userdata);
        std::function<void()> callback;
        {
            Guard guard(g_lock);
            timer->signaled_ = true;
            timer->Wake();
            callback = timer->callback_;
        }
        if (callback) callback();
    }

    const bool manual_;
    bool signaled_ = false;
    std::function<void()> callback_;
    std::mutex item_mutex_;
    std::weak_ptr<TimerQueueWaitItem> item_;
};

// --- Threads ----------------------------------------------------------------------------------------------------

// Horizon shares a core fairly between threads only at its lowest priority, 0x3B. Above it, a thread runs until it
// waits. Games spin, so everything up to normal goes to 0x3B.
int ToHorizonPriority(i32 priority) {
    if (priority >= ThreadPriority::kHighest) return 0x2B;
    if (priority > ThreadPriority::kNormal) return 0x2E;
    return 0x3B;
}

void ApplyAffinity(Handle handle, u64 mask) {
    u64 allowed = 0;
    svcGetInfo(&allowed, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    mask &= allowed;
    if (!mask) mask = allowed;
    // One core asked for: start there, but let the kernel move the thread when another core is idle
    const int preferred = __builtin_ctzll(mask);
    const bool single = (mask & (mask - 1)) == 0;
    svcSetThreadCoreMask(handle, preferred, static_cast<u32>(single ? allowed : mask));
}

class ThreadObject final : public Thread {
public:
    explicit ThreadObject(std::shared_ptr<ThreadState> state) : state_(std::move(state)) {
        Guard guard(g_lock);
        state_->face = this;
    }
    ~ThreadObject() override {
        Guard guard(g_lock);
        if (state_->face == this) state_->face = nullptr;
    }

    void* GetNativeHandle() const override { return static_cast<Object*>(state_.get()); }
    u32 GetSystemID() const override { return static_cast<u32>(state_->id); }

    i32 GetPriority() override { return state_->priority; }
    void SetPriority(i32 new_priority) override {
        Guard guard(g_lock);
        state_->priority = new_priority;
        if (IsAlive()) svcSetThreadPriority(state_->handle, ToHorizonPriority(new_priority));
    }

    u64 GetAffinityMask() override { return state_->affinity; }
    void SetAffinityMask(u64 new_affinity_mask) override {
        Guard guard(g_lock);
        state_->affinity = new_affinity_mask;
        if (IsAlive()) ApplyAffinity(state_->handle, new_affinity_mask);
    }

    void QueueUserCallback(rex::MoveOnlyFunction<void()> callback) override {
        Guard guard(g_lock);
        if (state_->finished) return;
        state_->callbacks.push_back(std::move(callback));
        if (Wait_* wait = state_->waiting; wait && wait->alertable) {
            Unregister(*wait);
            wait->Finish(WaitResult::kUserCallback, 0);
        }
    }

    bool Resume(u32* out_previous_suspend_count) override {
        Guard guard(g_lock);
        ThreadState& state = *state_;
        if (out_previous_suspend_count) *out_previous_suspend_count = state.suspend_count;
        if (state.suspend_count == 0 || state.finished) return false;
        if (--state.suspend_count == 0) {
            if (std::exchange(state.paused, false)) {
                svcSetThreadActivity(state.handle, ThreadActivity_Runnable);
            } else {
                state.gate.store(1, std::memory_order_release);
                svcSignalToAddress(&state.gate, SignalType_Signal, 0, 1);
            }
        }
        return true;
    }

    bool Suspend(u32* out_previous_suspend_count) override {
        ThreadState& state = *state_;
        const bool self = t_state.get() == &state;
        {
            Guard guard(g_lock);
            if (state.finished) return false;
            if (out_previous_suspend_count) *out_previous_suspend_count = state.suspend_count;
            if (state.suspend_count++ > 0) return true;
            if (!self) {
                // The lock is ours, so the thread can't be stopped while it holds it
                if (state.started && R_SUCCEEDED(svcSetThreadActivity(state.handle, ThreadActivity_Paused))) state.paused = true;
                return true;
            }
            state.gate = 0;
        }
        WaitAtGate(state);
        return true;
    }

    // Horizon lets nobody change where another thread runs
    bool Redirect(RedirectFilter, void*, void (*)()) override { return false; }

    bool SuspendIf(RedirectFilter filter, void* context) override {
        ThreadState& state = *state_;
        if (t_state.get() == &state) return false;
        Guard guard(g_lock);
        if (!IsAlive()) return false;
        if (state.suspend_count > 0) return false;
        if (R_FAILED(svcSetThreadActivity(state.handle, ThreadActivity_Paused))) return false;
        ThreadContext registers;
        if (R_FAILED(svcGetThreadContext3(&registers, state.handle)) || !filter(registers.pc.x, context)) {
            svcSetThreadActivity(state.handle, ThreadActivity_Runnable);
            return false;
        }
        state.suspend_count = 1;
        state.paused = true;
        return true;
    }

    static void WaitAtGate(ThreadState& state) {
        while (state.gate.load(std::memory_order_acquire) == 0) svcWaitForAddress(&state.gate, ArbitrationType_WaitIfEqual, 0, -1);
    }

private:
    bool IsAlive() const { return state_->started && !state_->finished; }

    const std::shared_ptr<ThreadState> state_;
};

// libnx can't detach threads: the stack of an ended one is only freed by joining it. They wait here until then.
std::vector<pthread_t> g_ended;

void FreeEndedThreads() {
    std::vector<pthread_t> ended;
    {
        Guard guard(g_lock);
        ended.swap(g_ended);
    }
    for (pthread_t thread : ended) pthread_join(thread, nullptr);
}

struct StartData {
    std::shared_ptr<ThreadState> state;
    rex::MoveOnlyFunction<void()> routine;
};

void* ThreadMain(void* parameter) {
    std::unique_ptr<StartData> data(static_cast<StartData*>(parameter));
    t_state = data->state;
    ThreadState& self = *t_state;
    rex::MoveOnlyFunction<void()> routine = std::move(data->routine);
    data.reset();

    bool suspended;
    {
        Guard guard(g_lock);
        self.handle = threadGetCurHandle();
        svcGetThreadId(&self.id, CUR_THREAD_HANDLE);
        self.started = true;
        // Both may have been set before the thread got this far
        svcSetThreadPriority(self.handle, ToHorizonPriority(self.priority));
        ApplyAffinity(self.handle, self.affinity);
        suspended = self.suspend_count > 0;
    }
    PrepareThreadForCrash();
    if (suspended) ThreadObject::WaitAtGate(self);

    t_catches_exit = true;
    try {
        routine();
    } catch (const ThreadStop&) {
    }
    t_catches_exit = false;
    routine = nullptr;

    detail::RemoveThread();
    {
        Guard guard(g_lock);
        g_ended.push_back(pthread_self());
    }
    Finished(self);
    return nullptr;
}

} // namespace

// --- Waiting ----------------------------------------------------------------------------------------------------

WaitResult Wait(WaitHandle* wait_handle, bool is_alertable, std::chrono::milliseconds timeout) {
    Object* const object = ObjectOf(wait_handle);
    return WaitFor({&object, 1}, false, is_alertable, ToNs(timeout)).first;
}

WaitResult SignalAndWait(WaitHandle* wait_handle_to_signal, WaitHandle* wait_handle_to_wait_on, bool is_alertable,
                         std::chrono::milliseconds timeout) {
    Object* const object = ObjectOf(wait_handle_to_wait_on);
    const auto signal = [](Object* target) {
        if (auto* event = dynamic_cast<EventObject*>(target)) return event->SetLocked(), true;
        if (auto* semaphore = dynamic_cast<SemaphoreObject*>(target)) return semaphore->ReleaseLocked(1, nullptr);
        if (auto* mutant = dynamic_cast<MutantObject*>(target)) return mutant->ReleaseLocked(*t_state);
        return false;
    };
    return WaitFor({&object, 1}, false, is_alertable, ToNs(timeout), ObjectOf(wait_handle_to_signal), signal).first;
}

std::pair<WaitResult, size_t> WaitMultiple(WaitHandle* wait_handles[], size_t wait_handle_count, bool wait_all,
                                           bool is_alertable, std::chrono::milliseconds timeout) {
    constexpr size_t kMaximum = 64; // as on Windows and the 360
    if (wait_handle_count == 0 || wait_handle_count > kMaximum) return {WaitResult::kFailed, 0};
    Object* objects[kMaximum];
    for (size_t i = 0; i < wait_handle_count; i++) objects[i] = ObjectOf(wait_handles[i]);
    return WaitFor({objects, wait_handle_count}, wait_all, is_alertable, ToNs(timeout));
}

std::unique_ptr<Event> Event::CreateManualResetEvent(bool initial_state) {
    return std::make_unique<EventObject>(true, initial_state);
}

std::unique_ptr<Event> Event::CreateAutoResetEvent(bool initial_state) {
    return std::make_unique<EventObject>(false, initial_state);
}

std::unique_ptr<Semaphore> Semaphore::Create(int initial_count, int maximum_count) {
    if (initial_count < 0 || maximum_count <= 0 || initial_count > maximum_count) return nullptr;
    return std::make_unique<SemaphoreObject>(initial_count, maximum_count);
}

std::unique_ptr<Mutant> Mutant::Create(bool initial_owner) {
    return std::make_unique<MutantObject>(initial_owner);
}

std::unique_ptr<Timer> Timer::CreateManualResetTimer() {
    return std::make_unique<TimerObject>(true);
}

std::unique_ptr<Timer> Timer::CreateSynchronizationTimer() {
    return std::make_unique<TimerObject>(false);
}

// --- Threads ----------------------------------------------------------------------------------------------------

std::unique_ptr<Thread> Thread::Create(CreationParameters params, rex::MoveOnlyFunction<void()> start_routine) {
    FreeEndedThreads();
    auto state = std::make_shared<ThreadState>();
    state->suspend_count = params.create_suspended ? 1 : 0;
    if (params.initial_priority) state->priority = params.initial_priority;
    auto data = std::make_unique<StartData>(StartData{state, std::move(start_routine)});

    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0) return nullptr;
    pthread_attr_setstacksize(&attributes, (params.stack_size + 0xFFF) & ~size_t{0xFFF});
    detail::AddThread();
    pthread_t thread;
    const int error = pthread_create(&thread, &attributes, &ThreadMain, data.get());
    pthread_attr_destroy(&attributes);
    if (error != 0) {
        detail::RemoveThread();
        return nullptr;
    }
    (void)data.release();
    return std::make_unique<ThreadObject>(std::move(state));
}

Thread* Thread::GetCallingThread() {
    ThreadState& self = Self();
    if (!self.face) t_own_face = std::make_unique<ThreadObject>(t_state);
    return self.face;
}

void Thread::Exit(int exit_code) {
    if (!t_catches_exit) std::abort();
    throw ThreadStop{exit_code};
}

void WidenProcessAffinity() {}

u32 GetCallerSystemThreadID() {
    thread_local u64 id = 0;
    if (!id) svcGetThreadId(&id, CUR_THREAD_HANDLE);
    return static_cast<u32>(id);
}

// Horizon threads have no names. SetName keeps the one shown in logs.
void SetCurrentThreadName(const std::string_view) {}

void SetCurrentThreadPriority(i32 priority) {
    svcSetThreadPriority(CUR_THREAD_HANDLE, ToHorizonPriority(priority));
}

void MaybeYield() {
    svcSleepThread(YieldType_WithCoreMigration);
    SyncMemory();
}

void SyncMemory() {
    std::atomic_thread_fence(std::memory_order_seq_cst);
}

void SleepFor(std::chrono::microseconds duration) {
    if (duration.count() <= 0)
        MaybeYield();
    else
        svcSleepThread(duration.count() * 1000);
}

SleepResult AlertableSleep(std::chrono::microseconds duration) {
    const s64 ns = duration.count() > INT64_MAX / 1000 ? kForever : std::max<s64>(duration.count(), 0) * 1000;
    if (WaitFor({}, false, true, ns).first == WaitResult::kUserCallback) return SleepResult::kAlerted;
    if (ns == 0) MaybeYield();
    return SleepResult::kSuccess;
}

std::chrono::milliseconds GetCurrentThreadCPUTime() {
    u64 ticks = 0;
    svcGetInfo(&ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX);
    return std::chrono::milliseconds(armTicksToNs(ticks) / 1000000);
}

TLSHandle AllocateTLSHandle() {
    pthread_key_t key;
    return pthread_key_create(&key, nullptr) == 0 ? static_cast<TLSHandle>(key) : kInvalidTLSHandle;
}

bool FreeTLSHandle(TLSHandle handle) {
    return pthread_key_delete(static_cast<pthread_key_t>(handle)) == 0;
}

uintptr_t GetTLSValue(TLSHandle handle) {
    return reinterpret_cast<uintptr_t>(pthread_getspecific(static_cast<pthread_key_t>(handle)));
}

bool SetTLSValue(TLSHandle handle, uintptr_t value) {
    return pthread_setspecific(static_cast<pthread_key_t>(handle), reinterpret_cast<void*>(value)) == 0;
}

} // namespace rex::platform
