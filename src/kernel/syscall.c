#include <kernel/syscall.h>
#include <kernel/sched.h>
#include <kernel/pt.h>
#include <kernel/printk.h>
#include <common/sem.h>
#include <test/test.h>
#include <aarch64/intrinsic.h>
#include <kernel/paging.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Woverride-init"

typedef u64 (*syscall)(u64 arg0, u64 arg1, u64 arg2, u64 arg3, u64 arg4, u64 arg5);

void init_syscall()
{
    for (u64 *p = (u64 *)&early_init; p < (u64 *)&rest_init; p++)
        ((void (*)()) * p)();
}

void *syscall_table[NR_SYSCALL] = {
    [0 ... NR_SYSCALL - 1] = NULL,
    [SYS_myreport] = (void *)syscall_myreport,
};

void syscall_entry(UserContext *context)
{
    u64 id = context -> x[8];
    //printk("syscall id: %lld, syscall func 0x%llx\n", id, (u64)syscall_table[id]);
    if(id >= NR_SYSCALL) PANIC();

    syscall call = (syscall)syscall_table[id];
    //if (id == 214)
    //    printk("brk 0: 0x%llx, 1: 0x%llx, 2: 0x%llx, 3: 0x%llx, 4: 0x%llx, 19:%llx\n", context->x[0], context->x[1], context->x[2], context->x[3], context->x[4], context->x[19]);
    context -> x[0] = call(context -> x[0], context -> x[1], context -> x[2], context -> x[3], context -> x[4], context -> x[5]);
}

/** 
 * Check if the virtual address [start,start+size) is READABLE by the current
 * user process.
 */
bool user_readable(const void *start, usize size) {
    /* (Final) TODO BEGIN */
    u64 p = (u64)start / PAGE_SIZE * PAGE_SIZE;
    struct pgdir *pg = &(thisproc()->pgdir);
    bool valid = true;
    PTEntriesPtr pte_p;
    for(; p < (u64)(start + size); p += PAGE_SIZE) {
	pte_p = get_pte(pg, p, false);
	if(!pte_p || (*pte_p & PTE_USER_DATA) != PTE_USER_DATA) {
	    valid = false;
	    break;
	}
    }
    return valid;
    /* (Final) TODO END */
}


/**
 * Check if the virtual address [start,start+size) is READABLE & WRITEABLE by
 * the current user process.
 */
bool user_writeable(const void *start, usize size) {
    /* (Final) TODO Begin */
    u64 p = (u64)start / PAGE_SIZE * PAGE_SIZE;
    struct pgdir *pg = &(thisproc()->pgdir);
    bool valid = true;
    PTEntriesPtr pte_p;
    for(; p < (u64)(start + size); p += PAGE_SIZE) {
        pte_p = get_pte(pg, p, false);
        if(!pte_p || (*pte_p & PTE_USER_DATA) != PTE_USER_DATA || (*pte_p & PTE_RO) == PTE_RO) {
            valid = false;
            break;
        }
    }
    return valid;
    /* (Final) TODO End */
}

/** 
 * Get the length of a string including tailing '\0' in the memory space of
 * current user process return 0 if the length exceeds maxlen or the string is
 * not readable by the current user process.
 */
usize user_strlen(const char *str, usize maxlen) {
    for (usize i = 0; i < maxlen; i++) {
        if (user_readable(&str[i], 1)) {
            if (str[i] == 0)
                return i + 1;
        } else
            return 0;
    }
    return 0;
}

#pragma GCC diagnostic pop
