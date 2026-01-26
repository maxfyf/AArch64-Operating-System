#pragma once

#include <common/defines.h>
#include <common/sem.h>
#include <common/spinlock.h>
#include <fs/defines.h>
#include <fs/fs.h>
#include <fs/inode.h>
#include <sys/stat.h>
#include <common/list.h>

#define NFILE 65536
#define OFT PAGE_SIZE / sizeof(File*) - 1

typedef struct file {
    enum { FD_NONE, FD_PIPE, FD_INODE } type;
    int ref;
    bool readable, writable;
    union {
        struct pipe* pipe;
        Inode* ip;
    };
    usize off;
} File;

struct ftable {
    SpinLock lock;
    File ft[NFILE];
};

struct oftable {
    File** oft;
};

void init_ftable();
void init_oftable(struct oftable*);
void free_oftable(struct oftable*);

struct file* file_alloc();
struct file* file_dup(struct file* f);
void file_close(struct file* f);
int file_stat(struct file* f, struct stat* st);
isize file_read(struct file* f, char* addr, isize n);
isize file_write(struct file* f, char* addr, isize n);
