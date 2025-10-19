#include <kernel/proc.h>
#include <kernel/mem.h>
#include <kernel/sched.h>
#include <aarch64/mmu.h>
#include <common/list.h>
#include <common/string.h>
#include <kernel/printk.h>

Proc root_proc;

void kernel_entry();
void proc_entry();

static SpinLock plock;
int pcnt = 0;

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
    printk("init_proc start\n");
    acquire_spinlock(&plock);
    
    memset(p, 0, sizeof(*p));
    p -> pid = pcnt;
    pcnt++;
    init_sem(&(p -> childexit), 0);
    init_list_node(&(p -> children));
    init_list_node(&(p -> ptnode));
    init_schinfo(&(p -> schinfo), p);
    p -> kstack = kalloc_page();
    p -> kcontext = (KernelContext*)((u64)p -> kstack + PAGE_SIZE - 16 - sizeof(KernelContext) - sizeof(UserContext));
    p -> ucontext = (UserContext*)((u64)p -> kstack + PAGE_SIZE - 16 - sizeof(UserContext));

    release_spinlock(&plock);
    printk("init_proc end\n");
}

Proc *create_proc()
{
    Proc *p = kalloc(sizeof(Proc));
    printk("kalloc ok\n");
    init_proc(p);
    return p;
}

void set_parent(Proc *proc, Proc *parent)
{
    printk("set_parent start\n");
    proc -> parent = parent;
    QNode *node = (QNode*)kalloc(sizeof(QNode));
    node -> proc = proc;
    _insert_into_list(&(parent -> children), (ListNode*)node);
    proc -> ptnode = *((ListNode*)node);
    printk("set_parent end\n");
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
    printk("start_proc start\n");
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
    printk("start_proc end\n");
    return id;
}

int wait(int *exitcode)
{
    // TODO:
    // 1. return -1 if no children
    // 2. wait for childexit
    // 3. if any child exits, clean it up and return its pid and exitcode
    // NOTE: be careful of concurrency
    printk("wait start\n");
    acquire_spinlock(&plock);

    Proc* p = thisproc();
    if(_empty_list(&(p -> children))) {
	release_spinlock(&plock);
	printk("wait end\n");
	return -1;
    }
    printk("wait_sem result = %d\n", wait_sem(&(p -> childexit)));
    QNode* childnode = NULL;
    _for_in_list(child_iter, &(p -> children))
    {
        if(is_zombie(((QNode*)child_iter) -> proc)) {
	    childnode = (QNode*)child_iter;
	    printk("zombie child found\n");
	    break;
	}
    }
    printk("childnode addr = %llx\n", (u64)childnode);
    Proc* child = ((QNode*)childnode) -> proc;
    printk("child addr = %llx\n", (u64)child);
    if(exitcode) *exitcode = child -> exitcode;
    printk("set exitcode ok\n");
    _detach_from_list((ListNode*)childnode);
    printk("remove child from childlist ok\n");
    int pid = child -> pid;
    printk("pid ok\n");
    kfree_page(child -> kstack);
    printk("kfree_page ok\n");
    kfree(child);
    printk("kfree child ok\n");

    release_spinlock(&plock);
    printk("wait end\n");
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
    printk("exit start\n");
    acquire_spinlock(&plock);

    Proc* proc = thisproc();
    proc -> exitcode = code;
    acquire_sched_lock();
    post_sem(&(proc -> parent -> childexit));
    Proc* child;
    _for_in_list(child_iter, &(proc->children)) {
	child = ((QNode*)child_iter) -> proc;
	kfree(&(child -> ptnode));
	set_parent(child, &root_proc);
	if(is_zombie(child)) {
	    post_sem(&(root_proc.childexit));
	}
    }
    
    release_spinlock(&plock);

    sched(ZOMBIE);

    printk("exit end\n");
    PANIC(); // prevent the warning of 'no_return function returns'
}
