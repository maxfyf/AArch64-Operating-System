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
#include <aarch64/trap.h>
#include <fs/file.h>
#include <fs/inode.h>

extern int fdalloc(struct file *f);
extern void swtch(KernelContext *new_ctx, KernelContext **old_ctx);

int execve(const char *path, char *const argv[], char *const envp[])
{
    /* (Final) TODO BEGIN */
    OpContext ctx;
    bcache.begin_op(&ctx);
    char name[FILE_NAME_MAX_LENGTH];
    Inode *inode = namei(path, &ctx);
    Inode *cwd = nameiparent(path, name, &ctx);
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
    p->pgdir = new_pgdir;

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
    for(usize i = 0; i < ehdr.e_phnum; i++) {
	len_phdr = inodes.read(inode, (u8*)(&phdr), off, sizeof(Elf64_Phdr));
	if(len_phdr != sizeof(Elf64_Phdr)) goto bad;
	if(phdr.p_type != PT_LOAD) continue;
        if(phdr.p_memsz < phdr.p_filesz) goto bad;
	if(phdr.p_vaddr + phdr.p_memsz < phdr.p_vaddr) goto bad;
	if(phdr.p_vaddr % PAGE_SIZE) goto bad;
        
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
	if(section_head.prev && section_head.next) _insert_into_list(&section_head, &(st->stnode));
	memcpy(&section_head, &(st->stnode), sizeof(ListNode));

	off += sizeof(Elf64_Phdr);
    }
    init_sections(&section_head);
    inodes.unlock(inode);
    inodes.put(&ctx, inode);
    bcache.end_op(&ctx);
    inode = 0;

    p->pgdir = old_pgdir;
    u64 sp = USER_STACK_TOP;
    int argc = 0;
    while(argv && argv[argc]) argc++;
    int envc = 0;
    while(envp && envp[envc]) envc++;
    
    u64 *envp_addrs = (u64*)kalloc((envc + 1) * sizeof(u64));
    u64 *argv_addrs = (u64*)kalloc((argc + 1) * sizeof(u64));
    envp_addrs[envc] = 0;
    for(isize i = envc - 1; i >= 0; i--) {
	char *env = envp[i];
	usize len = strlen(env) + 1;
	sp -= len;
	sp = (sp >> 4) << 4;
	if(copyout(&new_pgdir, (void*)sp, env, len) < 0) goto bad;
	envp_addrs[i] = sp;
    }
    argv_addrs[argc] = 0;
    for(isize i = argc - 1; i >= 0; i--) {
	char *arg = argv[i];
	usize len = strlen(arg) + 1;
	sp -= len;
	sp = (sp >> 4) << 4;
	if(copyout(&new_pgdir, (void*)sp, arg, len) < 0) goto bad;
	argv_addrs[i] = sp;
    }
    sp -= (envc + 1) * sizeof(u64);
    sp = (sp >> 4) << 4;
    if(copyout(&new_pgdir, (void*)sp, envp_addrs, (envc + 1) * sizeof(u64)) < 0) goto bad;
    u64 envp_ptr = sp;
    sp -= (argc + 1) * sizeof(u64);
    sp = (sp >> 4) << 4;
    if(copyout(&new_pgdir, (void*)sp, argv_addrs, (argc + 1) * sizeof(u64)) < 0) goto bad;
    u64 argv_ptr = sp;
    sp -= sizeof(int);
    sp = (sp >> 4) << 4;
    if(copyout(&new_pgdir, (void*)sp, &argc, sizeof(int)) < 0) goto bad;
    
    UserContext ucontext;
    sp -= sizeof(UserContext);
    sp = (sp >> 4) << 4;
    p->ucontext = (UserContext*)sp;
    ucontext.elr = ehdr.e_entry;
    ucontext.spsr = 0;
    ucontext.x[0] = argc;
    ucontext.x[1] = argv_ptr;
    ucontext.x[2] = envp_ptr;
    for(int i = 3; i < 18; i++) ucontext.x[i] = 0;
    if(copyout(&new_pgdir, (void*)sp, &ucontext, sizeof(UserContext)) < 0) goto bad;

    sp -= sizeof(KernelContext);
    sp = (sp >> 4) << 4;
    KernelContext *prev_kcontext = p->kcontext;
    p->kcontext = (KernelContext*)sp;
    if(clearout(&new_pgdir, (void*)sp, sizeof(KernelContext)) < 0) goto bad;
    
    kfree_page(p->kstack);
    p->kstack = NULL;

    p->pgdir = new_pgdir;
    free_sections(&old_pgdir);
    free_pgdir(&old_pgdir);

    memset(p->oftable.oft, 0, NFILE * sizeof(File*));
    p->cwd = cwd;

    swtch(p->kcontext, &prev_kcontext);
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
