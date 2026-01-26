//
// File-system system calls implementation.
// Mostly argument checking, since we don't trust
// user code, and calls into file.c and fs.c.
//

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/mman.h>
#include <stddef.h>

#include "syscall.h"
#include <aarch64/mmu.h>
#include <common/defines.h>
#include <common/spinlock.h>
#include <common/string.h>
#include <fs/file.h>
#include <fs/fs.h>
#include <fs/inode.h>
#include <fs/pipe.h>
#include <kernel/mem.h>
#include <kernel/paging.h>
#include <kernel/printk.h>
#include <kernel/proc.h>
#include <kernel/sched.h>

struct iovec {
    void *iov_base; /* Starting address. */
    usize iov_len; /* Number of bytes to transfer. */
};

struct file **fd2file_p(int fd, bool alloc)
{
    Proc *p = thisproc();
    File **oftp = p->oftable.oft;
    File **prev = NULL;
    bool start = true;
    while(true) {
        if(!oftp) {
	      //printk("oftable is empty in proc %d addr 0x%llx\n", p->pid, (u64)p);
	    if(!alloc) return NULL;
	    else {
		if(start) oftp = prev = p->oftable.oft = (File**)kalloc_page();
		else {
		    *(prev + OFT) = (File*)kalloc_page();
		    oftp = prev = (File**)*(prev + OFT);
		}
		start = false;
	    }
	}
        if((long unsigned int)fd < OFT) {
	    return oftp + fd;
	}
        oftp = (File**)*(oftp + OFT);
        fd -= OFT;
    }
}
/** 
 * Get the file object by fd. Return null if the fd is invalid.
 */
static struct file *fd2file(int fd)
{
    /* (Final) TODO BEGIN */
    File **p = fd2file_p(fd, false);
    if(p) return *p;
    else return NULL;
    /* (Final) TODO END */
}

/*
 * Allocate a file descriptor for the given file.
 * Takes over file reference from caller on success.
 */
int fdalloc(struct file *f)
{
    /* (Final) TODO BEGIN */
    for(usize fd = 0; fd < NFILE; fd++) {
        if(!fd2file(fd)) {
    	      //printk("write fd %lld in proc %d\n", fd, thisproc()->pid);
	    *fd2file_p(fd, true) = f;
            return (int)fd;
	}
    }
    return -1;
    /* (Final) TODO END */
}

define_syscall(ioctl, int fd, u64 request)
{
    // 0x5413 is TIOCGWINSZ (I/O Control to Get the WINdow SIZe, a magic request
    // to get the stdin terminal size) in our implementation. Just ignore it.
    ASSERT(request == 0x5413);
    (void)fd;
    return 0;
}

define_syscall(mmap, void *addr, int length, int prot, int flags, int fd,
               int offset)
{
    /* (Final) TODO BEGIN */
      //printk("mmap start\n");
    ASSERT(!addr);
    ASSERT(!offset);

    File *f = fd2file(fd);

    int pte_flag = PTE_USER_DATA | PTE_VALID;
    if(prot & PROT_WRITE) {
        if(!(f->writable) && !(flags & MAP_PRIVATE)) return -1;
	pte_flag |= PTE_RW;
    } else pte_flag |= PTE_RO;
    ASSERT(prot & PROT_READ);
    if(!(f->readable)) return -1;

    struct vma *v = vma_alloc();
    v->end = v->start + length;
    v->length = length;
    v->permission = pte_flag;
    v->flags = flags;
    v->file = f;
    file_dup(f);

    addr = (void*)(v->start);
    release_spinlock(&(v->lock));
      //printk("mmap ok, returning 0x%llx\n", (u64)addr);
    return (u64)addr;
    /* (Final) TODO END */
}

define_syscall(munmap, void *addr, size_t length)
{
    /* (Final) TODO BEGIN */
    Proc *p = thisproc();
    struct pgdir *pd = &(p->pgdir);
    struct vma *v = p->vma;
    struct vma *prev = NULL;
    while(v) {
	if((u64)addr >= v->start && (u64)addr < v->end) break;
	prev = v;
	v = v->next;
    }
    if(!v) return -1;

    copyin_file(pd, v, (u64)addr, (usize)length);
    if((u64)addr == v->start && (u64)addr + length == v->end) {
	file_close(v->file);
	if(prev) prev->next = v->next;
	else p->vma = v->next;
	kfree(v);
    } else if((u64)addr == v->start) {
	acquire_spinlock(&(v->lock));
	v->start += length;
	v->length -= length;
	v->off += length;
	release_spinlock(&(v->lock));
    } else {
	acquire_spinlock(&(v->lock));
	v->end -= length;
	v->length -= length;
	release_spinlock(&(v->lock));
    }
    return 0;
    /* (Final) TODO END */
}

