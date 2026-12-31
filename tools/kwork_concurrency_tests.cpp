#include <atomic>
#include <cassert>
#include <cstdio>
#include <thread>
#include <vector>
extern "C" {
#include "../kernel/system/kwork.c"
}
static bool online;
extern "C" {
void asm_relax(void){std::this_thread::yield();}
void asm_dma_clean_range(const void *,uint64_t){}
void asm_dma_invalidate_range(const void *,uint64_t){}
void smp_set_worker_poll(smp_worker_poll_fn){}
void smp_signal_workers(void){}
void smp_mark_busy(uint32_t,uint32_t){}
void smp_mark_job_done(uint32_t){}
void smp_get_snapshot(smp_snapshot *s){
    *s={};s->core_count=4;s->worker_count=online?3:0;
    for(unsigned i=0;i<4;++i){s->cores[i].enabled=1;s->cores[i].logical_id=i;s->cores[i].state=SMP_CORE_ONLINE;}
}
void terminal_print(const char *){}
void terminal_print_inline(const char *){}
void terminal_print_inline_hex64(uint64_t){}
void terminal_flush_log(void){}
}
struct context {std::atomic<unsigned> calls{0};};
static void count(void *p){auto *c=(context *)p;assert(c->calls.fetch_add(1)==0);std::this_thread::yield();}
struct held_context {std::atomic<bool> entered{false},finish{false};};
static void held(void *p){auto *c=(held_context *)p;c->entered=true;while(!c->finish)std::this_thread::yield();}
int main()
{
    kwork_init();online=true;
    context cancelled;uint32_t id;
    assert(!kwork_submit(count,&cancelled,KWORK_SUBMIT_QUIET,&id));
    assert(!kwork_cancel(id));kwork_worker_poll(1);assert(!cancelled.calls);
    held_context running;
    assert(!kwork_submit(held,&running,KWORK_SUBMIT_QUIET,&id));
    std::thread active([]{kwork_worker_poll(3);});
    while(!running.entered)std::this_thread::yield();
    assert(kwork_cancel(id)==1 && kwork_status(id)==KWORK_STATUS_RUNNING);
    running.finish=true;active.join();assert(kwork_status(id)==KWORK_STATUS_DONE);
    /* Only core 3 polls, while submit hints rotate through cores 1/2/3. */
    context shared[12];
    for(auto &c:shared)assert(!kwork_submit(count,&c,KWORK_SUBMIT_QUIET,&id));
    kwork_worker_poll(3);
    for(auto &c:shared)assert(c.calls==1);
    std::atomic<bool> stop{false};std::vector<std::thread> workers;
    for(unsigned core=1;core<=3;++core)workers.emplace_back([&,core]{while(!stop){kwork_worker_poll(core);std::this_thread::yield();}});
    context contexts[10000];
    auto producer=[&](unsigned first){
        for(unsigned i=first;i<first+5000;++i){
            uint32_t job=0;
            while(kwork_submit(count,&contexts[i],KWORK_SUBMIT_QUIET,&job))std::this_thread::yield();
            if(i%3==0)(void)kwork_cancel(job);
        }
    };
    std::thread a(producer,0),b(producer,5000);a.join();b.join();
    kwork_stats stats;
    do {kwork_get_stats(&stats);std::this_thread::yield();}while(stats.queued||stats.running);
    stop=true;for(auto &t:workers)t.join();
    unsigned ran=13;for(auto &c:contexts){assert(c.calls<=1);ran+=c.calls;}
    kwork_get_stats(&stats);
    assert(stats.submitted_total==10014 && stats.completed_total==ran);
    assert(stats.completed_total+stats.cancelled_total==stats.submitted_total);
    assert(stats.claimed_total==stats.completed_total && !stats.failed_total);
    std::puts("PASS: production worker queue: idle-core sharing, cancel-before-claim and 10,000 submissions with concurrent producers/workers/cancellation, exactly-once execution and consistent accounting");
}
