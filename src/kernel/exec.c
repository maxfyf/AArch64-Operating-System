#include <elf.h>
#include <common/string.h>
#include <common/defines.h>
#include <kernel/console.h>
#include <kernel/proc.h>
#include <kernel/sched.h>
#include <kernel/syscall.h>
#include <kernel/pt.h>
#include <kernel/mem.h>
#include <kernel/paging.h>
#include <kernel/printk.h>
#include <aarch64/trap.h>
#include <aarch64/mmu.h>
#include <fs/file.h>
#include <fs/inode.h>

u64 proc_entry(void (*entry)(u64), u64 arg);
void trap_return(u64);
extern void swtch(KernelContext *new_ctx, KernelContext **old_ctx);

void assert_valid_addr(struct pgdir *pd, u8 *start, usize length, bool stack)
{
    //printk("assert valid addr\n");
    if(stack) {
        usize start0 = (usize)start / PAGE_SIZE * PAGE_SIZE;
        u8 *end = start + length;
        usize end0 = (usize)end / PAGE_SIZE * PAGE_SIZE;

	PTEntriesPtr pte_p;
        for(u64 va = start0; va <= end0; va += PAGE_SIZE) {
	    pte_p = get_pte(pd, va, true);
	    if(!pte_p || !PTE_ADDRESS(*pte_p)) {
	        void *pa = kalloc_page();
		*pte_p = (u64)K2P((u64)pa) | PTE_USER_DATA | PTE_VALID;
	    }
        }
    } else {
	if(get_pte(pd, (u64)start, false) && PTE_ADDRESS(*get_pte(pd, (u64)start, false))) return;
        struct section *st = NULL;
	acquire_spinlock(&(pd->lock));
        _for_in_list(it, pd->section_head.next) {
            struct section *temp = container_of(it, struct section, stnode);
            if((u64)start >= temp->begin && (u64)start < temp->end) {
                st = temp;
	        break;
            }
        }
	release_spinlock(&(pd->lock));
        if(!st) return;
	//printk("pgdir = 0x%llx", (u64)pd);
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
	    //printk("kalloc pa = 0x%llx for va = 0x%llx\n", (u64)pa, va);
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
                    return;
                }
		/*printk("\ncopyout the following content at va = 0x%llx:\n", (u64)(st->begin + st->length - rem));
                for(usize i = (usize)pg; i < (usize)pg + l; i += 16) {
                    printk("0x%llx:    ", i - (usize)pg + (usize)(st->begin));
                    for(usize j = 0; j < 16; j++) printk("%x ",*((u8*)i + j));
                    printk("\n");
                }
                printk("\n==========================================\n");*/
                rem -= l;
            }
            kfree_page(pg);
	}
        //printk("section file read\n");
        if(st->end - st->begin > st->length) clearout(pd, (void*)(st->begin + st->length), st->end - st->begin - st->length);
        //printk("bss cleared\n");
	//printk("pte pointer 0x%llx (addr 0x%llx, flags 0x%llx) for va 0x40a008\n", (u64)get_pte(pd, 0x40a008, false), (u64)PTE_ADDRESS(*get_pte(pd, 0x40a008, false)), (u64)PTE_FLAGS(*get_pte(pd, 0x40a008, false)));
    }
}

