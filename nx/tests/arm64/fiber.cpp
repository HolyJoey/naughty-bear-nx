// The fibers of the port on an emulated ARM64 CPU (run.sh).

#include <rex/platform/thread.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

using rex::platform::Fiber;

static Fiber* g_main;
static Fiber* g_fibers[3];
static long g_steps = 0;

#define CHECK(x) \
    do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

// Enough live values that the compiler must keep some in preserved registers and on the stack
[[gnu::noinline]] static void Work(long seed, Fiber* next) {
    long a = seed, b = seed * 3, c = seed * 5, d = seed * 7, e = seed * 11, f = seed * 13, g = seed * 17, h = seed * 19;
    double p = seed * 0.5, q = seed * 0.25, r = seed * 1.5, s = seed * 2.5;
    for (int i = 0; i < 100; i++) {
        g_steps++;
        Fiber::SwitchTo(next);
        a++, b++, c++, d++, e++, f++, g++, h++;
        p += 1, q += 1, r += 1, s += 1;
    }
    CHECK(a == seed + 100 && b == seed * 3 + 100 && c == seed * 5 + 100 && d == seed * 7 + 100);
    CHECK(e == seed * 11 + 100 && f == seed * 13 + 100 && g == seed * 17 + 100 && h == seed * 19 + 100);
    CHECK(p == seed * 0.5 + 100 && q == seed * 0.25 + 100 && r == seed * 1.5 + 100 && s == seed * 2.5 + 100);
}

static void Entry(void* argument) {
    const long n = reinterpret_cast<long>(argument);
    CHECK(Fiber::GetCurrent() == g_fibers[n]);
    CHECK(reinterpret_cast<unsigned long>(__builtin_frame_address(0)) % 16 == 0);
    try {
        if (n == 1) throw std::runtime_error("on a fiber");
    } catch (const std::exception& e) {
        CHECK(std::string(e.what()) == "on a fiber");
    }
    for (;;) {
        Work(n + 1, n == 2 ? g_main : g_fibers[n + 1]);
        g_steps += 1000;
        Fiber::SwitchTo(n == 2 ? g_main : g_fibers[n + 1]);
    }
}

int main() {
    g_main = Fiber::ConvertCurrentThread();
    for (long i = 0; i < 3; i++) g_fibers[i] = Fiber::Create(0x8000, Entry, reinterpret_cast<void*>(i));
    Work(100, g_fibers[0]);
    Fiber::SwitchTo(g_fibers[0]);
    CHECK(g_steps == 400 + 3000);
    CHECK(Fiber::GetCurrent() == g_main);
    for (Fiber* fiber : g_fibers) fiber->Destroy();
    std::puts("fibers: ALL PASSED");
}
