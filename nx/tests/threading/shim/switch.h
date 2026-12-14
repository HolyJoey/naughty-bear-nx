// PC stand-ins for the kernel calls threading_nx.cpp uses. No thread suspension here.
#pragma once
#include <cstdint>
#include <climits>
#include <ctime>
#include <sched.h>
#include <unistd.h>
#include <linux/futex.h>
#include <sys/syscall.h>
using u8=uint8_t; using u32=uint32_t; using u64=uint64_t; using s32=int32_t; using s64=int64_t;
using Handle=u32; using Result=u32;
#define R_FAILED(r) ((r)!=0)
#define R_SUCCEEDED(r) ((r)==0)
enum { SignalType_Signal=0, ArbitrationType_WaitIfEqual=2, InfoType_CoreMask=0, InfoType_ThreadTickCount=25, YieldType_WithCoreMigration=-1 };
enum ThreadActivity { ThreadActivity_Runnable, ThreadActivity_Paused };
constexpr Handle CUR_PROCESS_HANDLE=1, CUR_THREAD_HANDLE=2;
struct ThreadContext { struct { u64 x; } pc; };
inline Result svcWaitForAddress(void* a,u32,s64 v,s64 t){ timespec ts{t/1000000000,t%1000000000}; return syscall(SYS_futex,a,FUTEX_WAIT_PRIVATE,(u32)v,t<0?nullptr:&ts,nullptr,0)?1:0; }
inline Result svcSignalToAddress(void* a,u32,s32,s32 n){ syscall(SYS_futex,a,FUTEX_WAKE_PRIVATE,n<=0?INT_MAX:n,nullptr,nullptr,0); return 0; }
inline Result svcSetThreadActivity(Handle,ThreadActivity){return 1;}
inline Result svcGetThreadContext3(ThreadContext*,Handle){return 1;}
inline Result svcSetThreadPriority(Handle,u32){return 0;}
inline Result svcSetThreadCoreMask(Handle,s32,u32){return 0;}
inline Result svcGetInfo(u64* o,u32,Handle,u64){*o=7;return 0;}
inline Result svcGetThreadId(u64* o,Handle){*o=syscall(SYS_gettid);return 0;}
inline void svcSleepThread(s64 n){ if(n<=0){sched_yield();return;} timespec ts{n/1000000000,n%1000000000}; nanosleep(&ts,nullptr); }
inline Handle threadGetCurHandle(){return 3;}
inline u64 armGetSystemTick(){ timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1000000000ull+t.tv_nsec; }
inline u64 armTicksToNs(u64 t){return t;}
