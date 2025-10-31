#include <kernel/proc.h>
#include <kernel/mem.h>
#include <kernel/sched.h>
#include <aarch64/mmu.h>
#include <common/list.h>
#include <common/string.h>
#include <kernel/cpu.h>
#include <kernel/printk.h>
#define PTNODE_OFFSET 0x38

Proc root_proc;

void kernel_entry();
void proc_entry();
static SpinLock plock;

int pcnt = NCPU;
void release_proc_lock()
{
    release_spinlock(&plock);
}

// init_kproc initializes the kernel process
// NOTE: should call after kinit
void init_kproc()
{
    // TODO:
    // 1. init global resources (e.g. locks, semaphores)
    init_spinlock(&plock);
    init_proc(&root_proc);
    root_proc.parent = &root_proc;
    start_proc(&root_proc, kernel_entry, 123456);
}

void init_proc(Proc *p)
{
    // TODO:
    // setup the Proc with kstack and pid allocated
    // NOTE: be careful of concurrency
    //printk("init_proc start\n");
    acquire_spinlock(&plock);
    
    memset(p, 0, sizeof(*p));
    p -> pid = pcnt;
    pcnt++;
    init_sem(&(p -> childexit), 0);
    init_list_node(&(p -> ptnode));
    init_schinfo(&(p -> schinfo), p);
    p -> kstack = kalloc_page();
    p -> kcontext = (KernelContext*)((u64)p -> kstack + PAGE_SIZE - 16 - sizeof(KernelContext) - sizeof(UserContext));
    p -> ucontext = (UserContext*)((u64)p -> kstack + PAGE_SIZE - 16 - sizeof(UserContext));

    release_spinlock(&plock);
    //printk("init_proc end\n");
}

Proc *create_proc()
{
    Proc *p = kalloc(sizeof(Proc));
    //printk("proc addr %llx created\n", (u64)p);
    init_proc(p);
    return p;
}

void set_parent(Proc *proc, Proc *parent)
{
    //printk("set_parent start\n");
    proc -> parent = parent;
    init_list_node(&(proc -> ptnode));
    if((parent -> children).next != NULL && (parent -> children).prev != NULL) {
        _insert_into_list((parent -> children).next, &(proc -> ptnode));
        parent -> children = proc -> ptnode;
    } else {
	parent -> children = proc -> ptnode;
    }
    //printk("child addr %llx, next = %llx, prev = %llx\n", (u64)proc, (u64)((parent->children).next), (u64)((parent->children).prev));
    //printk("set_parent end\n");
}

void set_parent_to_this(Proc *proc)
{
    // TODO: set the parent of proc to thisproc
    // NOTE: maybe you need to lock the process tree
    // NOTE: it's ensured that the old proc->parent = NULL
    acquire_spinlock(&plock);

    set_parent(proc, thisproc());

    release_spinlock(&plock);
}

int start_proc(Proc *p, void (*entry)(u64), u64 arg)
{
    // TODO:
    // 1. set the parent to root_proc if NULL
    // 2. setup the kcontext to make the proc start with proc_entry(entry, arg)
    // 3. activate the proc and return its pid
    // NOTE: be careful of concurrency
    //printk("start_proc start\n");
    acquire_spinlock(&plock);

    if(p -> parent == NULL) {
	set_parent(p, &root_proc);
    }
    p -> kcontext -> lr = (u64)&proc_entry;
    p -> kcontext -> x0 = (u64)entry;
    p -> kcontext -> x1 = (u64)arg;
    int id = p -> pid;
    activate_proc(p);

    release_spinlock(&plock);
    //printk("start_proc end\n");
    return id;
}

int wait(int *exitcode)
{
    // TODO:
    // 1. return -1 if no children
    // 2. wait for childexit
    // 3. if any child exits, clean it up and return its pid and exitcode
    // NOTE: be careful of concurrency
    //printk("cpu %lld: proc %d wait start\n", cpuid(), thisproc()->pid);
    acquire_spinlock(&plock);

    Proc* p = thisproc();
    if((p -> children).next == NULL && (p -> children).prev == NULL) {
	release_spinlock(&plock);
	//printk("wait end\n");
	return -1;
    }

    release_spinlock(&plock);
    wait_sem(&(p -> childexit));
    //printk("halting\n");
    acquire_spinlock(&plock);
    //printk("halt end\n");
    //printk("parent of zombie check: id = %d\n", p -> pid);

    Proc* child = NULL;
    //printk("find zombie child start\n");
    /*_for_in_list(child_iter, (p -> children).next) {
	if(child_iter == NULL) break;
	child = (Proc*)((void*)child_iter - PTNODE_OFFSET);
	printk("child proc addr = %llx, id = %d, state = %d\n", (u64)child, child->pid, child->state);
    }*/
    _for_in_list(child_iter, (p -> children).next) {
        if(is_zombie(child = (Proc*)((void*)child_iter - PTNODE_OFFSET))) {
	    //printk("zombie child found\n");
	    break;
	}
    }
    //printk("child addr = %llx\n", (u64)child);
    if(exitcode) *exitcode = child -> exitcode;
    //printk("set exitcode ok\n");
    if((child -> ptnode).next == &(child -> ptnode) && (child -> ptnode).prev == &(child -> ptnode)) {
	(p -> children).next = NULL;
	(p -> children).prev = NULL;
    } else {
	ListNode* next_ptnode = (child -> ptnode).next;
        _detach_from_list(&(child -> ptnode));
	p -> children = *next_ptnode;
    }
    //printk("remove child from childlist ok\n");
    int pid = child -> pid;
    //printk("pid ok\n");
    kfree_page(child -> kstack);
    //printk("kfree_page ok\n");
    kfree(child);
    //printk("kfree child ok\n");

    release_spinlock(&plock);
    //printk("cpuid %lld: proc %d wait end\n", cpuid(), thisproc()->pid);
    return pid;
}

