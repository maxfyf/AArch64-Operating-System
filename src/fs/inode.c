#include <common/string.h>
#include <fs/inode.h>
#include <kernel/mem.h>
#include <kernel/printk.h>

/**
    @brief the private reference to the super block.

    @note we need these two variables because we allow the caller to
            specify the block cache and super block to use.
            Correspondingly, you should NEVER use global instance of
            them.

    @see init_inodes
 */
static const SuperBlock* sblock;

/**
    @brief the reference to the underlying block cache.
 */
static const BlockCache* cache;

/**
    @brief global lock for inode layer.

    Use it to protect anything you need.

    e.g. the list of allocated blocks, ref counts, etc.
 */
static SpinLock lock;

/**
    @brief the list of all allocated in-memory inodes.

    We use a linked list to manage all allocated inodes.

    You can implement your own data structure if you want better performance.

    @see Inode
 */
static ListNode head;

// return which block `inode_no` lives on.
static INLINE usize to_block_no(usize inode_no) {
    return sblock->inode_start + (inode_no / (INODE_PER_BLOCK));
}

// return the pointer to on-disk inode.
static INLINE InodeEntry* get_entry(Block* block, usize inode_no) {
    return ((InodeEntry*)block->data) + (inode_no % INODE_PER_BLOCK);
}

// return address array in indirect block.
static INLINE u32* get_addrs(Block* block) {
    return ((IndirectBlock*)block->data)->addrs;
}

// initialize inode tree.
void init_inodes(const SuperBlock* _sblock, const BlockCache* _cache) {
    init_spinlock(&lock);
    init_list_node(&head);
    sblock = _sblock;
    cache = _cache;

    if (ROOT_INODE_NO < sblock->num_inodes)
	inodes.root = inodes.get(ROOT_INODE_NO);
    else
        printk("(warn) init_inodes: no root inode.\n");
}

// initialize in-memory inode.
static void init_inode(Inode* inode) {
    init_sleeplock(&inode->lock);
    init_rc(&inode->rc);
    init_list_node(&inode->node);
    inode->inode_no = 0;
    inode->valid = false;
}

// see `inode.h`.
static usize inode_alloc(OpContext* ctx, InodeType type) {
    ASSERT(type != INODE_INVALID);

    // TODO
    Block* inode_block;
    InodeEntry* inode_entry;
    bool inode_found = false;
    usize inode_no;
    for(usize i = 0; i < sblock->num_inodes; i++) {
	inode_block = cache->acquire(sblock->inode_start + i);
	for(usize j = (i == 0 ? ROOT_INODE_NO + 1 : 0); j < INODE_PER_BLOCK; j++) {
            inode_entry = get_entry(inode_block, j);
	    if(inode_entry->type == INODE_INVALID) {
		inode_found = true;
		inode_no = i * INODE_PER_BLOCK + j;
		break;
	    }
	}
	if(!inode_found) cache->release(inode_block);
	else break;
    }
    ASSERT(inode_found);

    memset(inode_entry, 0, sizeof(InodeEntry));
    inode_entry->type = type;
    cache->sync(ctx, inode_block);
    cache->release(inode_block);
    return inode_no;
}

// see `inode.h`.
static void inode_lock(Inode* inode) {
    //printk("rc of inode %llu is %d\n", inode->inode_no, inode->rc.count);
    ASSERT(inode->rc.count > 0);
    // TODO
    wait_sem(&(inode->lock));
    //printk("lock %llu\n", inode->inode_no);
}

// see `inode.h`.
static void inode_unlock(Inode* inode) {
    ASSERT(inode->rc.count > 0);
    // TODO
    post_sem(&(inode->lock));
    //printk("unlock %llu\n", inode->inode_no);
}

// see `inode.h`.
static void inode_sync(OpContext* ctx, Inode* inode, bool do_write) {
    // TODO
    usize inode_no = inode->inode_no;
    usize inode_block_no = to_block_no(inode_no);
    Block* inode_block = cache->acquire(inode_block_no);
    InodeEntry* inode_entry = get_entry(inode_block, inode_no);
    if(do_write) {
	memcpy(inode_entry, &(inode->entry), sizeof(InodeEntry));
	cache->sync(ctx, inode_block);
    } else {
	memcpy(&(inode->entry), inode_entry, sizeof(InodeEntry));
	inode->valid = true;
    }
    cache->release(inode_block);
}