define_syscall(dup, int fd)
{
      //printk("syscall dup start\n");
    struct file *f = fd2file(fd);
    if (!f)
        return -1;
    fd = fdalloc(f);
    file_dup(f);
    if (fd < 0)
        return -1;
      //printk("syscall dup (proc %d): file dup 0x%llx\n", thisproc()->pid, (u64)f);
      //printk("syscall dup end\n");
    return fd;
}

define_syscall(read, int fd, char *buffer, int size)
{
      //printk("syscall read start, fd = %d\n", fd);
    struct file *f = fd2file(fd);
    if (!f || size <= 0 || !user_writeable(buffer, size))
        return -1;
      //printk("syscall read end\n");
      //for(isize i = 0; i < size; i++) printk("%c", *(buffer + i));
    return file_read(f, buffer, size);
}

define_syscall(write, int fd, char *buffer, int size)
{
      //printk("syscall write start\n");
    struct file *f = fd2file(fd);
    if (!f || size <= 0 || !user_readable(buffer, size))
        return -1;
      //printk("syscall write end\n");
    return file_write(f, buffer, size);
}

define_syscall(writev, int fd, struct iovec *iov, int iovcnt)
{
      //printk("syscall writev start, fd = %d\n", fd);
    struct file *f = fd2file(fd);
    struct iovec *p;
    if (!f || iovcnt <= 0 || !user_readable(iov, sizeof(struct iovec) * iovcnt))
        return -1;
      //printk("user readable\n");
    usize tot = 0;
    for (p = iov; p < iov + iovcnt; p++) {
        if (!user_readable(p->iov_base, p->iov_len))
            return -1;
	tot += file_write(f, p->iov_base, p->iov_len);
	//for(usize i = 0; i < p->iov_len; i++) printk("%c", *((char*)(p->iov_base) + i));
    }
      //printk("syscall writev end\n");
    return tot;
}

define_syscall(close, int fd)
{
    /* (Final) TODO BEGIN */
    File **f = fd2file_p(fd, false);
    if(!f || !*f) return -1; 
    file_close(*f);
    *f = 0;
      //printk("syscall close (proc %d): file close, fd = %d\n", thisproc()->pid, fd);
    /* (Final) TODO END */
    return 0;
}

define_syscall(fstat, int fd, struct stat *st)
{
    struct file *f = fd2file(fd);
    if (!f || !user_writeable(st, sizeof(*st)))
        return -1;
    return file_stat(f, st);
}

define_syscall(newfstatat, int dirfd, const char *path, struct stat *st,
               int flags)
{
    if (!user_strlen(path, 256) || !user_writeable(st, sizeof(*st)))
        return -1;
    if (dirfd != AT_FDCWD) {
        printk("sys_fstatat: dirfd unimplemented\n");
        return -1;
    }
    if (flags != 0) {
        printk("sys_fstatat: flags unimplemented\n");
        return -1;
    }

    Inode *ip;
    OpContext ctx;
    bcache.begin_op(&ctx);
    if ((ip = namei(path, &ctx)) == 0) {
        bcache.end_op(&ctx);
        return -1;
    }
    inodes.lock(ip);
    stati(ip, st);
    inodes.unlock(ip);
    inodes.put(&ctx, ip);
    bcache.end_op(&ctx);

    return 0;
}

static int isdirempty(Inode *dp)
{
    usize off;
    DirEntry de;

    for (off = 2 * sizeof(de); off < dp->entry.num_bytes; off += sizeof(de)) {
        if (inodes.read(dp, (u8 *)&de, off, sizeof(de)) != sizeof(de))
            PANIC();
        if (de.inode_no != 0)
            return 0;
    }
    return 1;
}

