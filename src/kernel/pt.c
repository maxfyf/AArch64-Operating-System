#include <aarch64/intrinsic.h>
#include <common/string.h>
#include <kernel/mem.h>
#include <kernel/pt.h>
#include <kernel/paging.h>
#include <kernel/printk.h>

PTEntriesPtr get_pte(struct pgdir *pgdir, u64 va, bool alloc)
{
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

void copy_pt(struct pgdir *dst, struct pgdir *src)
{
    //printk("copy_pt start\n");
    PTEntriesPtr dst0, src0 = src->pt;
    dst0 = dst->pt = (PTEntriesPtr)kalloc_page();
    memset(dst0, 0, PAGE_SIZE);
    //printk("dst0 = 0x%llx\n", (u64)dst0);
    for(usize i = 0; i <= 0x1ff; i++) {
        PTEntriesPtr dst1, src1 = (PTEntriesPtr)(PTE_ADDRESS(*(src0 + i)));
	if(src1) {
	    dst1 = (PTEntriesPtr)kalloc_page();
	    memset(dst1, 0, PAGE_SIZE);
	    //printk("dst1 = 0x%llx\n", (u64)dst1);
	    *(dst0 + i) = (u64)K2P((u64)dst1) | PTE_FLAGS(*(src0 + i));
            for(usize j = 0; j <= 0x1ff; j++) {
		PTEntriesPtr dst2, src2 = (PTEntriesPtr)(PTE_ADDRESS(*((PTEntriesPtr)P2K((u64)src1) + j)));
		if(src2) {
		    dst2 = (PTEntriesPtr)kalloc_page();
		    memset(dst2, 0, PAGE_SIZE);
		    //printk("dst2 = 0x%llx\n", (u64)dst2);
		    *(dst1 + j) = (u64)K2P((u64)dst2) | PTE_FLAGS(*((PTEntriesPtr)P2K((u64)src1) + j));
		    for(usize k = 0; k <= 0x1ff; k++) {
			PTEntriesPtr dst3, src3 = (PTEntriesPtr)(PTE_ADDRESS(*((PTEntriesPtr)P2K((u64)src2) + k)));
			if(src3) {
			    dst3 = (PTEntriesPtr)kalloc_page();
			    memset(dst3, 0, PAGE_SIZE);
			    //printk("dst3 = 0x%llx\n", (u64)dst3);
			    *(dst2 + k) = (u64)K2P((u64)dst3) | PTE_FLAGS(*((PTEntriesPtr)P2K((u64)src2) + k));
			    for(usize l = 0; l <= 0x1ff; l++) {
				PTEntry pte = *((PTEntriesPtr)P2K((u64)src3) + l);
				void *pa = (void*)PTE_ADDRESS(pte);
				if(pa) {
				    //printk("pa = 0x%llx\n", (u64)pa);
				    //dst4 = (PTEntriesPtr)kalloc_page();
				    //memcpy(dst4, (void*)P2K((u64)src4), PAGE_SIZE);
				    //printk("k-allocated va: 0x%llx\n", (i << 39) + (j << 30) + (k << 21) + (l << 12));
				    //printk("dst4 = 0x%llx\n", (u64)dst4);
				    *(dst3 + l) = *((PTEntriesPtr)P2K((u64)src3) + l) = pte | PTE_RO;    // Lazy Allocation for fork
				    //printk("set pte as 0x%llx\n", pte | PTE_RO);
				    page_dup(pa);
				}
			    }
			}
		    }
		}
	    }
	}
    }
    //printk("copy_pt ok\n");
}

void init_pgdir(struct pgdir *pgdir)
{
    pgdir->pt = NULL;
    init_spinlock(&(pgdir->lock));
    pgdir->section_head.prev = pgdir->section_head.next = NULL;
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
    ASSERT(pd && ka);
    ASSERT(!(va & (PAGE_SIZE - 1)));

    PTEntriesPtr pte_p = get_pte(pd, va, true);
    ASSERT(pte_p);
    u64 pa = (u64)K2P((u64)ka);
    u64 pte_flags = PTE_USER_DATA | PTE_VALID;
    if(flags & ST_RO) pte_flags |= PTE_RO;
    *pte_p = pa | pte_flags;
    /* (Final) TODO END */
}

int copyin(struct pgdir *pd, void *va, void *p, usize len)
{
    PTEntriesPtr pte_p;
    void *va0, *pa0;
    usize l;
    while(len > 0) {
	va0 = (void*)((u64)va / PAGE_SIZE * PAGE_SIZE);
	pte_p = get_pte(pd, (u64)va0, false);
	if(!pte_p || (*pte_p & PTE_USER_DATA) != PTE_USER_DATA) return -1;
	pa0 = (void*)PTE_ADDRESS(*pte_p);
	l = (u64)va0 + PAGE_SIZE - (u64)va;
	if(l > len) l = len;
	memcpy(p, (void*)P2K(pa0 + (u64)va - (u64)va0), l);
	len -= l;
	p += l;
	va = va0 + PAGE_SIZE;
    }
    return 0;
}
/*
 * Copy len bytes from p to user address va in page table pgdir.
 * Allocate physical pages if required.
 * Useful when pgdir is not the current page table.
 */
int copyout(struct pgdir *pd, void *va, void *p, usize len)
{
    /* (Final) TODO BEGIN */
    //printk("copyout(%llx, %llx, %llx)\n", (u64)va, (u64)p, len);
    PTEntriesPtr pte_p;
    void *va0, *pa0;
    usize l;
    while(len > 0) {
	va0 = (void*)((u64)va / PAGE_SIZE * PAGE_SIZE);
	//printk("page vaddr: %llx\n", (u64)va0);
	pte_p = get_pte(pd, (u64)va0, true);
	//printk("pte_p: %llx\n", (u64)pte_p);
	if(!pte_p || (*pte_p & PTE_USER_DATA) != PTE_USER_DATA) return -1;
	pa0 = (void*)PTE_ADDRESS(*pte_p);
	//printk("pa: %llx\n", (u64)pa0);
        l = (u64)va0 + PAGE_SIZE - (u64)va;
	if(l > len) l = len;
	if(pa0) memcpy((void*)P2K(pa0 + (u64)va - (u64)va0), p, l);
	else {
	    pa0 = kalloc_page();
	    *pte_p = (u64)K2P((u64)pa0) | PTE_USER_DATA | PTE_VALID;
	}
	//printk("memcpy ok\n");
	len -= l;
	p += l;
	va = va0 + PAGE_SIZE;
    }
    return 0;
    /* (Final) TODO END */
}
int clearout(struct pgdir *pd, void *va, usize len) {
    PTEntriesPtr pte_p;
    void *va0, *pa0;
    usize l;
    while(len > 0) {
        va0 = (void*)((u64)va / PAGE_SIZE * PAGE_SIZE);
        pte_p = get_pte(pd, (u64)va0, true);
        if(!pte_p || (*pte_p & PTE_USER_DATA) != PTE_USER_DATA) return -1;
        pa0 = (void*)PTE_ADDRESS(*pte_p);
        l = (u64)va0 + PAGE_SIZE - (u64)va;
        if(l > len) l = len;
	if(pa0) memset((void*)P2K(pa0 + (u64)va - (u64)va0), 0, l);
	else {    // Lazy Allocation for .bss
	    pa0 = get_zero_page();
	    *pte_p = (u64)K2P((u64)pa0) | PTE_USER_DATA | PTE_VALID | PTE_RO;
	}
        len -= l;
        va = va0 + PAGE_SIZE;
    }
    return 0;
}
