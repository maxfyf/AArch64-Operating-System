#include <aarch64/intrinsic.h>
#include <kernel/cpu.h>
#include <kernel/printk.h>
#include <kernel/sched.h>
#include <test/test.h>
#include <driver/memlayout.h>

volatile bool panic_flag;
void trap_return(u64);

NO_RETURN void idle_entry()
{
    set_cpu_on();
    while (1) {
        yield();
        if (panic_flag)
            break;
        arch_with_trap
        {
            arch_wfi();
        }
    }
    set_cpu_off();
    arch_stop_cpu();
}

extern int execve(const char *path, char *const argv[], char *const envp[]);
void call_exec(u64 arg)
{
    (void)arg;
    execve("/init", NULL, NULL);
}

NO_RETURN void kernel_entry()
{
    init_filesystem();

    //printk("Hello world! (Core %lld)\n", cpuid());
    // proc_test();
    // vm_test();
    // user_proc_test();
    // io_test();

    /**
     * (Final) TODO BEGIN 
     * 
     * Map init.S to user space and trap_return to run icode.
     */
    extern char icode[];
    extern char eicode[];
    
    Proc *p = create_proc();
    set_parent_to_this(p);
    for(u64 q = (u64)icode; q < (u64)eicode; q += PAGE_SIZE) *get_pte(&p->pgdir, EXTMEM + q - (u64)icode, true) = K2P(q) | PTE_USER_DATA;
    ASSERT(p->pgdir.pt);

    p->ucontext->x[0] = 0;
    p->ucontext->elr = EXTMEM;
    p->ucontext->spsr = 0;
    p->ucontext->usp = 0;
    p->ucontext->x30 = 0;
    for(usize i = 1; i < 30; i++) p->ucontext->x[i] = 0;

    p->oftable.oft = NULL;

    //printk("First user proc created\n");

    start_proc(p, trap_return, 0);

    //printk("First user proc started\n");

    while(1) {
	int id = wait(NULL);
	(void)id;
    }
    /* (Final) TODO END */
}

NO_INLINE NO_RETURN void _panic(const char *file, int line)
{
    printk("=====%s:%d PANIC%lld!=====\n", file, line, cpuid());
    panic_flag = true;
    set_cpu_off();
    for (int i = 0; i < NCPU; i++) {
        if (cpus[i].online)
            i--;
    }
    printk("Kernel PANIC invoked at %s:%d. Stopped.\n", file, line);
    arch_stop_cpu();
}
