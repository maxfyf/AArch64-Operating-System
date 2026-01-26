#include <kernel/mem.h>
#include <kernel/sched.h>
#include <kernel/pt.h>
#include <fs/pipe.h>
#include <fs/file.h>
#include <common/string.h>
#include <kernel/printk.h>

void init_pipe(Pipe *pi)
{
    /* (Final) TODO BEGIN */
    init_spinlock(&(pi->lock));
    init_sem(&(pi->rlock), 0);
    init_sem(&(pi->wlock), 0);
    memset(&(pi->data), 0, PIPE_SIZE);
    pi->nread = 0;
    pi->nwrite = 0;
    pi->readopen = 1;
    pi->writeopen = 1;
    /* (Final) TODO END */
}

void init_read_pipe(File *readp, Pipe *pipe)
{
    /* (Final) TODO BEGIN */
    readp->type = FD_PIPE;
    file_dup(readp);
    readp->readable = 1;
    readp->writable = 0;
    readp->pipe = pipe;
    readp->off = 0;
    /* (Final) TODO END */
}

void init_write_pipe(File *writep, Pipe *pipe)
{
    /* (Final) TODO BEGIN */
    writep->type = FD_PIPE;
    file_dup(writep);
    writep->readable = 0;
    writep->writable = 1;
    writep->pipe = pipe;
    writep->off = 0;
    /* (Final) TODO END */
}

int pipe_alloc(File **f0, File **f1)
{
    /* (Final) TODO BEGIN */
    Pipe *pi = NULL;
    *f0 = *f1 = NULL;
    if(!(*f0 = file_alloc())) goto bad;
    if(!(*f1 = file_alloc())) goto bad;
    if(!(pi = (Pipe*)kalloc(sizeof(Pipe)))) goto bad;
    init_pipe(pi);
    init_read_pipe(*f0, pi);
    init_write_pipe(*f1, pi);
    return 0;

bad:
    if(pi) kfree(pi);
    if(*f0) file_close(*f0);
    if(*f1) file_close(*f1);
    return -1;
    /* (Final) TODO END */
}

void pipe_close(Pipe *pi, int writable)
{
    /* (Final) TODO BEGIN */
    printk("pipe close starts\n");
    acquire_spinlock(&(pi->lock));
    
    if(writable) {
	pi->writeopen = 0;
	post_sem(&(pi->rlock));
    } else {
	pi->readopen = 0;
	post_sem(&(pi->wlock));
    }

    release_spinlock(&(pi->lock));
    if(!(pi->readopen) && !(pi->writeopen)) kfree(pi);
    printk("pipe close ok\n");
    /* (Final) TODO END */
}

int pipe_write(Pipe *pi, u64 addr, int n)
{
    /* (Final) TODO BEGIN */
    Proc *p = thisproc();
    struct pgdir *pd = &(p->pgdir);
    int i = 0;
    acquire_spinlock(&(pi->lock));
    while(i < n) {
	if(!(pi->readopen) || p->killed) {
	    release_spinlock(&(pi->lock));
	    return -1;
	}
	if(pi->nwrite == pi->nread + PIPE_SIZE) {
	    post_sem(&(pi->rlock));
	    release_spinlock(&(pi->lock));
	    wait_sem(&(pi->wlock));
	    acquire_spinlock(&(pi->lock));
	} else {
	    char c;
	    if(copyin(pd, (void*)(addr + i), &c, 1) == -1) break;
	    pi->data[pi->nwrite % PIPE_SIZE] = c;
	    pi->nwrite++;
	    i++;
	}
    }
    post_sem(&(pi->rlock));
    release_spinlock(&(pi->lock));
    return i;
    /* (Final) TODO END */
}

int pipe_read(Pipe *pi, u64 addr, int n)
{
    /* (Final) TODO BEGIN */
    Proc *p = thisproc();
    struct pgdir *pd = &(p->pgdir);
    int i = 0;
    acquire_spinlock(&(pi->lock));
    while(pi->nread == pi->nwrite  && pi->writeopen) {
        release_spinlock(&(pi->lock));
	if(p->killed) return -1;
	wait_sem(&(pi->rlock));
	acquire_spinlock(&(pi->lock));
    }
    for(; i < n; i++) {
	if(pi->nread == pi->nwrite) break;
	char c;
	c = pi->data[pi->nread % PIPE_SIZE];
	pi->nread++;
	if(copyout(pd, (void*)(addr + i), &c, 1) == -1) break;
    }
    post_sem(&(pi->wlock));
    release_spinlock(&(pi->lock));
    return i;
    /* (Final) TODO END */
}
