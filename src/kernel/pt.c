#include <aarch64/intrinsic.h>
#include <common/string.h>
#include <kernel/mem.h>
#include <kernel/pt.h>
#include <kernel/printk.h>

PTEntriesPtr get_pte(struct pgdir *pgdir, u64 va, bool alloc)
{
    // TODO:
    // Return a pointer to the PTE (Page Table Entry) for virtual address 'va'
    // If the entry not exists (NEEDN'T BE VALID), allocate it if alloc=true, or return NULL if false.
    // THIS ROUTINUE GETS THE PTE, NOT THE PAGE DESCRIBED BY PTE.
    
    PTEntriesPtr p0 = pgdir -> pt;
    if(p0 == NULL) {
	if(!alloc) return NULL;
	p0 = (PTEntriesPtr)kalloc_page();
	memset(p0, 0, PAGE_SIZE);
        pgdir -> pt = p0;
    }
    PTEntriesPtr p1 = (PTEntriesPtr)(PTE_ADDRESS(*(p0 + VA_PART0(va))));
    if(p1 == NULL) {
        if(!alloc) return NULL;
        p1 = (PTEntriesPtr)kalloc_page();
        memset(p1, 0, PAGE_SIZE);
	*(p0 + VA_PART0(va)) = (u64)K2P((u64)p1) | PTE_USER_DATA;
    } else {
	p1 = (PTEntriesPtr)(P2K((u64)p1));
    }
    PTEntriesPtr p2 = (PTEntriesPtr)(PTE_ADDRESS(*(p1 + VA_PART1(va))));
    if(p2 == NULL) {
        if(!alloc) return NULL;
        p2 = (PTEntriesPtr)kalloc_page();
        memset(p2, 0, PAGE_SIZE);
	*(p1 + VA_PART1(va)) |= (u64)K2P((u64)p2) | PTE_USER_DATA;
    } else {
	p2 = (PTEntriesPtr)(P2K((u64)p2));
    }
    PTEntriesPtr p3 = (PTEntriesPtr)(PTE_ADDRESS(*(p2 + VA_PART2(va))));
    if(p3 == NULL) {
        if(!alloc) return NULL;
        p3 = (PTEntriesPtr)kalloc_page();
        memset(p3, 0, PAGE_SIZE);
	*(p2 + VA_PART2(va)) |= (u64)K2P((u64)p3) | PTE_USER_DATA;
    } else {
	p3 = (PTEntriesPtr)(P2K((u64)p3));
    }
    PTEntriesPtr pg = p3 + VA_PART3(va);
    return pg;
}

void init_pgdir(struct pgdir *pgdir)
{
    pgdir->pt = NULL;
}

void free_pgdir(struct pgdir *pgdir)
{
    PTEntriesPtr p0 = pgdir -> pt;
    if(p0 != NULL) {
	for(u64 i0 = 0; i0 < N_PTE_PER_TABLE; i0++) {
	    PTEntriesPtr p1 = (PTEntriesPtr)(PTE_ADDRESS(*(p0 + i0)));
            if(p1 != NULL) {
		p1 = (PTEntriesPtr)P2K((u64)p1);
		for(u64 i1 = 0; i1 < N_PTE_PER_TABLE; i1++) {
	            PTEntriesPtr p2 = (PTEntriesPtr)(PTE_ADDRESS(*(p1 + i1)));
		    if(p2 != NULL) {
			p2 = (PTEntriesPtr)P2K((u64)p2);
			for(u64 i2 = 0; i2 < N_PTE_PER_TABLE; i2++) {
			    PTEntriesPtr p3 = (PTEntriesPtr)(PTE_ADDRESS(*(p2 + i2)));
			    if(p3 != NULL) {
                                p3 = (PTEntriesPtr)P2K((u64)p3);
				kfree_page((void*)p3);
			    }
			}
			kfree_page((void*)p2);
		    }
		}
		kfree_page((void*)p1);
	    }
	}
	kfree_page((void*)p0);
	pgdir -> pt = NULL;
    }
}

void attach_pgdir(struct pgdir *pgdir)
{
    extern PTEntries invalid_pt;
    if (pgdir->pt)
        arch_set_ttbr0(K2P(pgdir->pt));
    else
        arch_set_ttbr0(K2P(&invalid_pt));
}

/**
 * Map virtual address 'va' to the physical address represented by kernel
 * address 'ka' in page directory 'pd', 'flags' is the flags for the page
 * table entry.
 */
void vmmap(struct pgdir *pd, u64 va, void *ka, u64 flags)
{
    /* (Final) TODO BEGIN */

    /* (Final) TODO END */
}

/*
 * Copy len bytes from p to user address va in page table pgdir.
 * Allocate physical pages if required.
 * Useful when pgdir is not the current page table.
 */
int copyout(struct pgdir *pd, void *va, void *p, usize len)
{
    /* (Final) TODO BEGIN */

    /* (Final) TODO END */
}
