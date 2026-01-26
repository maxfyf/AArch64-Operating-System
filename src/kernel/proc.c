#include <aarch64/mmu.h>
#include <common/list.h>
#include <common/string.h>
#include <kernel/proc.h>
#include <kernel/mem.h>
#include <kernel/sched.h>
#include <kernel/cpu.h>
#include <kernel/pt.h>
#include <kernel/printk.h>
#include <kernel/paging.h>
#include <aarch64/intrinsic.h>
#include <fs/inode.h>
#include <fs/file.h>
#define MAX_PID 32767

Proc root_proc;
int prev_pid;
char* pid_bitmap;
SpinLock pidlock;

void kernel_entry();
u64 proc_entry(void (*entry)(u64), u64 arg);
void trap_return(u64);
static SpinLock plock;

void acquire_proc_lock()
{
    acquire_spinlock(&plock);
}

void release_proc_lock()
{
    release_spinlock(&plock);
}

void init_pid_bitmap()
{
    prev_pid = NCPU - 1;
    pid_bitmap = (char*)kalloc_page();
    memset(pid_bitmap, 0xff, PAGE_SIZE);
    *pid_bitmap = 0xf0;
    init_spinlock(&pidlock);
}

int acquire_pid()
{
    acquire_spinlock(&pidlock);
    int pid_flag = prev_pid = (prev_pid == MAX_PID) ? NCPU : (prev_pid + 1);
    int i, j;
    while(1) {
	i = prev_pid >> 3;
	j = prev_pid & 0x7;
	if(*(pid_bitmap + i) & (1 << j)) {
	    *(pid_bitmap + i) ^= (1 << j);
	    release_spinlock(&pidlock);
	    return prev_pid;
	}
	prev_pid = (prev_pid == MAX_PID) ? NCPU : (prev_pid + 1);
	if(prev_pid == pid_flag) break;
    }
    PANIC();
}

void release_pid(int pid)
{
    acquire_spinlock(&pidlock);
    int i, j;
    i = pid >> 3;
    j = pid & 0x7;
    *(pid_bitmap + i) |= (1 << j);
    release_spinlock(&pidlock);
}

void release_pid_bitmap()
{
    kfree_page((void*)pid_bitmap);
}

void init_kproc()
{
    init_spinlock(&plock);
    init_pid_bitmap();
    init_proc(&root_proc);
    root_proc.parent = &root_proc;
    start_proc(&root_proc, kernel_entry, 123456);
}

void init_proc(Proc *p)
{
    acquire_spinlock(&plock);
    
    memset(p, 0, sizeof(Proc));
    p -> pid = acquire_pid();
    init_sem(&(p -> childexit), 0);
    init_list_node(&(p -> ptnode));
    init_schinfo(&(p -> schinfo), p);
    init_pgdir(&(p -> pgdir));
    p -> kstack = kalloc_page();
    p -> kcontext = (KernelContext*)((u64)p -> kstack + PAGE_SIZE - 16 - sizeof(KernelContext) - sizeof(UserContext));
    p -> ucontext = (UserContext*)((u64)p -> kstack + PAGE_SIZE - 16 - sizeof(UserContext));

    release_spinlock(&plock);
}

Proc *create_proc()
{
    Proc *p = kalloc(sizeof(Proc));
    init_proc(p);
    return p;
}

void set_parent(Proc *proc, Proc *parent)
{
    proc -> parent = parent;
    init_list_node(&(proc -> ptnode));
    if((parent -> children).next != NULL && (parent -> children).prev != NULL) {
        _insert_into_list((parent -> children).next, &(proc -> ptnode));
        parent -> children = proc -> ptnode;
    } else {
	parent -> children = proc -> ptnode;
    }
}

void set_parent_to_this(Proc *proc)
{
    acquire_spinlock(&plock);

    set_parent(proc, thisproc());

    release_spinlock(&plock);
}

int start_proc(Proc *p, void (*entry)(u64), u64 arg)
{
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
    return id;
}

int wait(int *exitcode)
{
    acquire_spinlock(&plock);

    Proc* p = thisproc();
    if((p -> children).next == NULL && (p -> children).prev == NULL) {
	release_spinlock(&plock);
	return -1;
    }

    release_spinlock(&plock);
    unalertable_wait_sem(&(p -> childexit));
    acquire_spinlock(&plock);

    Proc* child = NULL;
    _for_in_list(child_iter, (p -> children).next) {
        if(is_zombie(child = container_of(child_iter, Proc, ptnode))) {
	    break;
	}
    }
    if(exitcode) *exitcode = child -> exitcode;
    if((child -> ptnode).next == &(child -> ptnode) && (child -> ptnode).prev == &(child -> ptnode)) {
	(p -> children).next = NULL;
	(p -> children).prev = NULL;
    } else {
	ListNode* next_ptnode = (child -> ptnode).next;
        _detach_from_list(&(child -> ptnode));
	p -> children = *next_ptnode;
    }
    int pid = child -> pid;
    kfree_page(child -> kstack);
    kfree(child);
    release_pid(pid);

    release_spinlock(&plock);
    return pid;
}

