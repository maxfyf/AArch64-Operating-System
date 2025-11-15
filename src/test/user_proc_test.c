#include <test/test.h>
#include <common/rc.h>
#include <kernel/pt.h>
#include <kernel/mem.h>
#include <kernel/printk.h>
#include <common/sem.h>
#include <kernel/proc.h>
#include <kernel/syscall.h>
#include <driver/memlayout.h>
#include <kernel/sched.h>

PTEntriesPtr get_pte(struct pgdir *pgdir, u64 va, bool alloc);

void vm_test()
{
    printk("vm_test\n");
    static void *p[100000];
    extern RefCount kalloc_page_cnt;
    struct pgdir pg;
    int p0 = kalloc_page_cnt.count;
    init_pgdir(&pg);
    for (u64 i = 0; i < 100000; i++) {
        p[i] = kalloc_page();
	//printk("kalloc page ok, pg = %llx, p[%lld] = %llx\n", (u64)(&pg), i, (u64)p[i]);
        *get_pte(&pg, i << 12, true) = K2P(p[i]) | PTE_USER_DATA;
	//printk("get pte ok\n");
        *(int *)p[i] = i;
	//printk("loop %lld ok\n", i);
    }
    attach_pgdir(&pg);
    for (u64 i = 0; i < 100000; i++) {
        ASSERT(*(int *)(P2K(PTE_ADDRESS(*get_pte(&pg, i << 12, false)))) ==
               (int)i);
        ASSERT(*(int *)(i << 12) == (int)i);
    }
    //printk("get pte ok\n");
    free_pgdir(&pg);
    attach_pgdir(&pg);
    for (u64 i = 0; i < 100000; i++)
        kfree_page(p[i]);
    ASSERT(kalloc_page_cnt.count == p0);
    printk("vm_test PASS\n");
}

void trap_return(u64);

static u64 proc_cnt[22] = { 0 }, cpu_cnt[4] = { 0 };
static Semaphore myrepot_done;

u64 syscall_myreport(u64 id)
{
    //printk("cpuid = %lld, pid = %lld\n", cpuid(), id);
    //printk("syscall myreport start\n");
    static bool stop;
    ASSERT(id < 22);
    //printk("id = %lld, stop = %d\n", id, stop);
    if (stop)
        return 0;
    proc_cnt[id]++;
    cpu_cnt[cpuid()]++;
    //if (proc_cnt[id] % 1000 == 0)
    //    printk("cpuid = %lld, pid = %lld, proc_cnt=%lld\n", cpuid(), id, proc_cnt[id]);
    //printk("proc_cnt[%lld] = %lld\n", id, proc_cnt[id]);
    if (proc_cnt[id] > 12345) {
        stop = true;
	//printk("proc %d stop\n", thisproc()->pid);
        post_sem(&myrepot_done);
	//printk("post sem my_report ok, sem val = %d\n", myrepot_done.val);
    }
    return 0;
}

void user_proc_test()
{
    printk("user_proc_test\n");
    init_sem(&myrepot_done, 0);
    extern char loop_start[], loop_end[];
    //printk("EXTMEM = %x\n", EXTMEM);
    int pids[22];
    for (int i = 0; i < 22; i++) {
          //printk("create proc start\n");
	auto p = create_proc();
	  //printk("create proc ok, get pte start, loop start = %llx, loop end = %llx\n", (u64)loop_start, (u64)loop_end);
	for (u64 q = (u64)loop_start; q < (u64)loop_end; q += PAGE_SIZE) {
	    *get_pte(&p->pgdir, EXTMEM + q - (u64)loop_start, true) =
                    K2P(q) | PTE_USER_DATA;
	      //printk("set pte of va %llx ok\n", EXTMEM + q - (u64)loop_start);
        }
	  //printk("get pte ok, p->pgdir.pt = %llx\n", (u64)(p->pgdir.pt));
        ASSERT(p->pgdir.pt);

        // TODO: setup the user context
        // 1. set x0 = i
        // 2. set elr = EXTMEM
        // 3. set spsr = 0
	p->ucontext->x[0] = i;
	p->ucontext->elr = EXTMEM;
	p->ucontext->spsr = 0;
	  //printk("ucontext ok\n");

        pids[i] = start_proc(p, trap_return, 0);
        printk("pid[%d] = %d\n", i, pids[i]);
    }
      //printk("create procs ok\n");
    ASSERT(wait_sem(&myrepot_done));
    printk("done\n");
    for (int i = 0; i < 22; i++)
        ASSERT(kill(pids[i]) == 0);
      //printk("kill pid ok\n");
    for (int i = 0; i < 22; i++) {
        int code;
	  //printk("wait for pid start\n");
        int pid = wait(&code);
        printk("proc %d killed\n", pid);
        ASSERT(code == -1);
    }
    printk("user_proc_test PASS\nRuntime:\n");
    for (int i = 0; i < 4; i++)
        printk("CPU %d: %llu\n", i, cpu_cnt[i]);
    for (int i = 0; i < 22; i++)
        printk("Proc %d: %llu\n", i, proc_cnt[i]);
}
