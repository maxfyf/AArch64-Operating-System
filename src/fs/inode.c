#include <common/string.h>
#include <fs/inode.h>
#include <kernel/mem.h>
#include <kernel/sched.h>
#include <kernel/printk.h>
#include <kernel/console.h>

static const SuperBlock* sblock;

static const BlockCache* cache;

static SpinLock lock;

static ListNode head;

static INLINE usize to_block_no(usize inode_no) {
    return sblock->inode_start + (inode_no / (INODE_PER_BLOCK));
}

static INLINE InodeEntry* get_entry(Block* block, usize inode_no) {
    return ((InodeEntry*)block->data) + (inode_no % INODE_PER_BLOCK);
}

static INLINE u32* get_addrs(Block* block) {
    return ((IndirectBlock*)block->data)->addrs;
}

static Inode* inode_get(usize inode_no);
static void inode_put(OpContext* ctx, Inode* inode);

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

static void init_inode(Inode* inode) {
    init_sleeplock(&inode->lock);
    init_rc(&inode->rc);
    init_list_node(&inode->node);
    inode->inode_no = 0;
    inode->valid = false;
}

static usize inode_alloc(OpContext* ctx, InodeType type) {
    ASSERT(type != INODE_INVALID);

    Block* inode_block = NULL;
    InodeEntry* inode_entry = NULL;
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

static void inode_lock(Inode* inode) {
    ASSERT(inode);
    if(!(inode->rc.count)) inode = inode_get(inode->inode_no);
    wait_sem(&(inode->lock));
}

static void inode_unlock(Inode* inode) {
    ASSERT(inode);
    ASSERT(inode->rc.count > 0);
    post_sem(&(inode->lock));
}

static void inode_sync(OpContext* ctx, Inode* inode, bool do_write) {
    usize inode_no = inode->inode_no;
    usize inode_block_no = to_block_no(inode_no);
    Block* inode_block = cache->acquire(inode_block_no);
    InodeEntry* inode_entry = get_entry(inode_block, inode_no);
    if(do_write) {
	ASSERT(inode->valid);
	memcpy(inode_entry, &(inode->entry), sizeof(InodeEntry));
	cache->sync(ctx, inode_block);
    } else if(inode->valid == false) {
	memcpy(&(inode->entry), inode_entry, sizeof(InodeEntry));
	inode->valid = true;
    }
    cache->release(inode_block);
}

static Inode* inode_get(usize inode_no) {
    ASSERT(inode_no > 0);
    ASSERT(inode_no < sblock->num_inodes);
    Inode* inode = NULL, *temp;
    acquire_spinlock(&lock);
    _for_in_list(it, head.next) {
        temp = container_of(it, Inode, node);
        if(temp->inode_no == inode_no) {
            inode = temp;
            break;
        }
    }
    if(!inode) {
	inode = (Inode*)kalloc(sizeof(Inode));
        init_inode(inode);
        if(head.prev != &head && head.next != &head) _insert_into_list(head.next, &(inode->node));
	head = inode->node;
	inode->inode_no = inode_no;
	inode_sync(NULL, inode, false);
    }
    increment_rc(&(inode->rc));
    release_spinlock(&lock);
    return inode;
}

static void inode_clear(OpContext* ctx, Inode* inode) {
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
    inode_sync(ctx, inode, true);
}

static Inode* inode_share(Inode* inode) {
    increment_rc(&(inode->rc));
    return inode;
}

static void inode_put(OpContext* ctx, Inode* inode) {
    decrement_rc(&(inode->rc));

    if(!inode->rc.count && inode->valid && !inode->entry.num_links) {
	acquire_spinlock(&lock);
	inode_clear(ctx, inode);
	if(head.next == &(inode->node) && head.next->prev == &(inode->node)) {
	    init_list_node(&head);
	} else {
            ListNode* next = inode->node.next;
	    _detach_from_list(&(inode->node));
            head = *next;
	}
	inode->entry.type = INODE_INVALID;
	inode_sync(ctx, inode, true);
	inode->valid = false;
	release_spinlock(&lock);
	kfree(inode);
    }
}

/*static usize multiple_indirect(OpContext* ctx, Inode* inode, u32* indirect_block_no_addr, usize block_no_in_indirect, bool alloc, bool free, bool* modified) {
    Block* indirect_block = cache->acquire(*indirect_block_no_addr);
    u32* indirect_addrs = get_addrs(indirect_block);
    if(block_no_in_indirect >= INODE_NUM_INDIRECT - 1) {
	if(!indirect_addrs[INODE_NUM_INDIRECT - 1]) {
	    if(alloc) {
		ASSERT(ctx);
		indirect_addrs[INODE_NUM_INDIRECT - 1] = cache->alloc(ctx);
		*modified = true;
		inode_sync(ctx, inode, true);
	    }
	}
	usize res = multiple_indirect(ctx, inode, &indirect_addrs[INODE_NUM_INDIRECT - 1], block_no_in_indirect - INODE_NUM_INDIRECT + 1, alloc, free, modified);
	if(free) {
	    bool empty = true;
	    for(usize i = 0; i < INODE_NUM_INDIRECT; i++) {
		if(indirect_addrs[i]) {
		    empty = false;
		    break;
		}
	    }
	    cache->release(indirect_block);
	    if(empty) {
		cache->free(ctx, *indirect_block_no_addr);
		*indirect_block_no_addr = 0;
		inode_sync(ctx, inode, true);
	    }
	}
	else cache->release(indirect_block);
	return res;
    } else {
	u32* block_no_addr = &(indirect_addrs[block_no_in_indirect]);
	if(!*block_no_addr && alloc) {
	    ASSERT(ctx);
	    *block_no_addr = cache->alloc(ctx);
	    *modified = true;
	    cache->sync(ctx, indirect_block);
	    usize block_no = *block_no_addr;
	    cache->release(indirect_block);
	    return block_no;
	} else if(free) {
	    ASSERT(ctx && *block_no_addr);
	    cache->free(ctx, *block_no_addr);
	    *block_no_addr = 0;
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
		cache->free(ctx, *indirect_block_no_addr);
		*indirect_block_no_addr = 0;
		inode_sync(ctx, inode, true);
	    }
	    return 0;
	} else {
	    usize block_no = *block_no_addr;
	    cache->release(indirect_block);
	    return block_no;
	}
    }
}*/
static usize check_block(OpContext* ctx, Inode* inode, usize block_no_in_inode, bool alloc, bool free, bool* modified) {
    //ASSERT(block_no_in_inode < INODE_NUM_DIRECT + INODE_NUM_INDIRECT);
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
	if(!inode->entry.indirect) {
	    if(alloc) {
	        ASSERT(ctx);
	        inode->entry.indirect = cache->alloc(ctx);
	        *modified = true;
                inode_sync(ctx, inode, true);
	    }
	}
	//return multiple_indirect(ctx, inode, &(inode->entry.indirect), block_no_in_inode - INODE_NUM_DIRECT, alloc, free, modified);

	Block* indirect_block = cache->acquire(inode->entry.indirect);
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
    ASSERT(offset <= inode->entry.num_bytes);
    usize block_no_in_inode;
    block_no_in_inode = offset / BLOCK_SIZE;
    usize block_no = check_block(ctx, inode, block_no_in_inode, false, false, modified);
    return block_no;
}

static usize inode_map(OpContext* ctx,
                       Inode* inode,
                       usize offset,
                       bool* modified) {
    usize block_no_in_inode;
    block_no_in_inode = offset / BLOCK_SIZE;
    usize block_no = check_block(ctx, inode, block_no_in_inode, true, false, modified);
    return block_no;
}

static usize inode_read(Inode* inode, u8* dest, usize offset, usize count) {
    InodeEntry* entry = &inode->entry;
    if(entry->type == INODE_DEVICE) return console_read(inode, (char*)dest, (isize)count);
    if (count + offset > entry->num_bytes)
        count = entry->num_bytes - offset;
    usize end = offset + count;
    ASSERT(offset <= entry->num_bytes);
    ASSERT(end <= entry->num_bytes);
    ASSERT(offset <= end);

    //printk("read inode no %lld, offset = 0x%llx, len = 0x%llx\n", inode->inode_no, offset, count);
    //printk("read start\n");
    usize block_no;
    Block* block;
    usize len = count;
    usize rem = BLOCK_SIZE - (offset % BLOCK_SIZE);
    bool modified;
    //printk("entering loop\n");
    while(rem < count) {
        block_no = _inode_map(NULL, inode, end - count, &modified);
	//printk("read block no %llu\n", block_no);
	block = cache->acquire(block_no);
	memcpy(dest + len - count, block->data + BLOCK_SIZE - rem, rem);
	cache->release(block);
	count -= rem;
	rem = BLOCK_SIZE;
    }
    //printk("exiting loop\n");
    block_no = _inode_map(NULL, inode, end - count, &modified);
    //printk("read final block no %llu\n", block_no);
    block = cache->acquire(block_no);
    memcpy(dest + len - count, block->data + BLOCK_SIZE - rem, count);
    cache->release(block);
    /*printk("read data: \n");
    for(usize i = 0; i < len; i += 16) {
        printk("0x%llx:    ", i);
        for(usize j = 0; j < 16; j++) printk("%x ", *(dest + i + j));
        printk("\n");
    }
    printk("\n==========================================\n");*/
    //printk("read end\n");
    return len;
}

static usize inode_write(OpContext* ctx,
                         Inode* inode,
                         u8* src,
                         usize offset,
                         usize count) {
    InodeEntry* entry = &inode->entry;
    if(entry->type == INODE_DEVICE) return console_write(inode, (char*)src, (isize)count);
    usize end = offset + count;
    ASSERT(offset <= entry->num_bytes);
    ASSERT(end <= INODE_MAX_BYTES);
    ASSERT(offset <= end);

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
    if(end > entry->num_bytes) {
	entry->num_bytes = end;
	inode_sync(ctx, inode, true);
    }
    return len;
}

static usize inode_lookup(Inode* inode, const char* name, usize* index) {
    InodeEntry* entry = &inode->entry;
    ASSERT(entry->type == INODE_DIRECTORY);

    //printk("inode lookup start\n");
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
	//printk("block_no_in_inode = %lld, block_no = %lld\n", block_no_in_inode, block_no);
        block = cache->acquire(block_no);
	//printk("cache acquired\n");
        for(offset_in_block = 0; offset_in_block < BLOCK_SIZE / sizeof(DirEntry); offset_in_block++) {
	    dir_ent = (DirEntry*)(block->data) + offset_in_block;
	    inode_no = dir_ent->inode_no;
	    //printk("inode_no = %lld\n", inode_no);
	    if(!inode_no) continue;
	    file_name = dir_ent->name;
	    //printk("file_name = \"%s\"\n", file_name);
	    if(strlen(file_name) == strlen(name) && !strncmp(file_name, name, strlen(name))) {
		file_found = true;
		break;
	    }
            if(index) (*index)++;
	}
	cache->release(block);
	if(file_found) break;
    }
    if(file_found) return inode_no;
    else {
	if(index) *index = _index;
        return 0;
    }
}