NO_RETURN void exit(int code)
{
    // TODO:
    // 1. set the exitcode
    // 2. clean up the resources
    // 3. transfer children to the root_proc, and notify the root_proc if there is zombie
    // 4. sched(ZOMBIE)
    // NOTE: be careful of concurrency
    //printk("cpuid %lld: proc %d exit start\n", cpuid(), thisproc()->pid);
    acquire_spinlock(&plock);

    Proc* proc = thisproc();
    proc -> exitcode = code;
    post_sem(&(proc -> parent -> childexit));
    /*if(proc->exitcode >= 20 && proc->exitcode <= 29) {
	printk("proc %d with exitcode %d posts sem to parent proc %d\n", proc->pid, proc->exitcode, proc->parent->pid);
    }*/
    //printk("cpuid %lld: proc %d post sem ok\n", cpuid(), thisproc()->pid);
    
    if((proc -> children).prev != NULL && (proc -> children).next != NULL) {
    //printk("adjust orphan start\n");
    Proc* prev_child, *flag;
    prev_child = flag = (Proc*)((void*)((proc -> children).next) - PTNODE_OFFSET);
    /*Proc* child;
    _for_in_list(child_iter, (proc -> children).next) {
        if(child_iter == NULL) break;
        child = (Proc*)((void*)child_iter - PTNODE_OFFSET);
        printk("child proc addr = %llx, id = %d, exitcode = %d, state = %d\n", (u64)child, child->pid, child->exitcode, child->state);
    }*/
    _for_in_list(child_iter, &(flag -> ptnode)) {
	/*if(prev_child->exitcode >= 20 && prev_child->exitcode <= 39) {
	    printk("parent of proc %d with exitcode %d exits, proc state = %d\n", prev_child->pid, prev_child->exitcode, prev_child->state);
	    printk("child_iter = %llx, prev_child = %llx, flag_ptnode = %llx\n", (u64)child_iter, (u64)prev_child, (u64)(&(flag -> ptnode)));
	}*/
	if(child_iter == NULL) {
	    break;
	} else if(prev_child != flag) {
	    //printk("remove child %llx\n", (u64)prev_child);
            _detach_from_list(&(prev_child -> ptnode));
	    set_parent(prev_child, &root_proc);
	    //printk("parent of proc %d: proc %d\n", prev_child->pid, prev_child->parent->pid);
	    //printk("move to root proc\n");
	    if(is_zombie(prev_child)) {
		//printk("find zombie child %d of exiting proc %d, exit code = %d\n", prev_child->pid, proc -> pid, prev_child->exitcode);
	        post_sem(&(root_proc.childexit));
	    }
	    prev_child = (Proc*)((void*)child_iter - PTNODE_OFFSET);
	} else {
	    prev_child = (Proc*)((void*)child_iter - PTNODE_OFFSET);
	}
    }
    //printk("remove child %llx\n", (u64)flag);
    set_parent(flag, &root_proc);
    //printk("parent of proc %d: proc %d\n", flag->pid, flag->parent->pid);
    //printk("move to root proc\n");
    if(is_zombie(flag)) {
        //printk("find zombie child %d of exiting proc %d, exit code = %d\n", flag->pid, proc -> pid, flag->exitcode);
        post_sem(&(root_proc.childexit));
    }
    //printk("adjust orphan ok\n");
    }
    /*Proc* child;
    _for_in_list(child_iter, (root_proc.children).next) {
        if(child_iter == NULL) break;
        child = (Proc*)((void*)child_iter - PTNODE_OFFSET);
        printk("child proc addr = %llx, id = %d, exitcode = %d, state = %d\n", (u64)child, child->pid, child->exitcode, child->state);
    }*/
    
    acquire_sched_lock();
    //printk("turn into zombie start\n");
    sched(ZOMBIE);

    PANIC(); // prevent the warning of 'no_return function returns'
}
