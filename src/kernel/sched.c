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
    // TODO: initialize the scheduler
    // 1. initialize the resources (e.g. locks, semaphores)
    init_spinlock(&schlock);
    pq = (Queue*)kalloc(sizeof(Queue));
    queue_init(pq);

    // 2. initialize the scheduler info of each CPU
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
    // TODO: return the current process
    //printk("Core %lld: this_proc\n", cpuid());
    return cpus[cpuid()].sched.thisproc;
}

void init_schinfo(struct schinfo *p, Proc *proc)
{
    // TODO: initialize your customized schinfo for every newly-created process
    //printk("init_schinfo\n");
    p -> qnode = (QNode*)kalloc(sizeof(QNode));
    p -> qnode -> proc = proc;
}

void acquire_sched_lock()
{
    // TODO: acquire the sched_lock if need
    acquire_spinlock(&schlock);
}

void release_sched_lock()
{
    // TODO: release the sched_lock if need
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

bool activate_proc(Proc *p)
{
    // TODO:
    //printk("activate_proc start\n");
    acquire_sched_lock();
    // if the proc->state is RUNNING/RUNNABLE, do nothing
    if(p -> state == RUNNING || p -> state == RUNNABLE) {
	release_sched_lock();
	//printk("don't need to activate\n");
	return false;
    }
    // if the proc->state if SLEEPING/UNUSED, set the process state to RUNNABLE and add it to the sched queue
    else if(p -> state == SLEEPING || p -> state == UNUSED) {
	p -> state = RUNNABLE;
	queue_lock(pq);
        queue_push(pq, (ListNode*)((p -> schinfo).qnode));
	queue_unlock(pq);
	/*printk("\npush proc %d into queue: \n", p -> pid);
	printk("queue size: %d\n", pq->sz);
        for(ListNode* p = pq -> begin; p != pq -> end; p = p -> next) {
            Proc* proc = ((QNode*)p) -> proc;
            printk("proc addr = %llx, pid = %d\n", (u64)proc, proc->pid);
        }
	if(!queue_empty(pq)) printk("proc addr = %llx, pid = %d\n", (u64)(((QNode*)(pq -> end))->proc), ((QNode*)(pq -> end))->proc->pid);
	printk("\n");*/
    }
    // else: panic
    else PANIC();
    release_sched_lock();
    //printk("activate_proc end\n");
    return true;
}

static void update_this_state(enum procstate new_state)
{
    // TODO: if you use template sched function, you should implement this routinue
    // update the state of current process to new_state, and modify the sched queue if necessary
    //printk("update_this_state\n");
    thisproc() -> state = new_state;
}

static Proc *pick_next()
{
    // TODO: if using template sched function, you should implement this routinue
    // choose the next process to run, and return idle if no runnable process
    /*printk("\nRunnable proc queue: \n");
    printk("queue size: %d\n", pq->sz);
    for(ListNode* p = pq -> begin; p != pq -> end; p = p -> next) {
	Proc* proc = ((QNode*)p) -> proc;
	printk("proc addr = %llx, pid = %d\n", (u64)proc, proc->pid);
    }
    if(!queue_empty(pq)) printk("proc addr = %llx, pid = %d\n", (u64)(((QNode*)(pq -> end))->proc), ((QNode*)(pq -> end))->proc->pid);
    printk("\n");*/
    //printk("pick_next start\n");
    if(queue_empty(pq)) {
	//printk("pick idle end\n");
	return cpus[cpuid()].sched.idle;
    } else {
	Proc *p = ((QNode*)queue_front(pq)) -> proc;
	queue_lock(pq);
	queue_pop(pq);
	queue_unlock(pq);
	//printk("cpu %lld yield proc %d from queue\n", cpuid(), p -> pid);
        /*printk("queue size: %d\n", pq->sz);
	for(ListNode* p = pq -> begin; p != pq -> end; p = p -> next) {
            Proc* proc = ((QNode*)p) -> proc;
            printk("proc addr = %llx, pid = %d\n", (u64)proc, proc->pid);
        }
	if(!queue_empty(pq)) printk("proc addr = %llx, pid = %d\n", (u64)(((QNode*)(pq -> end))->proc), ((QNode*)(pq -> end))->proc->pid);
        printk("\n");*/
        //printk("pick_next end\n");
	return p;
    }
}

static void update_this_proc(Proc *p)
{
    // TODO: you should implement this routinue
    // update thisproc to the choosen process
    
    // reset_clock(1000);
    //printk("update_this_proc\n");
    cpus[cpuid()].sched.thisproc = p;
}

// A simple scheduler.
// You are allowed to replace it with whatever you like.
// call with sched_lock
void sched(enum procstate new_state)
{
    //printk("sched_start, cpu id: %lld, proc id: %d\n", cpuid(), thisproc()->pid);
    auto this = thisproc();
    ASSERT(this->state == RUNNING);
    //if(new_state == ZOMBIE) printk("update_this_state %x\n", new_state);
    update_this_state(new_state);
    if(new_state == RUNNABLE && this != cpus[cpuid()].sched.idle) {
	queue_lock(pq);
        queue_push(pq, (ListNode*)((this -> schinfo).qnode));
        queue_unlock(pq);
    }
    //if(new_state == ZOMBIE) printk("zombie check: proc addr = %llx, id = %d, state = %d, parent id = %d\n", (u64)this, this->pid, this->state, this->parent->pid);
    //if(new_state == ZOMBIE) printk("pick_next\n");
    auto next = pick_next();
    //if(new_state == ZOMBIE) printk("present proc pid: %d, next proc pid: %d\n", this -> pid, next -> pid);
    //if(new_state == ZOMBIE) printk("update_this_proc %llx\n", (u64)next);
    update_this_proc(next);
    //if(new_state == ZOMBIE) printk("update ok\n");
    ASSERT(next->state == RUNNABLE);
    next->state = RUNNING;
    if (next != this) {
        //if(new_state == ZOMBIE) printk("switch %llx\n", (u64)next);
        if(new_state == ZOMBIE) release_proc_lock();
        //if(new_state == ZOMBIE) printk("state zombie ok\n");
	//if(new_state == ZOMBIE) printk("cpuid %lld: proc %d exit end\n", cpuid(), thisproc()->pid);
	swtch(next->kcontext, &(this->kcontext));
	//printk("present proc pid: %d, state: %d\n", this->pid, this->state);
    }
    //if(new_state == ZOMBIE) printk("next proc ready\n");
    //printk("release\n");
    release_sched_lock();
    //printk("sched_end, cpu_id: %lld\n", cpuid());
}

u64 proc_entry(void (*entry)(u64), u64 arg)
{
    //printk("entering proc\n");
    release_sched_lock();
    set_return_addr(entry);
    return arg;
}