// see `inode.h`.
static Inode* inode_get(usize inode_no) {
    //printk("inode no = %llu\n", inode_no);
    ASSERT(inode_no > 0);
    ASSERT(inode_no < sblock->num_inodes);
    // TODO
    //printk("get inode %llu\n", inode_no);
    Inode* inode = NULL, *temp;
    acquire_spinlock(&lock);
    //printk("start finding inode in list\n");
    _for_in_list(it, head.next) {
        temp = container_of(it, Inode, node);
        if(temp->inode_no == inode_no) {
            inode = temp;
            break;
        }
    }
    if(inode) {
	//printk("inode found in list\n");
    } else {
	//printk("inode not found in list\n");
	inode = (Inode*)kalloc(sizeof(Inode));
        init_inode(inode);
	//printk("inode initialized\n");
        if(head.prev != &head && head.next != &head) _insert_into_list(head.next, &(inode->node));
	head = inode->node;
	inode->inode_no = inode_no;
	//printk("inode params set\n");
	inode_sync(NULL, inode, false);
	//printk("inode sync ok\n");
    }
    increment_rc(&(inode->rc));
    //printk("rc of inode %llu increased\n", inode->inode_no);
    release_spinlock(&lock);
    return inode;
}
// see `inode.h`.
static void inode_clear(OpContext* ctx, Inode* inode) {
    // TODO
    //inode_lock(inode);
    
    usize block_no;
    for(usize i = 0; i < INODE_NUM_DIRECT; i++) {
	block_no = inode->entry.addrs[i];
        if(block_no) {
            cache->free(ctx, block_no);
	    inode->entry.addrs[i] = 0;
	}
    }
    Block* indirect_block;
    u32* indirect_addrs;
    if(inode->entry.indirect) {
	indirect_block = cache->acquire(inode->entry.indirect);
	indirect_addrs = get_addrs(indirect_block);
	for(usize i = 0; i < INODE_NUM_INDIRECT; i++) {
	    block_no = indirect_addrs[i];
	    if(block_no) {
		cache->free(ctx, block_no);
		indirect_addrs[i] = 0;
	    }
	}
	cache->sync(ctx, indirect_block);
	cache->release(indirect_block);
	cache->free(ctx, inode->entry.indirect);
	inode->entry.indirect = 0;
    }
    inode->entry.num_bytes = 0;
    inode->valid = false;
    inode_sync(ctx, inode, true);

    //inode_unlock(inode);
}

// see `inode.h`.
static Inode* inode_share(Inode* inode) {
    // TODO
    increment_rc(&(inode->rc));
    return inode;
}

// see `inode.h`.
static void inode_put(OpContext* ctx, Inode* inode) {
    // TODO
    //printk("put inode %llu\n", inode->inode_no);
    decrement_rc(&(inode->rc));
    //printk("rc of inode %llu decreased\n", inode->inode_no);

    if(!inode->rc.count && !inode->entry.num_links) {
	acquire_spinlock(&lock);
	inode_clear(ctx, inode);
	if(head.next == &(inode->node) && head.next->prev == &(inode->node)) {
	    init_list_node(&head);
	} else {
            ListNode* next = inode->node.next;
	    _detach_from_list(&(inode->node));
            head = *next;
	}
	release_spinlock(&lock);
	inode->entry.type = INODE_INVALID;
	inode_sync(ctx, inode, true);
	kfree(inode);
    }
}

/**
    @brief get which block is the offset of the inode in.

    e.g. `inode_map(ctx, my_inode, 1234, &modified)` will return the block_no
    of the block that contains the 1234th byte of the file
    represented by `my_inode`.

    If a block has not been allocated for that byte, `inode_map` will
    allocate a new block and update `my_inode`, at which time, `modified`
    will be set to true.

    HOWEVER, if `ctx == NULL`, `inode_map` will NOT try to allocate any new block,
    and when it finds that the block has not been allocated, it will return 0.
    
    @param[out] modified true if some new block is allocated and `inode`
    has been changed.

    @return usize the block number of that block, or 0 if `ctx == NULL` and
    the required block has not been allocated.

    @note the caller must hold the lock of `inode`.
 */