define_syscall(unlinkat, int fd, const char *path, int flag)
{
    ASSERT(fd == AT_FDCWD && flag == 0);
    Inode *ip, *dp;
    DirEntry de;
    char name[FILE_NAME_MAX_LENGTH];
    usize off;
    if (!user_strlen(path, 256))
        return -1;
    OpContext ctx;
    bcache.begin_op(&ctx);
    if ((dp = nameiparent(path, name, &ctx)) == 0) {
        bcache.end_op(&ctx);
        return -1;
    }

    inodes.lock(dp);

    // Cannot unlink "." or "..".
    if (strncmp(name, ".", FILE_NAME_MAX_LENGTH) == 0 ||
        strncmp(name, "..", FILE_NAME_MAX_LENGTH) == 0)
        goto bad;

    usize inumber = inodes.lookup(dp, name, &off);
    //printk("-- unlink 1\n");
    if (inumber == 0)
        goto bad;
    ip = inodes.get(inumber);
    inodes.lock(ip);

    //printk("-- unlink 2\n");
    if (ip->entry.num_links < 1)
        PANIC();
    if (ip->entry.type == INODE_DIRECTORY && !isdirempty(ip)) {
        inodes.unlock(ip);
        inodes.put(&ctx, ip);
        goto bad;
    }

    //printk("-- unlink 3\n");
    memset(&de, 0, sizeof(de));
    if (inodes.write(&ctx, dp, (u8 *)&de, off, sizeof(de)) != sizeof(de))
        PANIC();
    if (ip->entry.type == INODE_DIRECTORY) {
        //printk("-- unlink dp\n");
        dp->entry.num_links--;
        inodes.sync(&ctx, dp, true);
    }
    //printk("-- unlink 4\n");
    inodes.unlock(dp);
    inodes.put(&ctx, dp);
    ip->entry.num_links--;
    inodes.sync(&ctx, ip, true);
    inodes.unlock(ip);
    inodes.put(&ctx, ip);
    bcache.end_op(&ctx);
    return 0;

bad:
    //printk("-- unlink failed\n");
    inodes.unlock(dp);
    inodes.put(&ctx, dp);
    bcache.end_op(&ctx);
    return -1;
}

/**
    @brief create an inode at `path` with `type`.

    If the inode exists, just return it.

    If `type` is directory, you should also create "." and ".." entries and link
   them with the new inode.

    @note BE careful of handling error! You should clean up ALL the resources
   you allocated and free ALL acquired locks when error occurs. e.g. if you
   allocate a new inode "/my/dir", but failed to create ".", you should free the
   inode "/my/dir" before return.

    @see `nameiparent` will find the parent directory of `path`.

    @return Inode* the created inode, or NULL if failed.
 */
Inode *create(const char *path, short type, short major, short minor,
              OpContext *ctx)
{
    /* (Final) TODO BEGIN */
    //printk("create start\n");
    Inode *parent, *child;
    usize child_no;
    char name[FILE_NAME_MAX_LENGTH];
    if(!(parent = nameiparent(path, name, ctx))) return NULL;
    inodes.lock(parent);
    child_no = inodes.lookup(parent, name, NULL);
    if(child_no) {
	//printk("child found\n");
	inodes.unlock(parent);
	inodes.put(ctx, parent);
	child = inodes.get(child_no);
	inodes.lock(child);
	//printk("return\n");
	if(type == INODE_REGULAR && (child->entry.type == INODE_REGULAR || child->entry.type == INODE_DEVICE)) return child;
	//printk("return1\n");
	inodes.unlock(child);
	inodes.put(ctx, child);
	//printk("return2\n");
	return NULL;
    }
    //printk("aa\n");
    child_no = inodes.alloc(ctx, (InodeType)type);
    child = inodes.get(child_no);
    inodes.lock(child);
    child->entry.major = major;
    child->entry.minor = minor;
    child->entry.num_links = 1;
    inodes.sync(ctx, child, true);
    
    //printk("bb\n");
    usize index = 0, index1 = 0, index2 = 0;
    if(type == INODE_DIRECTORY) {
	index1 = inodes.insert(ctx, child, ".", child_no);
	index2 = inodes.insert(ctx, child, "..", parent->inode_no);
    }
    index = inodes.insert(ctx, parent, name, child_no);
    if(index == (usize)(-1) || index1 == (usize)(-1) || index2 == (usize)(-1)) {
	child->entry.num_links = 0;
	inodes.sync(ctx, child, true);
	inodes.unlock(child);
	inodes.put(ctx, child);
	inodes.unlock(parent);
	inodes.put(ctx, parent);
	return NULL;
    }
   // printk("cc\n");
    if(type == INODE_DIRECTORY) {
	parent->entry.num_links++;
	inodes.sync(ctx, parent, true);
    }
    inodes.unlock(parent);
    inodes.put(ctx, parent);
    //printk("create end\n");
    /* (Final) TODO END */
    return child;
}

