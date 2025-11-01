#include <kernel/pt.h>
#include <kernel/mem.h>
#include <common/string.h>
#include <aarch64/intrinsic.h>

PTEntriesPtr get_pte(struct pgdir *pgdir, u64 va, bool alloc)
{
    // TODO:
    // Return a pointer to the PTE (Page Table Entry) for virtual address 'va' 
    // If the entry not exists (NEEDN'T BE VALID), allocate it if alloc=true, or return NULL if false.
    // THIS ROUTINUE GETS THE PTE, NOT THE PAGE DESCRIBED BY PTE.
    // Return Kernel Address.
    PTEntriesPtr p0 = pgdir -> pt;
    void* pg0 = (void*)PTE_ADDRESS(*p0);
    if(pg0 == NULL) {
	if(!alloc) return NULL;
	pg0 = kalloc_page();
	memset(pg0, 0, PAGE_SIZE);
        *p0 |= (u64)pg0;
    }
    PTEntriesPtr p1 = (PTEntriesPtr)pg0 + VA_PART0(va);
    void* pg1 = (void*)PTE_ADDRESS(*p1);
    if(pg1 == NULL) {
        if(!alloc) return NULL;
        pg1 = kalloc_page();
        memset(pg1, 0, PAGE_SIZE);
	*p1 |= (u64)pg1;
    }
    PTEntriesPtr p2 = (PTEntriesPtr)pg1 + VA_PART1(va);
    void* pg2 = (void*)PTE_ADDRESS(*p2);
    if(pg2 == NULL) {
        if(!alloc) return NULL;
        pg2 = kalloc_page();
        memset(pg2, 0, PAGE_SIZE);
	*p2 |= (u64)pg2;
    }
    PTEntriesPtr p3 = (PTEntriesPtr)pg2 + VA_PART2(va);
    void* pg3 = (void*)PTE_ADDRESS(*p3);
    if(pg3 == NULL) {
        if(!alloc) return NULL;
        pg3 = kalloc_page();
        memset(pg3, 0, PAGE_SIZE);
	*p3 |= (u64)pg3;
    }
    PTEntriesPtr pg = (PTEntriesPtr)pg3 + VA_PART3(va);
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
    if(p0 != NULL) {
	void* pg0 = (void*)PTE_ADDRESS(*p0);
	for(u64 i0 = 0; i0 < N_PTE_PER_TABLE; i0++) {
	    PTEntriesPtr p1 = (PTEntriesPtr)pg0 + i0;
            if(p1 != NULL) {
                void* pg1 = (void*)PTE_ADDRESS(*p1);
		for(u64 i1 = 0; i1 < N_PTE_PER_TABLE; i1++) {
	            PTEntriesPtr p2 = (PTEntriesPtr)pg1 + i1;
		    if(p2 != NULL) {
                        void* pg2 = (void*)PTE_ADDRESS(*p2);
			for(u64 i2 = 0; i2 < N_PTE_PER_TABLE; i2++) {
			    PTEntriesPtr p3 = (PTEntriesPtr)pg2 + i2;
			    if(p3 != NULL) {
				void* pg3 = (void*)PTE_ADDRESS(*p3);
                                kfree_page(pg3);
			    }
			}
			kfree_page(pg2);
		    }
		}
		kfree_page(pg1);
	    }
	}
	kfree_page(pg0);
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