static usize check_block(OpContext* ctx, Inode* inode, usize block_no_in_inode, bool alloc, bool free, bool* modified) {
    ASSERT(block_no_in_inode < INODE_NUM_DIRECT + INODE_NUM_INDIRECT);
    u32* block_no;
    *modified = false;
    if(block_no_in_inode < INODE_NUM_DIRECT) {
	block_no = &(inode->entry.addrs[block_no_in_inode]);
	if(!*block_no && alloc) {
	    ASSERT(ctx);
	    *block_no = cache->alloc(ctx);
            *modified = true;
	    inode_sync(ctx, inode, true);
	} else if(*block_no && free) {
	    ASSERT(ctx);
	    cache->free(ctx, *block_no);
	    *block_no = 0;
	    *modified = true;
	    inode_sync(ctx, inode, true);
	}
	return *block_no;
    } else {
	Block* indirect_block;
	if(!inode->entry.indirect && alloc) {
	    ASSERT(ctx);
	    inode->entry.indirect = cache->alloc(ctx);
	    *modified = true;
            inode_sync(ctx, inode, true);
	}
        indirect_block = cache->acquire(inode->entry.indirect);
        u32* indirect_addrs = get_addrs(indirect_block);
        block_no = &(indirect_addrs[block_no_in_inode - INODE_NUM_DIRECT]);
	if(!*block_no && alloc) {
	    ASSERT(ctx);
	    *block_no = cache->alloc(ctx);
	    *modified = true;
	    cache->sync(ctx, indirect_block);
	    usize _block_no = *block_no;
	    cache->release(indirect_block);
	    return _block_no;
	} else if(free) {
	    ASSERT(ctx && *block_no);
	    cache->free(ctx, *block_no);
	    *block_no = 0;
	    *modified = true;
	    cache->sync(ctx, indirect_block);
	    bool empty = true;
	    for(usize i = 0; i < INODE_NUM_INDIRECT; i++) {
		if(indirect_addrs[i]) {
		    empty = false;
		    break;
		}
	    }
	    cache->release(indirect_block);
	    if(empty) {
	        cache->free(ctx, inode->entry.indirect);
	        inode->entry.indirect = 0;
	        inode_sync(ctx, inode, true);
            }
            return 0;	
	} else {
	    usize _block_no = *block_no;
	    cache->release(indirect_block);
	    return _block_no;
	}
    }
}
static usize _inode_map(OpContext* ctx,
                       Inode* inode,
                       usize offset,
                       bool* modified) {
    // TODO
    ASSERT(offset <= inode->entry.num_bytes);
    usize block_no_in_inode;
    block_no_in_inode = offset / BLOCK_SIZE;
    //inode_lock(inode);
    usize block_no = check_block(ctx, inode, block_no_in_inode, false, false, modified);
    //inode_unlock(inode);
    return block_no;
}
static usize inode_map(OpContext* ctx,
                       Inode* inode,
                       usize offset,
                       bool* modified) {
    // TODO
    //printk("offset = %u, file size = %u\n", offset, inode->entry.num_bytes);
    //ASSERT(offset <= inode->entry.num_bytes);
    usize block_no_in_inode;
    block_no_in_inode = offset / BLOCK_SIZE;
    //inode_lock(inode);
    usize block_no = check_block(ctx, inode, block_no_in_inode, true, false, modified);
    //inode_unlock(inode);
    return block_no;
}