int execve(const char *path, char *const argv[], char *const envp[])
{
    /* (Final) TODO BEGIN */
    //printk("execve start\n");
    OpContext ctx;
    bcache.begin_op(&ctx);
    char name[FILE_NAME_MAX_LENGTH];

    //printk("execve: \n");
    //printk("kstack: %llx\n", (u64)(thisproc()->kstack));
    //printk("ucontext addr: %llx\n", (u64)(thisproc()->ucontext));
    //printk("kcontext addr: %llx\n", (u64)(thisproc()->kcontext));

    //printk("---- namei start, Elf64_Ehdr,Phdr size = %x, %x\n", (u32)sizeof(Elf64_Ehdr), (u32)sizeof(Elf64_Phdr));
    Inode *inode = namei(path, &ctx);
    Inode *cwd = nameiparent(path, name, &ctx);
    //printk("namei ok\n");
    if(!inode) {
	bcache.end_op(&ctx);
	return -1;
    }
    File *f = file_alloc();
    //printk("exec (proc %d): file alloc\n", thisproc()->pid);
    if(!f) {
	inodes.put(&ctx, inode);
	bcache.end_op(&ctx);
	return -1;
    }
    f->type = FD_INODE;
    f->readable = true;
    f->writable = false;
    f->ip = inode;
    f->off = 0;
    /*if(fdalloc(f) == -1) {
	inodes.put(&ctx, inode);
	bcache.end_op(&ctx);
	return -1;
    }*/
    Proc *p = thisproc();
    //if(p->pid == 6) printk("execve: ttbr of proc 6 = 0x%llx\n", arch_get_ttbr0());
    struct pgdir new_pgdir;
    struct pgdir *pd = &(p->pgdir);
    if(!pd->pt) {
	inodes.put(&ctx, inode);
	bcache.end_op(&ctx);
	return -1;
    }

    //struct pgdir new_pgdir;
    //init_pgdir(&new_pgdir);
    //memcpy(&(p->pgdir), &new_pgdir, sizeof(struct pgdir));
    init_pgdir(&new_pgdir);

    Elf64_Ehdr ehdr;
    Elf64_Phdr phdr;
    usize len_ehdr, len_phdr;
    inodes.lock(inode);
    len_ehdr = inodes.read(inode, (u8*)(&ehdr), 0, sizeof(Elf64_Ehdr));
    if(len_ehdr != sizeof(Elf64_Ehdr)) goto bad;
    if(ehdr.e_ident[EI_MAG0] != ELFMAG0 || ehdr.e_ident[EI_MAG1] != ELFMAG1 || ehdr.e_ident[EI_MAG2] != ELFMAG2 || ehdr.e_ident[EI_MAG3] != ELFMAG3) goto bad;
    if(ehdr.e_type != ET_EXEC) goto bad;
    if(ehdr.e_machine != EM_AARCH64) goto bad;

    usize off = ehdr.e_phoff;
    ListNode section_head;
    section_head.prev = section_head.next = NULL;
    struct section *st;
    //printk("pht num = %d, pht size = %d, entsize = %d\n", ehdr.e_phnum, (int)sizeof(Elf64_Phdr), (int)ehdr.e_phentsize);
    for(usize i = 0; i < ehdr.e_phnum; i++) {
        //printk("pht %llu\n", i);
	len_phdr = inodes.read(inode, (u8*)(&phdr), off, sizeof(Elf64_Phdr));
	//printk("parse type 0x%x program starting at 0x%llx, and ending at 0x%llx, with offset 0x%llx and file size 0x%llx\n", phdr.p_type, (u64)phdr.p_vaddr, (u64)(phdr.p_vaddr + phdr.p_memsz), (u64)phdr.p_offset, (u64)phdr.p_filesz);
	if(len_phdr != sizeof(Elf64_Phdr)) goto bad;
	if(phdr.p_type != PT_LOAD) continue;
        if(phdr.p_memsz < phdr.p_filesz) goto bad;
       
	st = (struct section*)kalloc(sizeof(struct section));
	memset(st, 0, sizeof(struct section));
	st->begin = (u64)phdr.p_vaddr;
	st->end = (u64)(phdr.p_vaddr + phdr.p_memsz);
	u64 flags = ST_FILE;
        ASSERT(phdr.p_flags & PF_R);
        if(!(phdr.p_flags & PF_W)) flags |= ST_RO;
	st->flags = flags;
	st->fp = f;
	file_dup(f);
	//printk("exec: section file dup 0x%llx\n", (u64)f);
	st->offset = phdr.p_offset;
	st->length = phdr.p_filesz;
	init_list_node(&(st->stnode));
	if(section_head.prev && section_head.next) _insert_into_list(section_head.next, &(st->stnode));
	memcpy(&section_head, &(st->stnode), sizeof(ListNode));

	off += ehdr.e_phentsize;
    }
    st = (struct section*)kalloc(sizeof(struct section));
    memset(st, 0, sizeof(struct section));
    st->begin = USER_HEAP_BOTTOM;
    st->end = USER_HEAP_BOTTOM;
    st->flags = ST_FILE | ST_HEAP;
    st->fp = f;
    file_dup(f);
    init_list_node(&(st->stnode));
    if(section_head.prev && section_head.next) _insert_into_list(section_head.next, &(st->stnode));
    //memcpy(&section_head, &(st->stnode), sizeof(ListNode));

    acquire_spinlock(&(pd->lock));
    memcpy(&(new_pgdir.section_head), &section_head, sizeof(ListNode));
    release_spinlock(&(pd->lock));
    inodes.unlock(inode);
    inodes.put(&ctx, inode);
    bcache.end_op(&ctx);
    inode = 0;
    //memcpy(&new_pgdir, &(p->pgdir), sizeof(struct pgdir));

    /*printk("1. argv = 0x%llx\n", (u64)argv);
    if(argv) {
        printk("argv[0] = 0x%llx\n", (u64)*(argv));
        if((u64)*(argv)) printk("*argv[0] = \"%s\"\n", argv[0]);
    }*/

    //memcpy(&(p->pgdir), &old_pgdir, sizeof(struct pgdir));
    u64 sp = USER_STACK_TOP - STACK_GUARD_SIZE;
    //printk("User stack top: 0x%llx\n", sp);
    //printk("2. argv = 0x%llx\n", (u64)argv);
    /*if(argv) {
        printk("argv[0] = 0x%llx\n", (u64)*(argv));
        if((u64)*(argv)) printk("*argv[0] = \"%s\"\n", argv[0]);
    }*/

    for(isize i = 0; i < STACK_GUARD_SIZE; i += PAGE_SIZE) assert_valid_addr(&new_pgdir, (void*)(sp + i), 0, true);
    
    u64 argc = 0;
    //printk("3. argv = 0x%llx\n", (u64)argv);
    if(argv) {
	//printk("==========asserting addr 0x%llx, ttbr = 0x%llx, pgdir = 0x%llx\n", (u64)argv, arch_get_ttbr0(), (u64)(pd->pt));
	assert_valid_addr(pd, (u8*)argv, 0, false);
	while(argv[argc]) {
	    //printk("argv[%lld]: 0x%llx\n", argc, (u64)argv[argc]);
	    argc++;
	}
    }
    //printk("envp = 0x%llx\n", (u64)envp);
    u64 envc = 0;
    if(envp) {
	assert_valid_addr(pd, (u8*)envp, 0, false);
	while(envp[envc]) envc++;
    }

    //printk("argc: %lld\n", argc);
    //printk("arguments:    ");
    for(isize i = 0; i < (isize)argc; i++) {
	assert_valid_addr(pd, (u8*)argv[i], 0, false);
	//printk("%s ", argv[i]);
    }
    //printk("\n\n");
    //printk("envc: %lld\n", envc);
    //printk("environment params:    ");
    for(isize i = 0; i < (isize)envc; i++) {
	assert_valid_addr(pd, (u8*)envp[i], 0, false);
	//printk("%s ", envp[i]);
    }
    //printk("\n");

    u64 aux[4];
    u64 *envp_addrs = (u64*)kalloc((envc + 1) * sizeof(u64));
    u64 *argv_addrs = (u64*)kalloc((argc + 1) * sizeof(u64));

    aux[0] = 6;
    aux[1] = PAGE_SIZE;
    aux[2] = aux[3] = 0;
    envp_addrs[envc] = 0;
    for(isize i = envc - 1; i >= 0; i--) {
	char *env = envp[i];
	usize len = strlen(env) + 1;
	sp -= len;
	//sp = (sp >> 4) << 4;
	assert_valid_addr(&new_pgdir, (u8*)sp, len, true);
	if(copyout(&new_pgdir, (void*)sp, env, len) < 0) goto bad;
	//printk("copy out data \"%s\"\n", env);
	envp_addrs[i] = sp;
    }
    sp = (sp >> 2) << 2;
    argv_addrs[argc] = 0;
    for(isize i = argc - 1; i >= 0; i--) {
	char *arg = argv[i];
	usize len = strlen(arg) + 1;
	sp -= len;
	//sp = (sp >> 4) << 4;
	assert_valid_addr(&new_pgdir, (u8*)sp, len, true);
	if(copyout(&new_pgdir, (void*)sp, arg, len) < 0) goto bad;
	//printk("copy out data \"%s\"\n", arg);
	argv_addrs[i] = sp;
    }
    if((argc + envc) & 0x1) sp = (sp >> 4) << 4;
    else sp = (((sp - 8) >> 4) << 4) + 8;
    sp -= 4 * sizeof(u64);
    assert_valid_addr(&new_pgdir, (u8*)sp, 4 * sizeof(u64), true);
    if(copyout(&new_pgdir, (void*)sp, aux, 4 * sizeof(u64)) < 0) goto bad;
    sp -= (envc + 1) * sizeof(u64);
    //sp = (sp >> 4) << 4;
    assert_valid_addr(&new_pgdir, (u8*)sp, (envc + 1) * sizeof(u64), true);
    if(copyout(&new_pgdir, (void*)sp, envp_addrs, (envc + 1) * sizeof(u64)) < 0) goto bad;
    u64 envp_ptr = sp;
    sp -= (argc + 1) * sizeof(u64);
    //sp = (sp >> 4) << 4;
    assert_valid_addr(&new_pgdir, (u8*)sp, (argc + 1) * sizeof(u64), true);
    if(copyout(&new_pgdir, (void*)sp, argv_addrs, (argc + 1) * sizeof(u64)) < 0) goto bad;
    u64 argv_ptr = sp;
    sp -= 8;
    //sp = (sp >> 4) << 4;
    assert_valid_addr(&new_pgdir, (u8*)sp, 8, true);
    if(copyout(&new_pgdir, (void*)sp, &argc, 8) < 0) goto bad;

    kfree(argv_addrs);
    kfree(envp_addrs);

    /*printk("\nstack top:\n");
    for(usize i = (usize)(USER_STACK_TOP - STACK_GUARD_SIZE - 8); i >= sp; i -= 8) {
        printk("0x%llx:    ", i);
	u8 *p = (u8*)P2K(PTE_ADDRESS(*get_pte(&new_pgdir, i, false)));
        for(usize j = 0; j < 8; j++) printk("%x ", *(p + ((i + j) & 0xfff)));
        printk("\n");
    }
    printk("\n==========================================\n");*/
    
    p->ucontext->elr = ehdr.e_entry;
    //printk("ELF entry addr: %llx\n", (long long int)ehdr.e_entry);
    p->ucontext->spsr = 0;
    p->ucontext->usp = sp;
    p->ucontext->x30 = 0;
    p->ucontext->x[0] = argc;
    p->ucontext->x[1] = argv_ptr;
    p->ucontext->x[2] = envp_ptr;
    for(int i = 3; i < 30; i++) p->ucontext->x[i] = 0;

    //if(p->pid > 7) printk("===== Proc %d: fd0 = 0x%llx, fd1 = 0x%llx\n", p->pid, (u64)*(p->oftable.oft), (u64)*(p->oftable.oft + 1));
    acquire_sched_lock();
    free_sections(pd);
    free_pgdir(pd);
    memcpy(pd, &new_pgdir, sizeof(struct pgdir));
    //printk("pgdir: 0x%llx\n", (u64)pd->pt);
    attach_pgdir(pd);
    release_sched_lock();
    //printk("Stack pte = 0x%llx\n", P2K(PTE_ADDRESS((u64)*get_pte(&(p->pgdir), 0x7fffffffd000, false))));

    p->cwd = cwd;
    file_close(f);

    //printk("execve end\n");
    return argc;

bad:
    free_sections(&new_pgdir);
    if(inode) {
        inodes.unlock(inode);
        inodes.put(&ctx, inode);
        bcache.end_op(&ctx);
    }
    file_close(f);
    return -1;
    /* (Final) TODO END */
}
