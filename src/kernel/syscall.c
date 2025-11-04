#include <kernel/syscall.h>
#include <kernel/sched.h>
#include <kernel/printk.h>
#include <common/sem.h>
#include <test/test.h>
#include <aarch64/intrinsic.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Woverride-init"

typedef u64 (*syscall)(u64 arg0, u64 arg1, u64 arg2, u64 arg3, u64 arg4, u64 arg5);

void *syscall_table[NR_SYSCALL] = {
    [0 ... NR_SYSCALL - 1] = NULL,
    [SYS_myreport] = (void *)syscall_myreport,
};

void syscall_entry(UserContext *context)
{
    // TODO
    // Invoke syscall_table[id] with args and set the return value.
    // id is stored in x8. args are stored in x0-x5. return value is stored in x0.
    // be sure to check the range of id. if id >= NR_SYSCALL, panic.
    //printk("syscall entry start\n");
    u64 id = context -> x[8];
    //printk("id = %lld\n", id);
    if(id >= NR_SYSCALL) PANIC();

    syscall call = (syscall)syscall_table[id];
    //printk("about to call %llx\n", (u64)call);
    context -> x[0] = call(context -> x[0], context -> x[1], context -> x[2], context -> x[3], context -> x[4], context -> x[5]);
    //printk("cpu %lld syscall in proc %d ok\n", cpuid(), thisproc()->pid);
}

#pragma GCC diagnostic pop