// see `inode.h`.
static usize inode_read(Inode* inode, u8* dest, usize offset, usize count) {
    InodeEntry* entry = &inode->entry;
    if (count + offset > entry->num_bytes)
        count = entry->num_bytes - offset;
    usize end = offset + count;
    ASSERT(offset <= entry->num_bytes);
    ASSERT(end <= entry->num_bytes);
    ASSERT(offset <= end);

    // TODO
    //printk("read inode %llu start, offset = %u, length = %u, file size = %u\n", inode->inode_no, offset, count, inode->entry.num_bytes);
    //inode_lock(inode);
    usize block_no;
    Block* block;
    usize len = count;
    usize rem = BLOCK_SIZE - (offset % BLOCK_SIZE);
    bool modified;
    while(rem < count) {
        block_no = _inode_map(NULL, inode, end - count, &modified);
	block = cache->acquire(block_no);
	memcpy(dest + len - count, block->data + BLOCK_SIZE - rem, rem);
	cache->release(block);
	count -= rem;
	rem = BLOCK_SIZE;
    }
    block_no = _inode_map(NULL, inode, end - count, &modified);
    block = cache->acquire(block_no);
    memcpy(dest + len - count, block->data + BLOCK_SIZE - rem, count);
    cache->release(block);
    //inode_unlock(inode);
    //printk("read inode %llu completed\n", inode->inode_no);
    return len;
}

// see `inode.h`.
static usize inode_write(OpContext* ctx,
                         Inode* inode,
                         u8* src,
                         usize offset,
                         usize count) {
    InodeEntry* entry = &inode->entry;
    usize end = offset + count;
    ASSERT(offset <= entry->num_bytes);
    ASSERT(end <= INODE_MAX_BYTES);
    ASSERT(offset <= end);

    // TODO
    //printk("write inode %llu start, offset = %u, length = %u, file size = %u\n", inode->inode_no, offset, count, inode->entry.num_bytes);
    //inode_lock(inode);
    usize block_no;
    Block* block;
    usize len = count;
    usize rem = BLOCK_SIZE - (offset % BLOCK_SIZE);
    bool modified;
    while(rem < count) {
	block_no = inode_map(ctx, inode, end - count, &modified);
	block = cache->acquire(block_no);
	memcpy(block->data + BLOCK_SIZE - rem, src + len - count, rem);
	cache->sync(ctx, block);
	cache->release(block);
        count -= rem;
	rem = BLOCK_SIZE;
    }
    block_no = inode_map(ctx, inode, end - count, &modified);
    block = cache->acquire(block_no);
    memcpy(block->data + BLOCK_SIZE - rem, src + len - count, count);
    cache->sync(ctx, block);
    cache->release(block);
    //printk("end = %u, prev file size = %u\n", end, entry->num_bytes);
    if(end > entry->num_bytes) {
	entry->num_bytes = end;
	inode_sync(ctx, inode, true);
    }
    //inode_unlock(inode);
    //printk("write inode %llu completed\n", inode->inode_no);
    return len;
}

// see `inode.h`.
static usize inode_lookup(Inode* inode, const char* name, usize* index) {
    InodeEntry* entry = &inode->entry;
    ASSERT(entry->type == INODE_DIRECTORY);

    // TODO
    //inode_lock(inode);
    usize block_no_in_inode;
    usize block_no;
    Block* block;
    usize offset_in_block;
    DirEntry* dir_ent;
    usize inode_no;
    bool modified;
    char* file_name;
    bool file_found = false;
    usize _index;
    if(index) {
	_index = *index;
	*index = 0;
    }
    for(block_no_in_inode = 0; block_no_in_inode < INODE_NUM_DIRECT + ((entry->indirect) ? INODE_NUM_INDIRECT : 0); block_no_in_inode++) {
        block_no = check_block(NULL, inode, block_no_in_inode, false, false, &modified);
	if(!block_no) continue;
        block = cache->acquire(block_no);
        for(offset_in_block = 0; offset_in_block < BLOCK_SIZE / sizeof(DirEntry); offset_in_block++) {
	    dir_ent = (DirEntry*)(block->data) + offset_in_block;
	    inode_no = dir_ent->inode_no;
	    if(!inode_no) continue;
	    file_name = dir_ent->name;
	    if(strlen(file_name) == strlen(name) && !strncmp(file_name, name, strlen(name))) {
		file_found = true;
		break;
	    }
            if(index) (*index)++;
	}
	cache->release(block);
	if(file_found) break;
    }
    //inode_unlock(inode);
    if(file_found) return inode_no;
    else {
	if(index) *index = _index;
        return 0;
    }
}

