#include <aarch64/trap.h>
#include <aarch64/intrinsic.h>
#include <kernel/sched.h>
#include <kernel/printk.h>
#include <driver/interrupt.h>
#include <kernel/proc.h>
#include <kernel/syscall.h>
#include <kernel/paging.h>

#define SPSR_EL1_DAIF_MASK 0xF

void trap_global_handler(UserContext *context)
{
    thisproc()->ucontext = context;

    u64 esr = arch_get_esr();
    u64 ec = esr >> ESR_EC_SHIFT;
    u64 iss = esr & ESR_ISS_MASK;
    u64 ir = esr & ESR_IR_MASK;

    arch_reset_esr();

    /*if(ec == ESR_EC_IABORT_EL0) printk("iabort el0\n");
    else if(ec == ESR_EC_IABORT_EL1) printk("iablort el1\n");
    else if(ec == ESR_EC_DABORT_EL0) printk("dabort el0\n");
    else if(ec == ESR_EC_DABORT_EL1) printk("dabort el1\n");*/
    switch (ec) {
    case ESR_EC_UNKNOWN: {
        if (ir)
	{
            //printk("return addr elr = 0x%llx, spsr = 0x%llx, pid = %d\n", thisproc()->ucontext->elr, thisproc()->ucontext->spsr, thisproc()->pid);
            PANIC();
	}
	else {
            interrupt_global_handler();
        }
    } break;
    case ESR_EC_SVC64: {
	  //u64 c;
	  //asm volatile("mrs %0, q0" : "=r"(c));
          //printk("syscall - %lld\n", context->x[8]);
	  //printk("---- before syscall %lld: elr = 0x%llx, spsr = 0x%llx, pid = %d, q0[1] = 0x%llx, q0[0] = 0x%llx\n", context->x[8], context->elr, context->spsr, thisproc()->pid, thisproc()->ucontext->q0[1], thisproc()->ucontext->q0[0]);
        syscall_entry(context);
          //printk("syscall - %lld end\n", context->x[8]);
	  //asm volatile("mrs %0, q0" : "=r"(c));
          //printk("---- after syscall %lld: elr = 0x%llx, spsr = 0x%llx, pid = %d, q0[1] = 0x%llx, q0[0] = 0x%llx\n", context->x[8], context->elr, context->spsr, thisproc()->pid, thisproc()->ucontext->q0[1], thisproc()->ucontext->q0[0]);
    } break;
    case ESR_EC_IABORT_EL0:
    case ESR_EC_IABORT_EL1:
    case ESR_EC_DABORT_EL0:
    case ESR_EC_DABORT_EL1: {
        /*if(ec & (1 << 23)) printk("caused by write\n");
        else printk("caused by read\n");*/
        pgfault_handler(iss);
    //printk("---- pgfault return to user 0x%llx, 0x%llx, %d\n", context->elr, context->spsr, thisproc()->pid);
    } break;
    default: {
        printk("Unknwon exception %llu\n", esr);
        PANIC();
    }
    }
    
    // Lab4: stop killed process while returning to user space
    if (thisproc()->killed && (context->spsr & SPSR_EL1_DAIF_MASK) == 0) {
        exit(-1);
    }

}

NO_RETURN void trap_error_handler(u64 type)
{
    printk("Unknown trap type %llu\n", type);
    PANIC();
}
