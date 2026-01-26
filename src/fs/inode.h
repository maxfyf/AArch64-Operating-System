#pragma once
#include <common/list.h>
#include <common/rc.h>
#include <common/spinlock.h>
#include <fs/cache.h>
#include <fs/defines.h>
#include <sys/stat.h>

#define ROOT_INODE_NO 1

typedef struct {
    SleepLock lock;
    RefCount rc;
    ListNode node;
    usize inode_no;
    bool valid;
    InodeEntry entry; 
} Inode;

typedef struct {
    Inode* root;
    usize (*alloc)(OpContext* ctx, InodeType type);
    void (*lock)(Inode* inode);
    void (*unlock)(Inode* inode);
    void (*sync)(OpContext* ctx, Inode* inode, bool do_write);
    Inode* (*get)(usize inode_no);
    void (*clear)(OpContext* ctx, Inode* inode);
    Inode* (*share)(Inode* inode);
    void (*put)(OpContext* ctx, Inode* inode);
    usize (*read)(Inode* inode, u8* dest, usize offset, usize count);
    usize (*write)(OpContext* ctx,
                   Inode* inode,
                   u8* src,
                   usize offset,
                   usize count);

    usize (*lookup)(Inode* inode, const char* name, usize* index);
    usize (*insert)(OpContext* ctx,
                    Inode* inode,
                    const char* name,
                    usize inode_no);

    void (*remove)(OpContext* ctx, Inode* inode, usize index);
} InodeTree;

extern InodeTree inodes;

void init_inodes(const SuperBlock* sblock, const BlockCache* cache);

Inode* namei(const char* path, OpContext* ctx);
Inode* nameiparent(const char* path, char* name, OpContext* ctx);
void stati(Inode* ip, struct stat* st);
