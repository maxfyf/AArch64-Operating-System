#include "file.h"
#include <common/defines.h>
#include <common/spinlock.h>
#include <common/sem.h>
#include <common/list.h>
#include <common/string.h>
#include <fs/inode.h>
#include <fs/pipe.h>
#include <kernel/mem.h>
#include <kernel/sched.h>
#include <kernel/printk.h>

// the global file table.
static struct ftable ftable;

void init_ftable() {
    // TODO: initialize your ftable.
    init_spinlock(&(ftable.lock));
    memset(ftable.ft, 0, NFILE * sizeof(File));
}

void init_oftable(struct oftable *oftable) {
    // TODO: initialize your oftable for a new process.
    oftable->oft = (File**)kalloc_page();
    memset(oftable->oft, 0, PAGE_SIZE);
}
void free_oftable(struct oftable *oftable) {
    File **next = oftable->oft;
    File **current;
    //int cnt = 0;
    while(next) {
	//printk("page %d\n", cnt);
	current = next;
	for(usize i = 0; i < OFT; i++) if(*(current + i)) {
	    //printk("oft no %d, ", (int)i);
	    //printk("addr 0x%llx\n", (u64)*(current + i));
	    file_close(*(current + i));
	    //printk("file closed\n");
	    *(current + i) = 0;
	}
	//printk("files closed\n");
	next = (File**)*(current + OFT);
	kfree_page(current);
    }
    oftable->oft = NULL;
}

/* Allocate a file structure. */
struct file* file_alloc() {
    /* (Final) TODO BEGIN */
    File *f, *res = NULL;
    acquire_spinlock(&(ftable.lock));
    for(usize i = 0; i < NFILE; i++) {
	f = ftable.ft + i;
	if(!(f->ref)) {
	    res = f;
	    res->ref = 1;
            //printk("allocate file 0x%llx index %llx\n", (u64)f, i);
	    break;
	}
    }
    release_spinlock(&(ftable.lock));
    /* (Final) TODO END */
    return res;
}

/* Increment ref count for file f. */
struct file* file_dup(struct file* f) {
    /* (Final) TODO BEGIN */
    acquire_spinlock(&(ftable.lock));
    //printk("increase ref of file 0x%llx\n", (u64)f);
    ASSERT(f->ref);
    f->ref++;
    //printk("increase into %d\n", f->ref);
    release_spinlock(&(ftable.lock));
    /* (Final) TODO END */
    return f;
}

/* Close file f. (Decrement ref count, close when reaches 0.) */
void file_close(struct file* f) {
    /* (Final) TODO BEGIN */
    acquire_spinlock(&(ftable.lock));
    ASSERT(f->ref);
    f->ref--;
    //printk("decrease ref of file 0x%llx inode no %lld into %d\n", (u64)f, f->ip->inode_no, f->ref);
    if(f->ref) {
	release_spinlock(&(ftable.lock));
    } else {
	//printk("release inode of file 0x%llx inode no %lld\n", (u64)f, f->ip->inode_no);
	File temp = *f;
	f->type = FD_NONE;
        release_spinlock(&(ftable.lock));
	if(temp.type == FD_PIPE) {
	    pipe_close(f->pipe, (int)(f->writable));
	} else {
	    OpContext ctx;
	    bcache.begin_op(&ctx);
	    inodes.put(&ctx, temp.ip);
	    bcache.end_op(&ctx);
	}
    }
    /* (Final) TODO END */
}

/* Get metadata about file f. */
int file_stat(struct file* f, struct stat* st) {
    /* (Final) TODO BEGIN */
    stati(f->ip, st);
    /* (Final) TODO END */
    return 0;
}

/* Read from file f. */
isize file_read(struct file* f, char* addr, isize n) {
    /* (Final) TODO BEGIN */
    if(f->readable == 0) return -1;
    isize res = 0;
    if(f->type == FD_PIPE) {
	res = pipe_read(f->pipe, (u64)addr, n);
    } else {
	inodes.lock(f->ip);
	res = (isize)inodes.read(f->ip, (u8*)addr, f->off, (usize)n);
	f->off += (usize)res;
	inodes.unlock(f->ip);
    }
    /* (Final) TODO END */
    return res;
}

/* Write to file f. */
isize file_write(struct file* f, char* addr, isize n) {
    /* (Final) TODO BEGIN */
    //printk("file write start, addr = 0x%llx, length = 0x%llx\n", (u64)addr, n);
    if(f->writable == 0) return -1;
    usize l;
    isize res = 0;
    if(f->type == FD_PIPE) {
	res = pipe_write(f->pipe, (u64)addr, n);
    } else {
	//printk("writing file no %d\n", (int)(f->ip->inode_no));
	isize max_op_len = (((OP_MAX_NUM_BLOCKS - 4) >> 1) * BLOCK_SIZE);
	isize i = 0;
	while(i < n) {
	    isize actual_len = n - i;
	    if(actual_len > max_op_len) actual_len = max_op_len;
	    //printk("about to write len = 0x%llx\n", (u64)actual_len);
	    OpContext ctx;
            bcache.begin_op(&ctx);
	    inodes.lock(f->ip);
            l = inodes.write(&ctx, f->ip, (u8*)addr, f->off, (usize)actual_len);
	    //printk("write length 0x%llx ok\n", l);
            f->off += l;
	    //printk("offset updated\n");
	    inodes.unlock(f->ip);
	    //printk("inode unlocked\n");
	    bcache.end_op(&ctx);
	    //printk("op ended\n");
	    i += (isize)l;
        }
	res = (i == n ? n : -1);
	//printk("res = %d\n", (int)res);
    }
    //printk("file write end\n");
    /* (Final) TODO END */
    return res;
}
