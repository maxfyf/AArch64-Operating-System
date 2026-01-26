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

static struct ftable ftable;

void init_ftable() {
    init_spinlock(&(ftable.lock));
    memset(ftable.ft, 0, NFILE * sizeof(File));
}

void init_oftable(struct oftable *oftable) {
    oftable->oft = (File**)kalloc_page();
    memset(oftable->oft, 0, PAGE_SIZE);
}
void free_oftable(struct oftable *oftable) {
    File **next = oftable->oft;
    File **current;
    while(next) {
	current = next;
	for(usize i = 0; i < OFT; i++) if(*(current + i)) {
	    file_close(*(current + i));
	    *(current + i) = 0;
	}
	next = (File**)*(current + OFT);
	kfree_page(current);
    }
    oftable->oft = NULL;
}

struct file* file_alloc() {
    File *f, *res = NULL;
    acquire_spinlock(&(ftable.lock));
    for(usize i = 0; i < NFILE; i++) {
	f = ftable.ft + i;
	if(!(f->ref)) {
	    res = f;
	    res->ref = 1;
	    break;
	}
    }
    release_spinlock(&(ftable.lock));
    return res;
}

struct file* file_dup(struct file* f) {
    acquire_spinlock(&(ftable.lock));
    ASSERT(f->ref);
    f->ref++;
    release_spinlock(&(ftable.lock));
    return f;
}

void file_close(struct file* f) {
    acquire_spinlock(&(ftable.lock));
    ASSERT(f->ref);
    f->ref--;
    if(f->ref) {
	release_spinlock(&(ftable.lock));
    } else {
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
}

int file_stat(struct file* f, struct stat* st) {
    stati(f->ip, st);
    return 0;
}

isize file_read(struct file* f, char* addr, isize n) {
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
    return res;
}

isize file_write(struct file* f, char* addr, isize n) {
    if(f->writable == 0) return -1;
    usize l;
    isize res = 0;
    if(f->type == FD_PIPE) {
	res = pipe_write(f->pipe, (u64)addr, n);
    } else {
	isize max_op_len = (((OP_MAX_NUM_BLOCKS - 4) >> 1) * BLOCK_SIZE);
	isize i = 0;
	while(i < n) {
	    isize actual_len = n - i;
	    if(actual_len > max_op_len) actual_len = max_op_len;
	    OpContext ctx;
            bcache.begin_op(&ctx);
	    inodes.lock(f->ip);
            l = inodes.write(&ctx, f->ip, (u8*)addr, f->off, (usize)actual_len);
            f->off += l;
	    inodes.unlock(f->ip);
	    bcache.end_op(&ctx);
	    i += (isize)l;
        }
	res = (i == n ? n : -1);
    }
    return res;
}
