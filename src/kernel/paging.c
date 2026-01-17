#include <aarch64/mmu.h>
#include <common/defines.h>
#include <common/list.h>
#include <common/sem.h>
#include <common/string.h>
#include <fs/block_device.h>
#include <fs/cache.h>
#include <kernel/mem.h>
#include <kernel/paging.h>
#include <kernel/printk.h>
#include <kernel/proc.h>
#include <kernel/pt.h>
#include <kernel/sched.h>


void init_sections(ListNode *section_head) {
    /* (Final) TODO BEGIN */
    struct pgdir *pd = &(thisproc()->pgdir);
    memcpy(&(pd->section_head), section_head, sizeof(ListNode));
    /* (Final) TODO END */
}

void free_sections(struct pgdir *pd) {
    /* (Final) TODO BEGIN */
    while(pd->section_head.next && pd->section_head.prev) {
        ListNode *node = pd->section_head.next;
        struct section *st = container_of(node, struct section, stnode);
        if(node->next == node && node->prev == node) memset(&(pd->section_head), 0, sizeof(ListNode));
        else {
            ListNode *next = node->next;
            _detach_from_list(node);
            memcpy(&(pd->section_head), next, sizeof(ListNode));
        }
        kfree(st);
    }
    /* (Final) TODO END */
}

u64 sbrk(i64 size) {
    /**
     * (Final) TODO BEGIN 
     * 
     * Increase the heap size of current process by `size`.
     * If `size` is negative, decrease heap size. `size` must
     * be a multiple of PAGE_SIZE.
     * 
     * Return the previous heap_end.
     */

    (void)size;
    return 0;
    /* (Final) TODO END */
}

int pgfault_handler(u64 iss) {
    Proc *p = thisproc();
    struct pgdir *pd = &p->pgdir;
    u64 addr =
            arch_get_far(); // Attempting to access this address caused the page fault

    /** 
     * (Final) TODO BEGIN
     * 
     * 1. Find the section struct which contains the faulting address `addr`.
     * 2. Check section flags to determine page fault type.
     * 3. Handle the page fault accordingly.
     * 4. Return to user code or kill the process.
     */
    u64 dfsc = iss & 0x3f;
    struct section *st = NULL;
    _for_in_list(it, pd->section_head.next) {
	struct section *temp = container_of(it, struct section, stnode);
	if(addr >= temp->begin && addr < temp->end) {
	    st = temp;
	    break;
	}
    }
    bool is_stack = (addr <= USER_STACK_TOP - STACK_GUARD_SIZE && addr > USER_STACK_TOP - MAX_STACK_SIZE - STACK_GUARD_SIZE);
    if(!st && !is_stack) {
	p->killed = true;
	return -1;
    } else {
	switch(dfsc) {
	case 0x04:
	case 0x05:
	    if(is_stack) {
		u64 end = ((u64)addr + PAGE_SIZE - 1) / PAGE_SIZE * PAGE_SIZE;
		u64 begin = end - PAGE_SIZE;
		u64 flags = PTE_USER_DATA | PTE_RW;
                void *pa = kalloc_page();
	        memset(pa, 0, PAGE_SIZE);
		vmmap(pd, begin, pa, flags);
	    } else {
	        u64 begin = st->begin / PAGE_SIZE * PAGE_SIZE;
                u64 end = (st->end + PAGE_SIZE - 1) / PAGE_SIZE * PAGE_SIZE;
                usize num = (usize)((end - begin) / PAGE_SIZE);
                for(usize i = 0; i < num; i++) {
                    u64 va = begin + (u64)i * PAGE_SIZE;
                    void *pa = kalloc_page();
                    vmmap(pd, va, pa, st->flags);
                }
                if(st->length > 0) {
		    usize rem = st->length, l;
		    u8 *pg = (u8*)kalloc_page();
		    while(rem > 0) {
		        l = rem < PAGE_SIZE ? rem : PAGE_SIZE;
		        l = inodes.read(st->fp->ip, pg, st->offset + st->length - rem, l);
			if(copyout(pd, (void*)(st->begin + st->length - rem), pg, l) == -1) {
			    kfree_page(pg);
			    return -1;
			}
			rem -= l;
		    }
		    kfree_page(pg);
                }
                if(st->end - st->begin > st->length) clearout(pd, (void*)(st->begin + st->length), st->end - st->begin - st->length);
	    }
	    return 0;
        default:
	    p->killed = true;
	    return -1;
	}
    }
    /* (Final) TODO END */
}

void copy_sections(ListNode *from_head, ListNode *to_head)
{
    /* (Final) TODO BEGIN */
    struct section *from, *to;
    _for_in_list(it, from_head->next) {
	from = container_of(it, struct section, stnode);
	to = (struct section*)kalloc(sizeof(struct section));
	memcpy(to, from, sizeof(struct section));
	init_list_node(&(to->stnode));
	if(to_head->prev && to_head->next) _insert_into_list(to_head->next, &(to->stnode));
       	memcpy(to_head, &(to->stnode), sizeof(ListNode));
    }
    /* (Final) TODO END */
}