NO_RETURN void exit(int code)
{
    acquire_spinlock(&plock);

    Proc* proc = thisproc();
    if(proc == &root_proc) release_pid_bitmap();
    proc -> exitcode = code;
    
    if((proc -> children).prev != NULL && (proc -> children).next != NULL) {
        Proc* prev_child, *flag;
        prev_child = flag = container_of((proc -> children).next, Proc, ptnode);
        _for_in_list(child_iter, &(flag -> ptnode)) {
	    if(prev_child != flag) {
                _detach_from_list(&(prev_child -> ptnode));
	        set_parent(prev_child, &root_proc);
	        if(is_zombie(prev_child)) {
	            post_sem(&(root_proc.childexit));
	        }
	        prev_child = container_of(child_iter, Proc, ptnode);
	    } else {
	        prev_child = container_of(child_iter, Proc, ptnode);
	    }
        }
        set_parent(flag, &root_proc);
        if(is_zombie(flag)) {
            post_sem(&(root_proc.childexit));
        }
    }
    
    release_spinlock(&plock);
    free_oftable(&(proc->oftable));
    //printk("proc %d exits\n", proc->pid);
    free_sections(&(proc -> pgdir));

    struct vma *v = proc -> vma, *next;
    while(v) {
	next = v->next;
	file_close(v->file);
	kfree(v);
	v = next;
    }

    free_pgdir(&(proc -> pgdir));
    post_sem(&(proc -> parent -> childexit));
    
    acquire_spinlock(&plock);
    acquire_sched_lock();
    sched(ZOMBIE);

    PANIC();
}

Proc* search_tree(Proc* root, int pid)
{
    if(root -> pid == pid) return root;
    if((root -> children).prev == NULL && (root -> children).next == NULL) return NULL;
    Proc* proc = NULL;
    Proc* child;
    _for_in_list(child_iter, (root -> children).next) {
	child = container_of(child_iter, Proc, ptnode);
	if((proc = search_tree(child, pid)) != NULL) break;
    }
    return proc;
}

int kill(int pid)
{
    acquire_spinlock(&plock);

    acquire_sched_lock();
    Proc* p = search_tree(&root_proc, pid);
    release_sched_lock();

    if(is_unused(p)) {
        release_spinlock(&plock);
        return -1;
    }
    p -> killed = true;
    alert_proc(p);

    release_spinlock(&plock);
    return 0;
}

/*
 * Create a new process copying p as the parent.
 * Sets up stack to return as if from system call.
 */
void trap_return();
int fork()
{
    /**
     * (Final) TODO BEGIN
     * 
     * 1. Create a new child process.
     * 2. Copy the parent's memory space.
     * 3. Copy the parent's trapframe.
     * 4. Set the parent of the new proc to the parent of the parent.
     * 5. Set the state of the new proc to RUNNABLE.
     * 6. Activate the new proc and return its pid.
     */
    //printk("fork start\n");
    Proc *parent = thisproc();
    Proc *child = create_proc();
    //printk("fork proc %d from %d\n", child->pid, parent->pid);
    set_parent(child, parent);
    //printk("proc basic info ok\n");

    init_pgdir(&(child->pgdir));
    copy_pt(&(child->pgdir), &(parent->pgdir));
    memset(&(child->pgdir.section_head), 0, sizeof(ListNode));
    copy_sections(&(parent->pgdir.section_head), &(child->pgdir.section_head));
    //printk("parent pgdir = 0x%llx, child pgdir = 0x%llx, ttbr = 0x%llx\n", (u64)(parent->pgdir.pt), (u64)(child->pgdir.pt), arch_get_ttbr0());
    //printk("pgdir ok\n");

    memcpy(child->ucontext, parent->ucontext, sizeof(UserContext));
    child->ucontext->x[0] = 0;
    //memcpy(child->kcontext, parent->kcontext, sizeof(KernelContext));
    //printk("ucontext ok\n");

    File **oftp0 = parent->oftable.oft, **oftp;
    bool first = true;
    while(oftp0) {
	if(first) {
	    oftp = child->oftable.oft = (File**)kalloc_page();
	    first = false;
	} else {
	    *(oftp + OFT) = (File*)kalloc_page();
	    oftp = (File**)*(oftp + OFT);
	}
	memset(oftp, 0, PAGE_SIZE);
	for(usize i = 0; i < OFT; i++) {
	    if(*(oftp0 + i)) {
		*(oftp + i) = *(oftp0 + i);
		file_dup(*(oftp0 + i));
		//printk("fork (proc %d): file dup 0x%llx\n", thisproc()->pid, (u64)*(oftp0 + i));
		//printk("fork: fd %lld in proc %d's oftable\n", i, child->pid);
	    }
	}
	oftp0 = (File**)*(oftp0 + OFT);
    }
    //printk("oft of child proc %d addr 0x%llx: 0x%llx\n", child->pid, (u64)child, (u64)(child->oftable.oft));
    //printk("oftp ok\n");

    child->cwd = inodes.share(parent->cwd);

    struct vma *v_parent = parent->vma, *v_child = child->vma = NULL;
    first = true;
    while(v_parent) {
	if(first) {
	    first = false;
	    child->vma = (struct vma*)kalloc(sizeof(struct vma));
	    v_child = child->vma;
	} else {
	    v_child->next = (struct vma*)kalloc(sizeof(struct vma));
	    v_child = v_child->next;
	}

	init_spinlock(&(v_child->lock));
	acquire_spinlock(&(v_child->lock));
	v_child->start = v_parent->start;
	v_child->end = v_parent->end;
	v_child->length = v_parent->length;
	v_child->off = v_parent->off;
	v_child->permission = v_parent->permission;
	v_child->flags = v_parent->flags;
	v_child->file = v_parent->file;
	file_dup(v_child->file);
	v_child->next = NULL;
	release_spinlock(&(v_child->lock));
	v_parent = v_parent->next;
    }

    start_proc(child, trap_return, 0);
    //printk("fork end\n");
    return parent->pid;
    /* (Final) TODO END */
}
