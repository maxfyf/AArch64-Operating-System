#include <kernel/pt.h>
#include <kernel/mem.h>
#include <common/string.h>
#include <aarch64/intrinsic.h>
#include <kernel/printk.h>

PTEntriesPtr get_pte(struct pgdir *pgdir, u64 va, bool alloc)
{
    // TODO:
    // Return a pointer to the PTE (Page Table Entry) for virtual address 'va' 
    // If the entry not exists (NEEDN'T BE VALID), allocate it if alloc=true, or return NULL if false.
    // THIS ROUTINUE GETS THE PTE, NOT THE PAGE DESCRIBED BY PTE.
    // Return Kernel Address.
    //printk("get pte start\n");
    PTEntriesPtr p0 = pgdir -> pt;
    //printk("p0 = %llx\n", (u64)p0);
    if(p0 == NULL) {
	if(!alloc) return NULL;
	p0 = (PTEntriesPtr)kalloc_page();
	//printk("kalloc page ok, p0 = %llx\n", (u64)p0);
	memset(p0, 0, PAGE_SIZE);
        pgdir -> pt = p0;
	//printk("p0 changed into %llx\n", (u64)(pgdir -> pt));
    }
    PTEntriesPtr p1 = (PTEntriesPtr)(PTE_ADDRESS(*(p0 + VA_PART0(va))));
    //printk("p1 = %llx\n", (u64)p1);
    if(p1 == NULL) {
        if(!alloc) return NULL;
        p1 = (PTEntriesPtr)kalloc_page();
	//printk("kalloc page ok, p1 = %llx\n", (u64)p1);
        memset(p1, 0, PAGE_SIZE);
	*(p0 + VA_PART0(va)) = (u64)K2P((u64)p1) | PTE_USER_DATA;
	//printk("p1 changed into %llx\n", (u64)(*(p0 + VA_PART0(va))));
    } else {
	p1 = (PTEntriesPtr)(P2K((u64)p1));
    }
    PTEntriesPtr p2 = (PTEntriesPtr)(PTE_ADDRESS(*(p1 + VA_PART1(va))));
    //printk("p2 = %llx\n", (u64)p2);
    if(p2 == NULL) {
        if(!alloc) return NULL;
        p2 = (PTEntriesPtr)kalloc_page();
	//printk("kalloc page ok, p2 = %llx\n", (u64)p2);
        memset(p2, 0, PAGE_SIZE);
	*(p1 + VA_PART1(va)) |= (u64)K2P((u64)p2) | PTE_USER_DATA;
	//printk("p2 changed into %llx\n", (u64)(*(p1 + VA_PART1(va))));
    } else {
	p2 = (PTEntriesPtr)(P2K((u64)p2));
    }
    PTEntriesPtr p3 = (PTEntriesPtr)(PTE_ADDRESS(*(p2 + VA_PART2(va))));
    //printk("p3 = %llx\n", (u64)p3);
    if(p3 == NULL) {
        if(!alloc) return NULL;
        p3 = (PTEntriesPtr)kalloc_page();
	//printk("kalloc page ok, p3 = %llx\n", (u64)p3);
        memset(p3, 0, PAGE_SIZE);
	*(p2 + VA_PART2(va)) |= (u64)K2P((u64)p3) | PTE_USER_DATA;
	//printk("p3 changed into %llx\n", (u64)(*(p2 + VA_PART2(va))));
    } else {
	p3 = (PTEntriesPtr)(P2K((u64)p3));
    }
    PTEntriesPtr pg = p3 + VA_PART3(va);
    //printk("get pte end, returning %llx\n", (u64)pg);
    //if(va == (5 << 12)) PANIC();
    return pg;
}

void init_pgdir(struct pgdir *pgdir)
{
    pgdir->pt = NULL;
}

void free_pgdir(struct pgdir *pgdir)
{
    // TODO:
    // Free pages used by the page table. If pgdir->pt=NULL, do nothing.
    // DONT FREE PAGES DESCRIBED BY THE PAGE TABLE
    PTEntriesPtr p0 = pgdir -> pt;
    //printk("free start, pgdir->pt = %llx\n", (u64)(pgdir->pt));
    if(p0 != NULL) {
	for(u64 i0 = 0; i0 < N_PTE_PER_TABLE; i0++) {
	    PTEntriesPtr p1 = (PTEntriesPtr)(PTE_ADDRESS(*(p0 + i0)));
            if(p1 != NULL) {
		p1 = (PTEntriesPtr)P2K((u64)p1);
		//printk("enter p1 addr %llx\n", (u64)p1);
		for(u64 i1 = 0; i1 < N_PTE_PER_TABLE; i1++) {
	            PTEntriesPtr p2 = (PTEntriesPtr)(PTE_ADDRESS(*(p1 + i1)));
		    if(p2 != NULL) {
			p2 = (PTEntriesPtr)P2K((u64)p2);
			//printk("enter p2 addr %llx\n", (u64)p2);
			for(u64 i2 = 0; i2 < N_PTE_PER_TABLE; i2++) {
			    PTEntriesPtr p3 = (PTEntriesPtr)(PTE_ADDRESS(*(p2 + i2)));
			    if(p3 != NULL) {
                                p3 = (PTEntriesPtr)P2K((u64)p3);
				//printk("enter p3 addr %llx\n", (u64)p3);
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
    //printk("pgdir->pt = %llx\n", (u64)(pgdir->pt));
    if (pgdir->pt)
        arch_set_ttbr0(K2P(pgdir->pt));
    else
        arch_set_ttbr0(K2P(&invalid_pt));
}
