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
#include <aarch64/intrinsic.h>
#include <fs/file.h>
#include <fs/inode.h>

extern int fdalloc(struct file *f);
u64 proc_entry(void (*entry)(u64), u64 arg);
void trap_return(u64);
extern void swtch(KernelContext *new_ctx, KernelContext **old_ctx);

void assert_valid_addr(struct pgdir *pd, u8 *start, usize length)
{
    //printk("assert valid addr\n");
    usize start0 = (usize)start / PAGE_SIZE * PAGE_SIZE;
    u8 *end = start + length;
    usize end0 = (usize)end / PAGE_SIZE * PAGE_SIZE;
    PTEntriesPtr pte_p;
    u8 *p;
    for(u64 va = start0; va <= end0; va += PAGE_SIZE) {
	pte_p = get_pte(pd, start0, true);
	//printk("va = %llx, pte_p = %llx\n", va, (u64)pte_p);
	if(!PTE_ADDRESS(*pte_p)) {
	    p = kalloc_page();
	    //printk("kalloc pa = %llx\n", (u64)p);
	    *pte_p = K2P(p) | PTE_USER_DATA;
	}
    }
    attach_pgdir(pd);
}

int execve(const char *path, char *const argv[], char *const envp[])
{
    /* (Final) TODO BEGIN */
    printk("execve start\n");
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
    if(!f) {
	inodes.put(&ctx, inode);
	bcache.end_op(&ctx);
	return -1;
    }
    f->type = FD_INODE;
    f->readable = true;
    f->writable = true;
    f->ip = inode;
    f->off = 0;
    if(fdalloc(f) == -1) {
	inodes.put(&ctx, inode);
	bcache.end_op(&ctx);
	return -1;
    }
    Proc *p = thisproc();
    struct pgdir old_pgdir = p->pgdir;
    if(!old_pgdir.pt) {
	inodes.put(&ctx, inode);
	bcache.end_op(&ctx);
	return -1;
    }
    struct pgdir new_pgdir;
    init_pgdir(&new_pgdir);
    memcpy(&(p->pgdir), &new_pgdir, sizeof(struct pgdir));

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
    //printk("pht num = %d, pht size = %d, entsize = %d\n", ehdr.e_phnum, (int)sizeof(Elf64_Phdr), (int)ehdr.e_phentsize);
    for(usize i = 0; i < ehdr.e_phnum; i++) {
        //printk("pht %llu\n", i);
	len_phdr = inodes.read(inode, (u8*)(&phdr), off, sizeof(Elf64_Phdr));
	//printk("parse type 0x%x program starting at 0x%llx, and ending at 0x%llx, with offset 0x%llx and file size 0x%llx\n", phdr.p_type, (u64)phdr.p_vaddr, (u64)(phdr.p_vaddr + phdr.p_memsz), (u64)phdr.p_offset, (u64)phdr.p_filesz);
	if(len_phdr != sizeof(Elf64_Phdr)) goto bad;
	if(phdr.p_type != PT_LOAD) continue;
        if(phdr.p_memsz < phdr.p_filesz) goto bad;
       
	struct section *st = (struct section*)kalloc(sizeof(struct section));
	memset(st, 0, sizeof(struct section));
	st->begin = (u64)phdr.p_vaddr;
	st->end = (u64)(phdr.p_vaddr + phdr.p_memsz);
	u64 flags = PTE_VALID | PTE_USER_DATA;
        ASSERT(phdr.p_flags & PF_R);
        if(phdr.p_flags & PF_W) flags |= PTE_RW;
        else flags |= PTE_RO;
	st->flags = flags;
	st->fp = f;
	st->offset = phdr.p_offset;
	st->length = phdr.p_filesz;
	init_list_node(&(st->stnode));
	if(section_head.prev && section_head.next) _insert_into_list(section_head.next, &(st->stnode));
	memcpy(&section_head, &(st->stnode), sizeof(ListNode));
	/*_for_in_list(it, section_head.next) {
            struct section *temp = container_of(it, struct section, stnode);
            printk("section from 0x%llx to 0x%llx\n", (u64)(temp->begin), (u64)(temp->end));
        }*/

	off += ehdr.e_phentsize;
    }
    init_sections(&section_head);
    inodes.unlock(inode);
    inodes.put(&ctx, inode);
    bcache.end_op(&ctx);
    inode = 0;
    memcpy(&new_pgdir, &(p->pgdir), sizeof(struct pgdir));

    memcpy(&(p->pgdir), &old_pgdir, sizeof(struct pgdir));
    u64 sp = USER_STACK_TOP;
    int argc = 0;
    while(argv && argv[argc]) argc++;
    int envc = 0;
    while(envp && envp[envc]) envc++;

    printk("argc: %d\n", argc);
    printk("arguments:    ");
    for(isize i = 0; i < argc; i++) printk("%s ", argv[i]);
    printk("\n\n");
    printk("envc: %d\n", envc);
    printk("environment params:    ");
    for(isize i = 0; i < envc; i++) printk("%s ", envp[i]);
    printk("\n");

    u64 *envp_addrs = (u64*)kalloc((envc + 1) * sizeof(u64));
    u64 *argv_addrs = (u64*)kalloc((argc + 1) * sizeof(u64));
    envp_addrs[envc] = 0;
    for(isize i = envc - 1; i >= 0; i--) {
	char *env = envp[i];
	usize len = strlen(env) + 1;
	sp -= len;
	sp = (sp >> 4) << 4;
	assert_valid_addr(&new_pgdir, (u8*)sp, len);
	if(copyout(&new_pgdir, (void*)sp, env, len) < 0) goto bad;
	envp_addrs[i] = sp;
    }
    argv_addrs[argc] = 0;
    for(isize i = argc - 1; i >= 0; i--) {
	char *arg = argv[i];
	usize len = strlen(arg) + 1;
	sp -= len;
	sp = (sp >> 4) << 4;
	assert_valid_addr(&new_pgdir, (u8*)sp, len);
	if(copyout(&new_pgdir, (void*)sp, arg, len) < 0) goto bad;
	argv_addrs[i] = sp;
    }
    sp -= (envc + 1) * sizeof(u64);
    sp = (sp >> 4) << 4;
    assert_valid_addr(&new_pgdir, (u8*)sp, (envc + 1) * sizeof(u64));
    if(copyout(&new_pgdir, (void*)sp, envp_addrs, (envc + 1) * sizeof(u64)) < 0) goto bad;
    u64 envp_ptr = sp;
    sp -= (argc + 1) * sizeof(u64);
    sp = (sp >> 4) << 4;
    assert_valid_addr(&new_pgdir, (u8*)sp, (argc + 1) * sizeof(u64));
    if(copyout(&new_pgdir, (void*)sp, argv_addrs, (argc + 1) * sizeof(u64)) < 0) goto bad;
    u64 argv_ptr = sp;
    sp -= sizeof(int);
    sp = (sp >> 4) << 4;
    assert_valid_addr(&new_pgdir, (u8*)sp, sizeof(int));
    if(copyout(&new_pgdir, (void*)sp, &argc, sizeof(int)) < 0) goto bad;
    
    //arch_set_usp(sp);
    //printk("set usp as 0x%llx\n", sp);
    /*UserContext ucontext;
    sp -= sizeof(UserContext);
    sp = (sp >> 4) << 4;
    p->ucontext = (UserContext*)sp;*/
    p->ucontext->elr = ehdr.e_entry;
    printk("ELF entry addr: %llx\n", (long long int)ehdr.e_entry);
    p->ucontext->spsr = 0;
    p->ucontext->x[0] = argc;
    p->ucontext->x[1] = argv_ptr;
    p->ucontext->x[2] = envp_ptr;
    for(int i = 3; i < 18; i++) p->ucontext->x[i] = 0;
    arch_set_usp(sp);
    u64 usp = arch_get_usp(sp);
    printk("sp = 0x%llx, usp = 0x%llx\n", sp, usp);
    /*assert_valid_addr(&new_pgdir, (u8*)sp, sizeof(UserContext));
    if(copyout(&new_pgdir, (void*)sp, &ucontext, sizeof(UserContext)) < 0) goto bad;

    KernelContext kcontext;
    sp -= sizeof(KernelContext);
    sp = (sp >> 4) << 4;
    KernelContext *prev_kcontext = p->kcontext;
    acquire_sched_lock();
    p->kcontext = (KernelContext*)sp;
    kcontext.lr = (u64)&proc_entry;
    kcontext.x0 = (u64)&trap_return;
    kcontext.x1 = 0;
    for(int i = 0; i < 11; i++) kcontext.x[i] = 0;
    assert_valid_addr(&new_pgdir, (u8*)sp, sizeof(KernelContext));
    if(copyout(&new_pgdir, (void*)sp, &kcontext, sizeof(KernelContext)) < 0) goto bad;*/

    memcpy(&(p->pgdir), &new_pgdir, sizeof(struct pgdir));
    printk("pgdir: 0x%llx\n", (u64)&(p->pgdir));
    free_sections(&old_pgdir);
    free_pgdir(&old_pgdir);

    p->oftable.oft = NULL;
    p->cwd = cwd;

    //swtch(p->kcontext, &prev_kcontext);
    printk("execve end\n");
    return argc;

bad:
    if(p->pgdir.pt == new_pgdir.pt) p->pgdir = old_pgdir;
    free_sections(&new_pgdir);
    free_pgdir(&new_pgdir);
    if(inode) {
        inodes.unlock(inode);
        inodes.put(&ctx, inode);
        bcache.end_op(&ctx);
    }
    return -1;
    /* (Final) TODO END */
}
