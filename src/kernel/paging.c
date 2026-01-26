#include <aarch64/mmu.h>
#include <common/defines.h>
#include <common/list.h>
#include <common/sem.h>
#include <common/string.h>
#include <fs/block_device.h>
#include <fs/cache.h>
#include <fs/inode.h>
#include <kernel/mem.h>
#include <kernel/paging.h>
#include <kernel/printk.h>
#include <kernel/proc.h>
#include <kernel/pt.h>
#include <kernel/sched.h>
#include <sys/mman.h>

void init_sections(ListNode *section_head) {
    (void)section_head;    // Implemented in execve
}

void free_sections(struct pgdir *pd) {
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
}

struct section *get_heap_section(struct pgdir *pd) {
    acquire_spinlock(&(pd->lock));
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
    if(size % PAGE_SIZE) return -1;
    Proc *p = thisproc();
    struct pgdir *pd = &(p->pgdir);

    struct section *heap = get_heap_section(pd);
    ASSERT(heap);
    u64 prev = heap->end;
    if(size > 0) {
        u64 next = prev + size;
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
    return prev;
}

int pgfault_handler(u64 iss) {
    Proc *p = thisproc();
    struct pgdir *pd = &(p->pgdir);
    u64 addr = arch_get_far(); // Attempting to access this address caused the page fault

    u64 dfsc = iss & 0x3f;
    struct section *st = NULL;
    acquire_spinlock(&(pd->lock));
    _for_in_list(it, pd->section_head.next) {
	struct section *temp = container_of(it, struct section, stnode);
	if(addr >= temp->begin && addr < temp->end) {
	    st = temp;
	    break;
	}
    }
    release_spinlock(&(pd->lock));
    bool is_stack = (addr < USER_STACK_TOP - STACK_GUARD_SIZE && addr >= USER_STACK_TOP - MAX_STACK_SIZE - STACK_GUARD_SIZE);
    bool is_heap = (st && (st->flags & ST_HEAP));
    bool is_vma = false;
    struct vma *v = p->vma;
    while(v) {
	if(v->start <= addr && v->end > addr) {
	    is_vma = true;
	    break;
	}
	v = v->next;
    }
    switch(dfsc) {
    case 0x04:
    case 0x05:
    case 0x06:
    case 0x07:
    case 0x24:
	if(!st && !is_stack && !is_vma) {
	    p->killed = true;
	    return -1;
	} else {
	    if(is_stack) {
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
	    } else if(is_vma) {
		if(!v) return -1;
		u64 begin = addr / PAGE_SIZE * PAGE_SIZE;
		u64 offset = addr - v->start + v->off;
		u64 flags = ST_FILE;
		if(v->permission & PTE_RO) flags |= ST_RO;
		void *pa = kalloc_page();
		vmmap(pd, begin, pa, flags);

		if(v->file->type != FD_INODE) return -1;
		Inode *ip = v->file->ip;
		if(inodes.read(ip, pa, offset, PAGE_SIZE) != PAGE_SIZE) return -1;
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
	}
	return 0;
    case 0x0d:
    case 0x0e:
    case 0x0f:
	PTEntriesPtr pte_p = get_pte(pd, addr, false);
	void *pa = (void*)PTE_ADDRESS(*pte_p);
	ASSERT(pa);
	void *prev_ka = (void*)P2K((u64)pa);
	void *ka = kalloc_page();
	memcpy(ka, prev_ka, PAGE_SIZE);    // Copy on Write
	*pte_p = K2P((u64)ka) | (PTE_FLAGS(*pte_p) & ~PTE_RO);
	kfree_page(prev_ka);
        return 0;
    default:
        p->killed = true;
        return -1;
    }
}

void copy_sections(ListNode *from_head, ListNode *to_head)
{
    struct section *from, *to;
    _for_in_list(it, from_head->next) {
	from = container_of(it, struct section, stnode);
	to = (struct section*)kalloc(sizeof(struct section));
	memcpy(to, from, sizeof(struct section));
	init_list_node(&(to->stnode));
	if(to_head->prev && to_head->next) _insert_into_list(to_head->next, &(to->stnode));
       	memcpy(to_head, &(to->stnode), sizeof(ListNode));
    }
}

struct vma *vma_alloc() {
    printk("vma alloc start\n");
    struct vma *v = (struct vma*)kalloc(sizeof(struct vma));
    memset(v, 0, sizeof(struct vma));
    init_spinlock(&(v->lock));

    acquire_spinlock(&(v->lock));
    Proc *p = thisproc();
    struct vma *pv = p->vma;
    if(!pv) {
        p->vma = v;
	v->start = VMA_START;
	printk("first vma, v start is 0x%llx\n", v->start);
    } else {
        while(pv->next) pv = pv->next;
	pv->next = v;
	v->start = (pv->end + PAGE_SIZE - 1) / PAGE_SIZE * PAGE_SIZE;
	printk("following vma, v start is 0x%llx\n", v->start);
    }
    printk("vma alloc ok\n");
    return v;
}

void copyin_file(struct pgdir *pd, struct vma *v, u64 addr, usize len) {
    bool front, rear;
    front = (addr == v->start);
    rear = (addr + len == v->end);
    ASSERT(front | rear);

    ASSERT(v->file->type == FD_INODE);
    Inode *ip = v->file->ip;
    u64 offset = v->off + addr - v->start;

    u64 begin = addr / PAGE_SIZE * PAGE_SIZE;
    u64 end = (addr + len - 1) / PAGE_SIZE * PAGE_SIZE;

    OpContext ctx;
    bcache.begin_op(&ctx);
    u64 l, va = addr;
    for(u64 va0 = begin; va0 <= end; va0 += PAGE_SIZE) {
        if(va0 < end) l = va0 + PAGE_SIZE - va;
        else l = addr + len - va;
        PTEntriesPtr pte_p = get_pte(pd, va0, false);
        u64 ka = (u64)P2K(PTE_ADDRESS(*pte_p));
	printk("copyin_file: file 0x%llx, %d\n", (u64)(v->file), v->file->writable);
	if(v->file->writable) ASSERT(inodes.write(&ctx, ip, (u8*)ka + (va - va0), offset, l) == l);
        if(l == PAGE_SIZE || (va0 == begin && front) || (va0 == end && rear)) kfree_page((void*)ka);

        va = va0 + PAGE_SIZE;
    }
    bcache.end_op(&ctx);
}

