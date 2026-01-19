#include <aarch64/intrinsic.h>
#include <kernel/cpu.h>
#include <kernel/printk.h>
#include <kernel/sched.h>
#include <test/test.h>
#include <common/string.h>
#include <common/buf.h>
#include <driver/memlayout.h>
#include <driver/virtio.h>
#include <fs/block_device.h>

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

NO_RETURN void kernel_entry()
{
    init_filesystem();

    printk("Hello world! (Core %lld)\n", cpuid());
    // proc_test();
    // vm_test();
    // user_proc_test();
    // io_test();

    Buf b;
    memset(&b, 0, sizeof(Buf));
    virtio_blk_rw(&b);
    ASSERT(b.flags == B_VALID);
    lba_sector = *(int*)&b.data[0x1CE + 0x8];
    sector_num = *(int*)&b.data[0x1CE + 0xC];
    printk("parse lba_sector = %x, sector_num = %x\n", lba_sector, sector_num);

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

    start_proc(p, trap_return, 0);

    while(1) yield();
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