static usize inode_insert(OpContext* ctx,
                          Inode* inode,
                          const char* name,
                          usize inode_no) {
    InodeEntry* entry = &inode->entry;
    ASSERT(entry->type == INODE_DIRECTORY);

    usize index;
    if(inode_lookup(inode, name, &index)) return (usize)(-1);
    usize block_no_in_inode;
    usize block_no;
    Block* block;
    usize offset_in_block;
    DirEntry* dir_ent;
    bool modified;
    bool inserted = false;
    index = 0;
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
    if(modified) entry->num_bytes += BLOCK_SIZE;
    inode_sync(ctx, inode, true);
    return index;
}

static void inode_remove(OpContext* ctx, Inode* inode, usize index) {
    InodeEntry* entry = &inode->entry;
    ASSERT(entry->type == INODE_DIRECTORY);
    ASSERT(index < entry->num_bytes / sizeof(DirEntry));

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
    if(modified) entry->num_bytes -= BLOCK_SIZE;
    inode_sync(ctx, inode, true);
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

/**
    @brief read the next path element from `path` into `name`.
    
    @param[out] name next path element.

    @return const char* a pointer offseted in `path`, without leading `/`. If no
    name to remove, return NULL.

    @example 
    skipelem("a/bb/c", name) = "bb/c", setting name = "a",
    skipelem("///a//bb", name) = "bb", setting name = "a",
    skipelem("a", name) = "", setting name = "a",
    skipelem("", name) = skipelem("////", name) = NULL, not setting name.
 */
static const char* skipelem(const char* path, char* name) {
    const char* s;
    int len;

    while (*path == '/')
        path++;
    if (*path == 0)
        return 0;
    s = path;
    while (*path != '/' && *path != 0)
        path++;
    len = path - s;
    if (len >= FILE_NAME_MAX_LENGTH)
        memmove(name, s, FILE_NAME_MAX_LENGTH);
    else {
        memmove(name, s, len);
        name[len] = 0;
    }
    while (*path == '/')
        path++;
    return path;
}

/**
    @brief look up and return the inode for `path`.

    If `nameiparent`, return the inode for the parent and copy the final
    path element into `name`.
    
    @param path a relative or absolute path. If `path` is relative, it is
    relative to the current working directory of the process.

    @param[out] name the final path element if `nameiparent` is true.

    @return Inode* the inode for `path` (or its parent if `nameiparent` is true), 
    or NULL if such inode does not exist.

    @example
    namex("/a/b", false, name) = inode of b,
    namex("/a/b", true, name) = inode of a, setting name = "b",
    namex("/", true, name) = NULL (because "/" has no parent!)
 */
static Inode* namex(const char* path,
                    bool nameiparent,
                    char* name,
                    OpContext* ctx) {
    /* (Final) TODO BEGIN */
    Inode *ip, *next;
    usize next_no;
    
    //printk("namex(\"%s\", %d)\n", path, nameiparent);
    if (*path == '/') ip = inodes.root;
    else ip = inodes.share(thisproc()->cwd);
    
    //printk("start from inode no %lld\n", ip->inode_no);

    while ((path = skipelem(path, name))) {
        inodes.lock(ip);
        
	//printk("remaining path: \"%s\"\nname: \"%s\"\n\n", path, name);
        if (ip->entry.type != INODE_DIRECTORY) {
	    //printk("parent not a directory\n");
            inodes.unlock(ip);
            inodes.put(ctx, ip);
            return NULL;
        }
        if (nameiparent && *path == '\0') {
	    //printk("nameiparent end\n");
            inodes.unlock(ip);
            return ip;
        }
	if (!(next_no = inodes.lookup(ip, name, NULL))) {
	    //printk("file not found\n");
            inodes.unlock(ip);
            inodes.put(ctx, ip);
            return NULL;
        }
        
        inodes.unlock(ip);
        inodes.put(ctx, ip);
	next = inodes.get(next_no);
        ip = next;
    }
    
    if (nameiparent) {
        inodes.put(ctx, ip);
        return NULL;
    }
    //printk("file \"%s\" has inode no = %lld (proc %d)\n", name, ip->inode_no, thisproc()->pid);
    /* (Final) TODO END */
    return ip;
}

Inode* namei(const char* path, OpContext* ctx) {
    char name[FILE_NAME_MAX_LENGTH];
    return namex(path, false, name, ctx);
}

Inode* nameiparent(const char* path, char* name, OpContext* ctx) {
    return namex(path, true, name, ctx);
}

/**
    @brief get the stat information of `ip` into `st`.
    
    @note the caller must hold the lock of `ip`.
 */
void stati(Inode* ip, struct stat* st) {
    st->st_dev = 1;
    st->st_ino = ip->inode_no;
    st->st_nlink = ip->entry.num_links;
    st->st_size = ip->entry.num_bytes;
    switch (ip->entry.type) {
        case INODE_REGULAR:
            st->st_mode = S_IFREG;
            break;
        case INODE_DIRECTORY:
            st->st_mode = S_IFDIR;
            break;
        case INODE_DEVICE:
            st->st_mode = 0;
            break;
        default:
            PANIC();
    }
}