// see `inode.h`.
static usize inode_insert(OpContext* ctx,
                          Inode* inode,
                          const char* name,
                          usize inode_no) {
    InodeEntry* entry = &inode->entry;
    ASSERT(entry->type == INODE_DIRECTORY);

    // TODO
    //printk("insert inode %llu into inode %llu start\n", inode_no, inode->inode_no);
    usize index;
    ASSERT(!inode_lookup(inode, name, &index));
    //inode_lock(inode);
    usize block_no_in_inode;
    usize block_no;
    Block* block;
    usize offset_in_block;
    DirEntry* dir_ent;
    bool modified;
    bool inserted = false;
    index = 0;
    //printk("start searching for empty entry\n");
    for(block_no_in_inode = 0; block_no_in_inode < INODE_NUM_DIRECT + INODE_NUM_INDIRECT; block_no_in_inode++) {
        block_no = check_block(ctx, inode, block_no_in_inode, true, false, &modified);
        block = cache->acquire(block_no);
        for(offset_in_block = 0; offset_in_block < BLOCK_SIZE / sizeof(DirEntry); offset_in_block++) {
            dir_ent = (DirEntry*)(block->data) + offset_in_block;
            if(!dir_ent->inode_no) {
		dir_ent->inode_no = inode_no;
		strncpy(dir_ent->name, name, strlen(name));
                inserted = true;
		break;
	    }
	    index++;
        }
	if(inserted) {
	    cache->sync(ctx, block);
	    cache->release(block);
	    break;
	} else cache->release(block);
    }
    ASSERT(inserted);
    //printk("empty entry filled\n");
    entry->num_bytes += sizeof(DirEntry);
    inode_sync(ctx, inode, true);
    //inode_unlock(inode);
    //printk("insert inode %llu ok\n", inode_no);
    return index;
}

// see `inode.h`.
static void inode_remove(OpContext* ctx, Inode* inode, usize index) {
    // TODO
    InodeEntry* entry = &inode->entry;
    ASSERT(entry->type == INODE_DIRECTORY);
    ASSERT(index < entry->num_bytes / sizeof(DirEntry));

    //inode_lock(inode);
    usize block_no_in_inode;
    usize block_no;
    Block* block;
    usize offset_in_block;
    DirEntry* dir_ent;
    bool modified;
    bool removed = false;
    bool empty = true;
    for(block_no_in_inode = 0; block_no_in_inode < INODE_NUM_DIRECT + INODE_NUM_INDIRECT; block_no_in_inode++) {
        block_no = check_block(NULL, inode, block_no_in_inode, false, false, &modified);
	block = cache->acquire(block_no);
	for(offset_in_block = 0; offset_in_block < BLOCK_SIZE / sizeof(DirEntry); offset_in_block++) {
	    dir_ent = (DirEntry*)(block->data) + offset_in_block;
            if(dir_ent->inode_no) {
		if(!index) {
		    memset(dir_ent, 0, sizeof(DirEntry));
		    cache->sync(ctx, block);
		    removed = true;
		    break;
		}
		index--;
            }
	}
	if(removed) {
            for(offset_in_block = 0; offset_in_block < BLOCK_SIZE / sizeof(DirEntry); offset_in_block++) {
		dir_ent = (DirEntry*)(block->data) + offset_in_block;
		if(dir_ent->inode_no) {
		    empty = false;
		    break;
		}
            }
	    cache->release(block);
	    if(empty) check_block(ctx, inode, block_no_in_inode, false, true, &modified);
	    break;
	}
	cache->release(block);
    }
    entry->num_bytes -= sizeof(DirEntry);
    inode_sync(ctx, inode, true);
    //inode_unlock(inode);
}

InodeTree inodes = {
    .alloc = inode_alloc,
    .lock = inode_lock,
    .unlock = inode_unlock,
    .sync = inode_sync,
    .get = inode_get,
    .clear = inode_clear,
    .share = inode_share,
    .put = inode_put,
    .read = inode_read,
    .write = inode_write,
    .lookup = inode_lookup,
    .insert = inode_insert,
    .remove = inode_remove,
};
