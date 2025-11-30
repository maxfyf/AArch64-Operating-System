#include <kernel/sched.h>
#include <kernel/proc.h>
#include <kernel/mem.h>
#include <kernel/printk.h>
#include <aarch64/intrinsic.h>
#include <kernel/cpu.h>
#include <common/rbtree.h>

Queue* pq;
static SpinLock schlock;
extern bool panic_flag;

extern void swtch(KernelContext *new_ctx, KernelContext **old_ctx);

void init_sched()
{
    init_spinlock(&schlock);
    pq = (Queue*)kalloc(sizeof(Queue));
    queue_init(pq);

    for(int i = 0; i < NCPU; i++) {
        Proc* p = kalloc(sizeof(Proc));
        p -> idle = 1;
        p -> state = RUNNING;
	p -> pid = i;
        cpus[i].sched.thisproc = cpus[i].sched.idle = p;
    }
}

Proc *thisproc()
{
    return cpus[cpuid()].sched.thisproc;
}

void init_schinfo(struct schinfo *p, Proc *proc)
{
    p -> qnode = (QNode*)kalloc(sizeof(QNode));
    p -> qnode -> proc = proc;
}

void acquire_sched_lock()
{
    acquire_spinlock(&schlock);
}

void release_sched_lock()
{
    release_spinlock(&schlock);
}

bool is_zombie(Proc *p)
{
    bool r;
    acquire_sched_lock();
    r = p->state == ZOMBIE;
    release_sched_lock();
    return r;
}

bool is_unused(Proc *p)
{
    bool r;
    acquire_sched_lock();
    r = p->state == UNUSED;
    release_sched_lock();
    return r;
}

bool _activate_proc(Proc *p, bool onalert)
{
    acquire_sched_lock();
    
    // TODO:(Lab5 new)
    // if the proc->state is RUNNING/RUNNABLE, do nothing and return false
    // if the proc->state is SLEEPING/UNUSED, set the process state to RUNNABLE, add it to the sched queue, and return true
    // if the proc->state is DEEPSLEEPING, do nothing if onalert or activate it if else, and return the corresponding value.
    if(p -> state == RUNNING || p -> state == RUNNABLE || (p -> state == DEEPSLEEPING && onalert)) {
        release_sched_lock();
        return false;
    } else if(p -> state == SLEEPING || p -> state == UNUSED || (p -> state == DEEPSLEEPING && !onalert)) {
	p -> state = RUNNABLE;
	queue_lock(pq);
        queue_push(pq, (ListNode*)((p -> schinfo).qnode));
	queue_unlock(pq);
    } else return false;
    release_sched_lock();
    return true;
}

static void update_this_state(enum procstate new_state)
{
    thisproc() -> state = new_state;
}

static Proc *pick_next()
{
    if(queue_empty(pq)) {
	return cpus[cpuid()].sched.idle;
    } else {
	queue_lock(pq);
	Proc *p = ((QNode*)queue_front(pq)) -> proc;
	queue_pop(pq);
	queue_unlock(pq);
	return p;
    }
}

static void update_this_proc(Proc *p)
{
    cpus[cpuid()].sched.thisproc = p;
}

void sched(enum procstate new_state)
{
    auto this = thisproc();
    
    if(this -> killed && new_state != ZOMBIE) {
        release_sched_lock();
        return;
    }
    ASSERT(this->state == RUNNING);
    update_this_state(new_state);
    if(new_state == RUNNABLE && this != cpus[cpuid()].sched.idle) {
	queue_lock(pq);
        queue_push(pq, (ListNode*)((this -> schinfo).qnode));
        queue_unlock(pq);
    }
    auto next = pick_next();
    update_this_proc(next);
    ASSERT(next->state == RUNNABLE);
    next->state = RUNNING;
    if (next != this) {
        attach_pgdir(&next->pgdir);
        if(new_state == ZOMBIE) release_proc_lock();
        swtch(next->kcontext, &this->kcontext);
    }
    release_sched_lock();
}

u64 proc_entry(void (*entry)(u64), u64 arg)
{
    release_sched_lock();
    set_return_addr(entry);
    return arg;
}
