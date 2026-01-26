#pragma once

#include <common/defines.h>
#include <common/list.h>
#include <common/sem.h>
#include <common/rbtree.h>
#include <kernel/pt.h>
#include <kernel/paging.h>
#include <fs/file.h>
#include <fs/inode.h>

enum procstate { UNUSED, RUNNABLE, RUNNING, SLEEPING, DEEPSLEEPING, ZOMBIE };
typedef struct QNode QNode;

typedef struct UserContext {
    u64 spsr, elr;
    u64 usp, x30;
    u64 tpidr0;
    u64 q0[2];
    u64 x[30];
} UserContext;

typedef struct KernelContext {
    u64 lr, x0, x1;
    u64 x[11];
} KernelContext;

struct schinfo {
    QNode* qnode;
};

typedef struct Proc {
    bool killed;
    bool idle;
    int pid;
    int exitcode;
    enum procstate state;
    Semaphore childexit;
    ListNode children;
    ListNode ptnode;
    struct Proc *parent;
    struct schinfo schinfo;
    struct pgdir pgdir;
    void *kstack;
    UserContext *ucontext;
    KernelContext *kcontext;
    struct oftable oftable;
    Inode *cwd;
    struct vma *vma;
} Proc;

struct QNode {
    ListNode linker;
    Proc* proc;
};

void acquire_proc_lock();
void release_proc_lock();

void init_kproc();
void init_proc(Proc *);
WARN_RESULT Proc *create_proc();
void set_parent_to_this(Proc *proc);
int start_proc(Proc *, void (*entry)(u64), u64 arg);
NO_RETURN void exit(int code);
WARN_RESULT int wait(int *exitcode);
WARN_RESULT int kill(int pid);
WARN_RESULT int fork();
