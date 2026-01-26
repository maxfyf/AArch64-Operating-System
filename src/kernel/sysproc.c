#include <kernel/mem.h>
#include <kernel/paging.h>
#include <kernel/printk.h>
#include <kernel/proc.h>
#include <kernel/sched.h>
#include <kernel/syscall.h>

define_syscall(gettid) { return thisproc()->pid; }

define_syscall(set_tid_address, int *tidptr) {
    (void)tidptr;
    return thisproc()->pid;
}

define_syscall(sigprocmask) { return 0; }

define_syscall(rt_sigprocmask) { return 0; }

define_syscall(myyield) {
    yield();
    return 0;
}

define_syscall(yield) {
    yield();
    return 0;
}

define_syscall(pstat) { return (u64)left_page_cnt(); }

define_syscall(sbrk, i64 size) { return sbrk(size); }
define_syscall(brk, i64 next) {
    u64 brk;
    //printk("next = 0x%llx\n", next);
    brk = sbrk(next ? (next - get_htop(&(thisproc()->pgdir))) : 0);
    //printk("brk = 0x%llx, *40a178=%llx\n", brk, *((volatile u64*)0x40a178));
    return brk;
}

define_syscall(clone, int flag, void *childstk) {
      //printk("syscall clone start\n");
    if (flag != 17) {
        printk("sys_clone: flags other than SIGCHLD are not supported.\n");
        return -1;
    }
    (void)childstk;
      //printk("syscall clone end, entering fork\n");
    return fork();
}

define_syscall(myexit, int n) { exit(n); }

define_syscall(exit, int n) { exit(n); }

define_syscall(exit_group, int n) { exit(n); }

int execve(const char *path, char *const argv[], char *const envp[]);
define_syscall(execve, const char *p, void *argv, void *envp) {
    //printk("path = \"%s\"\n", p);
    //printk("argv = 0x%llx\n", (u64)argv);
    /*if((u64)argv == 0x40c318) {
	printk("*argv[0] = \"%s\"\n", *(char **)argv);
	printk("*argv[1] = \"%s\"\n", *((char **)argv + 1));
	printk("argv[2] = 0x%llx\n", (u64)*((char **)argv + 2));
    }*/
    if (!user_strlen(p, 256))
        return -1;
    /*printk("========= argv = 0x%llx\n", (u64)argv);
    if((u64)argv == 0x40c318) printk("========= argv[0] = 0x%llx\n", (u64)*((char**)argv));*/
    return execve(p, argv, envp);
}

define_syscall(wait4, int pid, int options, int *wstatus, void *rusage) {
    if (pid != -1 || wstatus != 0 || options != 0 || rusage != 0) {
        printk("sys_wait4: unimplemented. pid %d, wstatus 0x%p, options 0x%x, "
               "rusage 0x%p\n",
               pid, wstatus, options, rusage);
        while (1) {
        }
        return -1;
    }
    int code;
    return wait(&code);
}
