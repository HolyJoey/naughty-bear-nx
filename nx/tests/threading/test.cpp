#include <rex/platform/thread.h>
#include <rex/platform/timer.h>
#include <cstdio>
#include <cstdlib>
#include <atomic>
using namespace rex::platform; using namespace std::chrono_literals;
#define CHECK(c) do{ if(!(c)){ std::printf("FAILED line %d: %s\n",__LINE__,#c); std::exit(1);} }while(0)
namespace rex::platform { void PrepareThreadForCrash(){} namespace detail{ std::atomic<int> n{0}; void AddThread(){n++;} void RemoveThread(){n--;} u64 GetThreadCount(){return n;} } }
static std::unique_ptr<Thread> Go(auto f, bool susp=false){ Thread::CreationParameters p; p.stack_size=256*1024; p.create_suspended=susp; auto t=Thread::Create(p,f); CHECK(t); return t; }
int main(){
  { auto a=Event::CreateAutoResetEvent(true); CHECK(Wait(a.get(),false,0ms)==WaitResult::kSuccess); CHECK(Wait(a.get(),false,0ms)==WaitResult::kTimeout);
    auto t0=std::chrono::steady_clock::now(); CHECK(Wait(a.get(),false,30ms)==WaitResult::kTimeout); CHECK(std::chrono::steady_clock::now()-t0>=30ms);
    CHECK(!a->Set()); CHECK(a->Set()); CHECK(a->Reset()); auto m=Event::CreateManualResetEvent(true); CHECK(Wait(m.get(),false,0ms)==WaitResult::kSuccess); CHECK(Wait(m.get(),false,0ms)==WaitResult::kSuccess); }
  { auto s=Semaphore::Create(1,3); int p=-1; CHECK(s->Release(2,&p)&&p==1); CHECK(!s->Release(1,&p)); for(int i=0;i<3;i++) CHECK(Wait(s.get(),false,0ms)==WaitResult::kSuccess); CHECK(Wait(s.get(),false,0ms)==WaitResult::kTimeout); CHECK(!Semaphore::Create(4,3)); }
  { // wait-all takes nothing until all are there
    auto a=Event::CreateAutoResetEvent(true), b=Event::CreateAutoResetEvent(false); WaitHandle* h[]{a.get(),b.get()};
    CHECK(WaitMultiple(h,2,true,false,10ms).first==WaitResult::kTimeout); CHECK(Wait(a.get(),false,0ms)==WaitResult::kSuccess);
    b->Set(); auto r=WaitMultiple(h,2,false,false,0ms); CHECK(r.first==WaitResult::kSuccess&&r.second==1); }
  { // mutant: recursion, foreign release, abandonment
    auto m=Mutant::Create(true); CHECK(Wait(m.get(),false,0ms)==WaitResult::kSuccess); bool other=true; WaitResult w{};
    auto t=Go([&]{ other=m->Release(); w=Wait(m.get(),false,0ms); }); CHECK(Wait(t.get(),false)==WaitResult::kSuccess); CHECK(!other&&w==WaitResult::kTimeout);
    CHECK(m->Release()); CHECK(m->Release()); CHECK(!m->Release());
    t=Go([&]{ (void)Wait(m.get(),false); }); CHECK(Wait(t.get(),false)==WaitResult::kSuccess); CHECK(Wait(m.get(),false)==WaitResult::kAbandoned); CHECK(m->Release()); CHECK(Wait(m.get(),false)==WaitResult::kSuccess); m->Release(); }
  { // pulse reaches every current waiter
    auto m=Event::CreateManualResetEvent(false); std::atomic<int> n{0}; std::vector<std::unique_ptr<Thread>> ts; for(int i=0;i<6;i++) ts.push_back(Go([&]{ if(Wait(m.get(),false,5s)==WaitResult::kSuccess) n++; }));
    SleepFor(100ms); m->Pulse(); for(auto&t:ts) CHECK(Wait(t.get(),false)==WaitResult::kSuccess); CHECK(n==6); CHECK(Wait(m.get(),false,0ms)==WaitResult::kTimeout); }
  { // user callbacks, suspended start, exit by exception
    auto never=Event::CreateManualResetEvent(false); std::atomic<int> ran{0}; WaitResult w{}; SleepResult s{};
    auto t=Go([&]{ w=Wait(never.get(),true); s=AlertableSleep(5s); Thread::Exit(3); ran=100; },true); SleepFor(20ms); CHECK(Wait(t.get(),false,0ms)==WaitResult::kTimeout);
    t->QueueUserCallback([&]{ran++;}); u32 c=0; CHECK(t->Resume(&c)&&c==1); CHECK(!t->Resume()); SleepFor(50ms); CHECK(ran==1); t->QueueUserCallback([&]{ran++;}); CHECK(Wait(t.get(),false,2s)==WaitResult::kSuccess); CHECK(ran==2&&w==WaitResult::kUserCallback&&s==SleepResult::kAlerted); }
  { // timers
    auto t=Timer::CreateSynchronizationTimer(); std::atomic<int> n{0}; t->SetRepeatingAfter(std::chrono::duration_cast<rex::HundredNanoseconds>(5ms),5ms,[&]{n++;}); for(int i=0;i<5;i++) CHECK(Wait(t.get(),false,1s)==WaitResult::kSuccess); t->Cancel(); int k=n; CHECK(k>=4); SleepFor(30ms); CHECK(n==k); }
  { // self suspension
    std::atomic<int> step{0}; auto t=Go([&]{ step=1; Thread::GetCallingThread()->Suspend(); step=2; }); SleepFor(50ms); CHECK(step==1); CHECK(t->Resume()); CHECK(Wait(t.get(),false,2s)==WaitResult::kSuccess); CHECK(step==2); }
  { // ping-pong with SignalAndWait, and a contended semaphore: no lost or doubled wakeups
    auto a=Event::CreateAutoResetEvent(false), b=Event::CreateAutoResetEvent(false); const int N=100000; auto t=Go([&]{ for(int i=0;i<N;i++){ (void)Wait(a.get(),false); b->Set(); } });
    for(int i=0;i<N;i++) CHECK(SignalAndWait(a.get(),b.get(),false,5s)==WaitResult::kSuccess); CHECK(Wait(t.get(),false,5s)==WaitResult::kSuccess);
    auto s=Semaphore::Create(0,1<<30); auto m=Mutant::Create(false); long in=0; std::atomic<int> to{0}; std::vector<std::unique_ptr<Thread>> ts;
    for(int i=0;i<8;i++) ts.push_back(Go([&]{ WaitHandle* h[]{s.get(),m.get()}; for(int k=0;k<20000;){ auto r=WaitMultiple(h,2,true,false,1ms).first; if(r==WaitResult::kTimeout){to++;continue;} CHECK(r==WaitResult::kSuccess); in++; k++; CHECK(m->Release()); } }));
    for(int i=0;i<160000;i++) CHECK(s->Release(1,nullptr)); for(auto&t:ts) CHECK(Wait(t.get(),false,60s)==WaitResult::kSuccess); CHECK(in==160000); CHECK(Wait(s.get(),false,0ms)==WaitResult::kTimeout); std::printf("contended ok, %d timeouts on the way\n",to.load()); }
  for(int i=0;i<5000;i++){ auto t=Go([]{}); CHECK(Wait(t.get(),false,5s)==WaitResult::kSuccess); }
  CHECK(detail::GetThreadCount()==1); detail::ShutdownTimerQueue(); CHECK(detail::GetThreadCount()==0); std::puts("ALL PASSED"); }
