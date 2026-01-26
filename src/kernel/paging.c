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
    (void)section_head;
    /* (Final) TODO END */
}

void free_sections(struct pgdir *pd) {
    /* (Final) TODO BEGIN */
    acquire_spinlock(&(pd->lock));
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
    release_spinlock(&(pd->lock));
    /* (Final) TODO END */
}

struct section *get_heap_section(struct pgdir *pd) {
    acquire_spinlock(&(pd->lock));
    //printk("lock acquired\n");
    _for_in_list(it, pd->section_head.next) {
        struct section *temp = container_of(it, struct section, stnode);
        if(temp->flags & ST_HEAP) return temp;
    }
    return NULL;
}
u64 get_htop(struct pgdir *pd) {
    struct section *heap = get_heap_section(pd);
    release_spinlock(&(pd->lock));
    if(heap) return heap->end;
    else return 0;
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
    //printk("sbrk starts, size = 0x%llx\n", size);
    if(size % PAGE_SIZE) return -1;
    Proc *p = thisproc();
    struct pgdir *pd = &(p->pgdir);

    struct section *heap = get_heap_section(pd);
    ASSERT(heap);
    u64 prev = heap->end;
    if(size > 0) {
        u64 next = prev + size;
        /*PTEntriesPtr pte_p;
        u8 *pg;
        for(u64 va = prev; va < next; va += PAGE_SIZE) {
            pte_p = get_pte(pd, va, true);
            if(!PTE_ADDRESS(*pte_p)) {
                pg = kalloc_page();
                memset(pg, 0, PAGE_SIZE);
                *pte_p = K2P(pg) | PTE_USER_DATA;
            }
        }*/
	heap->end = next;
    } else if(size < 0) {
	size = -size;
	u64 next = prev - size;
	PTEntriesPtr pte_p;
        u8 *pg;
        for(u64 va = prev - PAGE_SIZE; va >= next; va -= PAGE_SIZE) {
            pte_p = get_pte(pd, va, true);
            if(PTE_ADDRESS(*pte_p)) {
		pg = (u8*)P2K(PTE_ADDRESS(*pte_p));
                kfree_page(pg);
            }
        }
        heap->end = next;
    }
    release_spinlock(&(pd->lock));
    //printk("lock released\n");
    //printk("sbrk ok, returns 0x%llx\n", (u64)prev);
    return prev;
    /* (Final) TODO END */
}

int pgfault_handler(u64 iss) {
    Proc *p = thisproc();
    //printk("Proc %d: page fault, return addr elr = 0x%llx, pgdir = %llx, ttbr = %llx\n", p->pid, p->ucontext->elr, (u64)(p->pgdir.pt), arch_get_ttbr0());
    struct pgdir *pd = &(p->pgdir);
    u64 addr = arch_get_far(); // Attempting to access this address caused the page fault

    //printk("fault addr: 0x%llx\n", addr);
    //if(addr == 0x7fffffffe000) printk("pte pointer 0x%llx (addr 0x%llx, flags 0x%llx) for va 0x7fffffffe000\n", (u64)get_pte(pd, 0x7fffffffe000, false), (u64)PTE_ADDRESS(*get_pte(pd, 0x7fffffffe000, false)), (u64)PTE_FLAGS(*get_pte(pd, 0x7fffffffe000, false)));
    
    /** 
     * (Final) TODO BEGIN
     * 
     * 1. Find the section struct which contains the faulting address `addr`.
     * 2. Check section flags to determine page fault type.
     * 3. Handle the page fault accordingly.
     * 4. Return to user code or kill the process.
     */
    u64 dfsc = iss & 0x3f;
    //printk("dfsc = 0x%llx\n", dfsc);
    struct section *st = NULL;
    //printk("traversing section list start, pd = 0x%llx\n", (u64)pd);
    //printk("first section addr: 0x%llx\n", (u64)(pd->section_head.next));
    acquire_spinlock(&(pd->lock));
    _for_in_list(it, pd->section_head.next) {
	//printk("it = 0x%llx\n", (u64)it);
	struct section *temp = container_of(it, struct section, stnode);
	//printk("check section from 0x%llx to 0x%llx\n", (u64)(temp->begin), (u64)(temp->end));
	if(addr >= temp->begin && addr < temp->end) {
	    st = temp;
	    break;
	}
    }
    release_spinlock(&(pd->lock));
    //printk("st addr: 0x%llx\n", (u64)st);
    bool is_stack = (addr < USER_STACK_TOP - STACK_GUARD_SIZE && addr >= USER_STACK_TOP - MAX_STACK_SIZE - STACK_GUARD_SIZE);
    bool is_heap = false;
    if(st && st->flags & ST_HEAP) is_heap = true;
    /*if(!st && !is_stack) {
	printk("wrong addr\n");
	p->killed = true;
	return -1;
    } else {*/
    switch(dfsc) {
    case 0x04:
    case 0x05:
    case 0x06:
    case 0x07:
    case 0x24:
	if(!st && !is_stack) {
	    //printk("wrong addr\n");
	    p->killed = true;
	    return -1;
	} else {
	    //printk("page to be allocated\n");
	    if(is_stack) {
		//printk("stack data\n");
		u64 end = ((u64)addr + PAGE_SIZE - 1) / PAGE_SIZE * PAGE_SIZE;
		u64 begin = end - PAGE_SIZE;
		u64 flags = ST_FILE;
                void *pa = kalloc_page();
		vmmap(pd, begin, pa, flags);
	    } else if(is_heap) {
		u64 begin = (u64)addr / PAGE_SIZE * PAGE_SIZE;
		u64 flags = ST_FILE;
		void *pa = kalloc_page();
		vmmap(pd, begin, pa, flags);
	    } else {
		//printk("section data\n");
		//printk("section begin addr = 0x%llx, section end addr = 0x%llx\n", st->begin, st->end);
		//printk("section offset = 0x%llx\n", st->offset);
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
			    //printk("error\n");
			    kfree_page(pg);
			    return -1;
			}
			/*if(p->pid == 6) {
			    printk("\ncopyout the following content in page fault:\n");
			    for(usize i = (usize)pg; i < (usize)pg + l; i += 16) {
		                printk("0x%llx:    ", i - (usize)pg + (usize)(st->begin));
			        for(usize j = 0; j < 16; j++) printk("%x ",*((u8*)i + j));
			        printk("\n");
    		    	    }
    			    printk("\n==========================================\n");
			}*/

			rem -= l;
		    }
		    kfree_page(pg);
                }
		//printk("section file read\n");
                if(st->end - st->begin > st->length) clearout(pd, (void*)(st->begin + st->length), st->end - st->begin - st->length);
	        //printk("bss cleared\n");
	    }
	}
	return 0;
    case 0x0d:
    case 0x0e:
    case 0x0f:
        //printk("Permission fault\n");
	PTEntriesPtr pte_p = get_pte(pd, addr, false);
	void *pa = (void*)PTE_ADDRESS(*pte_p);
	ASSERT(pa);
	void *prev_ka = (void*)P2K((u64)pa);
	void *ka = kalloc_page();
	memcpy(ka, prev_ka, PAGE_SIZE);    // Copy on Write
	*pte_p = K2P((u64)ka) | (PTE_FLAGS(*pte_p) & ~PTE_RO);
	kfree_page(prev_ka);
	//printk("Permission treated\n");
        return 0;
    default:
        //printk("unknown page fault type\n");
        p->killed = true;
        return -1;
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