define_syscall(openat, int dirfd, const char *path, int omode)
{
      //printk("syscall openat start, path = \"%s\"\n", path);
    int fd;
    struct file *f;
    Inode *ip;

    if (!user_strlen(path, 256))
        return -1;

    if (dirfd != AT_FDCWD) {
        printk("sys_openat: dirfd unimplemented\n");
        return -1;
    }

    OpContext ctx;
    bcache.begin_op(&ctx);
    if (omode & O_CREAT) {
        // FIXME: Support acl mode.
        ip = create(path, INODE_REGULAR, 0, 0, &ctx);
        if (ip == 0) {
	    //printk("ending op\n");
            bcache.end_op(&ctx);
	    //printk("end op ok\n");
            return -1;
        }
    } else {
	  //printk("find file\n");
        if ((ip = namei(path, &ctx)) == 0) {
	      //printk("file not found\n");
            bcache.end_op(&ctx);
	      //printk("returning\n");
            return -1;
        }
	  //printk("file found, inode no %lld\n", ip->inode_no);
        inodes.lock(ip);
    }

      //printk("-------alloc file starts\n");
    if ((f = file_alloc()) == 0 || (fd = fdalloc(f)) < 0) {
        if (f) {
            file_close(f);
	      //printk("syscall openat (proc %d): file close\n", thisproc()->pid);
	}
        inodes.unlock(ip);
        inodes.put(&ctx, ip);
        bcache.end_op(&ctx);
        return -1;
    }
    inodes.unlock(ip);
    bcache.end_op(&ctx);

    f->type = FD_INODE;
    f->ip = ip;
    f->off = 0;
    f->readable = !(omode & O_WRONLY);
    f->writable = (omode & O_WRONLY) || (omode & O_RDWR);

      printk("open: f = 0x%llx, %d\n", (u64)f, f->writable);
      //printk("syscall openat end, fd = %d\n", fd);
    return fd;
}

define_syscall(mkdirat, int dirfd, const char *path, int mode)
{
    Inode *ip;
    if (!user_strlen(path, 256))
        return -1;
    if (dirfd != AT_FDCWD) {
        printk("sys_mkdirat: dirfd unimplemented\n");
        return -1;
    }
    if (mode != 0) {
        printk("sys_mkdirat: mode unimplemented\n");
        return -1;
    }
    OpContext ctx;
    bcache.begin_op(&ctx);
    if ((ip = create(path, INODE_DIRECTORY, 0, 0, &ctx)) == 0) {
        bcache.end_op(&ctx);
        return -1;
    }
    inodes.unlock(ip);
    inodes.put(&ctx, ip);
    bcache.end_op(&ctx);
    return 0;
}

define_syscall(mknodat, int dirfd, const char *path, mode_t mode, dev_t dev)
{
      //printk("syscall mknodat start\n");
    (void)mode;
    Inode *ip;
    if (!user_strlen(path, 256))
        return -1;
    if (dirfd != AT_FDCWD) {
        printk("sys_mknodat: dirfd unimplemented\n");
        return -1;
    }

    unsigned int ma = major(dev);
    unsigned int mi = minor(dev);
    printk("mknodat: path '%s', major:minor %u:%u\n", path, ma, mi);
    OpContext ctx;
    bcache.begin_op(&ctx);
    if ((ip = create(path, INODE_DEVICE, (short)ma, (short)mi, &ctx)) == 0) {
        bcache.end_op(&ctx);
        return -1;
    }
    inodes.unlock(ip);
    inodes.put(&ctx, ip);
    bcache.end_op(&ctx);
      //printk("mknodat end\n");
    return 0;
}

define_syscall(chdir, const char *path)
{
    /**
     * (Final) TODO BEGIN 
     * 
     * Change the cwd (current working dictionary) of current process to 'path'.
     * You may need to do some validations.
     */
    Inode *ip;
    Proc *p = thisproc();
    OpContext ctx;
    bcache.begin_op(&ctx);
    if((ip = namei(path, &ctx))) {
	inodes.lock(ip);
	if(ip->entry.type != INODE_DIRECTORY) {
            inodes.unlock(ip);
	    inodes.put(&ctx, ip);
	    bcache.end_op(&ctx);
	    printk("sys_chdir: path not a directory\n");
	    return -1;
	}
	inodes.unlock(ip);
        inodes.put(&ctx, p->cwd);
	bcache.end_op(&ctx);
	p->cwd = ip;
	return 0;
    } else {
	bcache.end_op(&ctx);
	printk("sys_chdir: path not found\n");
	return -1;
    }
    /* (Final) TODO END */
}

define_syscall(pipe2, int pipefd[2], int flags)
{
    /* (Final) TODO BEGIN */
      printk("syscall pipe start\n");
    File *rf, *wf;
    int fd0, fd1;

    pipe_alloc(&rf, &wf);
    fd0 = -1;
      printk("allocating files for pipe\n");
    if((fd0 = fdalloc(rf)) < 0 || (fd1 = fdalloc(wf)) < 0) {
	if(fd0 >= 0) *fd2file_p(fd0, true) = 0;
	file_close(rf);
	file_close(wf);
	return -1;
    }

    pipefd[0] = fd0;
    pipefd[1] = fd1;
    (void)flags;
      printk("syscall pipe end\n");
    return 0;
    
    /* (Final) TODO END */
}
