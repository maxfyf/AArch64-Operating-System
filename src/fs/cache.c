#include <common/bitmap.h>
#include <common/string.h>
#include <fs/cache.h>
#include <kernel/mem.h>
#include <kernel/printk.h>
#include <kernel/proc.h>

/**
    @brief the private reference to the super block.

    @note we need these two variables because we allow the caller to
            specify the block device and super block to use.
            Correspondingly, you should NEVER use global instance of
            them, e.g. `get_super_block`, `block_device`

    @see init_bcache
 */
static const SuperBlock *sblock;

/**
    @brief the reference to the underlying block device.
 */
static const BlockDevice *device; 

/**
    @brief global lock for block cache.

    Use it to protect anything you need.

    e.g. the list of allocated blocks, etc.
 */
static SpinLock lock;
static SpinLock cache_lock;
static usize cached_block_num;
static SpinLock bitmap_lock;

/**
    @brief the list of all allocated in-memory block.

    We use a linked list to manage all allocated cached blocks.

    You can implement your own data structure if you like better performance.

    @see Block
 */
static ListNode head;

static LogHeader header; // in-memory copy of log header block.

/**
    @brief a struct to maintain other logging states.
    
    You may wonder where we store some states, e.g.
    
    * how many atomic operations are running?
    * are we checkpointing?
    * how to notify `end_op` that a checkpoint is done?

    Put them here!

    @see cache_begin_op, cache_end_op, cache_sync
 */
struct {
    /* your fields here */
    usize atom_op_cnt;
    usize commit_cnt;
    Semaphore sem;
} log;

static BitmapCell *bitmap;
static usize index;

// read the content from disk.
static INLINE void device_read(Block *block) {
    device->read(block->block_no, block->data);
}

// write the content back to disk.
static INLINE void device_write(Block *block) {
    device->write(block->block_no, block->data);
}

// read log header from disk.
static INLINE void read_header() {
    device->read(sblock->log_start, (u8 *)&header);
}

// write log header back to disk.
static INLINE void write_header() {
    device->write(sblock->log_start, (u8 *)&header);
}

// initialize a block struct.
static void init_block(Block *block) {
    block->block_no = 0;
    init_list_node(&block->node);
    block->acquired = false;
    block->pinned = false;

    init_sleeplock(&block->lock);
    block->valid = false;
    memset(block->data, 0, sizeof(block->data));
}

// see `cache.h`.
static usize get_num_cached_blocks() {
    // TODO
    return cached_block_num;
}

// see `cache.h`.
static Block *cache_acquire(usize block_no) {
    // TODO
    acquire_spinlock(&cache_lock);
    //printk("acquire block %d start\n", block_no);

    Block *block = NULL, *temp;
    usize mark;
    //printk("cache blocks: \n");
    if(head.next != NULL && head.prev != NULL) {
        _for_in_list(it, head.next) {
	    temp = container_of(it, Block, node);
	    //printk("block %d\n", temp->block_no);
            if(temp->block_no == block_no) {
	        block = temp;
	        break;
	    }
        }
    }
    //printk("\n");
    if(block == NULL) {
	//printk("block not found in cache\n");
	block = (Block*)kalloc(sizeof(Block));
	//printk("cache block allocated\n");
	block->timestamp = cached_block_num;
	cached_block_num++;
        init_block(block);
	block->block_no = block_no;
	//printk("cache block info ok\n");
	if (cached_block_num > 1) _insert_into_list(head.next, &(block->node));
	else init_list_node(&(block->node));
	head = block->node;
	//printk("insert into list ok\n");
	device_read(block);
	//printk("read data ok\n");
	block->valid = true;

	if(cached_block_num >= EVICTION_THRESHOLD) {
	    //printk("evict start\n");
	    Block* evicted_block = NULL;
	    mark = cached_block_num - 1;
	    _for_in_list(it, head.next) {
		temp = container_of(it, Block, node);
		if(temp->pinned == false && temp->timestamp < mark) mark = temp->timestamp;
            }
	    _for_in_list(it, head.next) {
		temp = container_of(it, Block, node);
		if(temp->timestamp > mark) temp->timestamp--;
		else if(temp->timestamp == mark) evicted_block = temp;
	    }
	    //printk("evict block no %d\n", evicted_block->block_no);
	    ListNode *next_node = evicted_block->node.next;
	    _detach_from_list(&(evicted_block->node));
	    evicted_block->node.next = evicted_block->node.prev = NULL;
	    head = *next_node;
            if(!evicted_block->acquired) kfree(evicted_block);
	    cached_block_num--;
	    //printk("evict ok\n");
	}
    } else {
	//printk("block found in cache\n");
	mark = block->timestamp;
	//printk("have mark = %lld\n", block->timestamp);
	_for_in_list(it, head.next) {
	    //printk("iterating\n");
	    temp = container_of(it, Block, node);
	    if(temp->timestamp > mark) temp->timestamp--;
	}
	//printk("update timestamps ok\n");
	block->timestamp = cached_block_num - 1;
	//printk("update its own timestamp ok\n");
    }
    //printk("wait_sem start\n");
    wait_sem(&(block->lock));
    //printk("wait_sem ok\n");
    block->acquired = true;
    //printk("acquire block %d ok\n", block_no);

    release_spinlock(&cache_lock);
    return block;
}

// see `cache.h`.
static void cache_release(Block *block) {
    // TODO
    acquire_spinlock(&cache_lock);

    //printk("release block %d start\n", block->block_no);
    block->acquired = false;
    if(block->node.next == NULL && block->node.prev == NULL) kfree(block);
    post_sem(&(block->lock));
    //printk("release block %d ok\n", block->block_no);

    release_spinlock(&cache_lock);
}

// see `cache.h`.
void init_bcache(const SuperBlock *_sblock, const BlockDevice *_device) {
    sblock = _sblock;
    device = _device;

    // TODO
    init_spinlock(&cache_lock);
    cached_block_num = 0;

    init_spinlock(&lock);
    acquire_spinlock(&lock);
    log.atom_op_cnt = 0;
    log.commit_cnt = 0;
    init_sem(&(log.sem), 0);
    Block* log_header_block = cache_acquire(sblock->log_start);
    LogHeader* header_ptr = (LogHeader*)(log_header_block->data);
    header = *header_ptr;
    if(header.num_blocks != 0) {
        for(usize i = 0; i < header.num_blocks; i++) {
	    Block* block = cache_acquire(sblock->log_start + 1 + i);
            block->block_no = header.block_no[i];
	    device_write(block);
	    block->block_no = sblock->log_start + 1 + i;
	    memset(&(block->data), 0, BLOCK_SIZE);
            cache_release(block);
	}
	memset(&header, 0, sizeof(LogHeader));
	memset(header_ptr, 0, sizeof(LogHeader));
	device_write(log_header_block);
    }
    cache_release(log_header_block);
    release_spinlock(&lock);

    init_spinlock(&bitmap_lock);
    acquire_spinlock(&bitmap_lock);
    Block* bitmap_block = cache_acquire(sblock->bitmap_start);
    Bitmap(bitmap_array, sblock->num_data_blocks);
    bitmap = bitmap_array;
    memcpy(bitmap, bitmap_block->data, BITMAP_TO_NUM_CELLS(sblock->num_data_blocks));
    index = sblock->num_data_blocks - 1;
    cache_release(bitmap_block);
    release_spinlock(&bitmap_lock);
}

// see `cache.h`.
static void cache_begin_op(OpContext *ctx) {
    // TODO
    acquire_spinlock(&lock);

    if(ctx == NULL) PANIC();
    while(log.atom_op_cnt == LOG_MAX_SIZE / OP_MAX_NUM_BLOCKS) {
	release_spinlock(&lock);
	wait_sem(&(log.sem));
	acquire_spinlock(&lock);
    }
    log.atom_op_cnt++;
    ctx->rm = OP_MAX_NUM_BLOCKS;

    release_spinlock(&lock);
}

// see `cache.h`.
static void cache_sync(OpContext *ctx, Block *block) {
    // TODO
    if(ctx == NULL) {
	device_write(block);
	block->pinned = false;
	return;
    }
    
    if(ctx->rm == 0) PANIC();
    ctx->rm--;

    if(block->pinned == false) {
	block->pinned = true;
	header.block_no[header.num_blocks] = block->block_no;
	block->block_no = sblock->log_start + 1 + header.num_blocks;
	device_write(block);
	block->block_no = header.block_no[header.num_blocks];
	header.num_blocks++;
    } else {
        usize mark = header.num_blocks;
	for(usize i = 0; i < header.num_blocks; i++) {
	    if(header.block_no[i] == block->block_no) {
		mark = i;
		break;
	    }
	}
	if(mark == header.num_blocks) PANIC();
        block->block_no = sblock->log_start + 1 + mark;
	device_write(block);
	block->block_no = header.block_no[mark];
    }
}

// see `cache.h`.
static void cache_end_op(OpContext *ctx) {
    // TODO
    acquire_spinlock(&lock);

    log.commit_cnt++;
    if(log.commit_cnt == LOG_MAX_SIZE / OP_MAX_NUM_BLOCKS) {
        Block* log_header_block = cache_acquire(sblock->log_start);
        LogHeader* header_ptr = (LogHeader*)(log_header_block->data);
        *header_ptr = header;
	device_write(log_header_block);
        for(usize i = 0; i < header.num_blocks; i++) {
            Block* block = cache_acquire(sblock->log_start + 1 + i);
            block->block_no = header.block_no[i];
            device_write(block);
	    block->block_no = sblock->log_start + 1 + i;
	    memset(&(block->data), 0, BLOCK_SIZE);
            cache_release(block);
        }
	for(usize i = 0; i < header.num_blocks; i++) {
	    Block* block = cache_acquire(header.block_no[i]);
	    block->pinned = false;
	    cache_release(block);
	}
        memset(&header, 0, sizeof(LogHeader));
        memset(header_ptr, 0, sizeof(LogHeader));
        device_write(log_header_block);
	log.atom_op_cnt = 0;
	log.commit_cnt = 0;
        post_all_sem(&(log.sem));
    }

    release_spinlock(&lock);
}

// see `cache.h`.
static usize cache_alloc(OpContext *ctx) {
    // TODO
    acquire_spinlock(&bitmap_lock);

    usize flag = index;
    index = (index == sblock->num_data_blocks - 1) ? 0 : (index + 1);
    while(index != flag) {
        if(!bitmap_get(bitmap, index)) break;
        index = (index == sblock->num_data_blocks - 1) ? 0 : (index + 1);
    }
    if(index == flag) PANIC();
    bitmap_set(bitmap, index);
    usize data_block_no = index + sblock->num_data_blocks;
    
    Block* bitmap_block = cache_acquire(sblock->bitmap_start);
    memcpy(bitmap_block->data, bitmap, BITMAP_TO_NUM_CELLS(sblock->num_data_blocks));
    cache_sync(ctx, bitmap_block);
    cache_release(bitmap_block);
    Block* block = cache_acquire(data_block_no);
    memset(block->data, 0, BLOCK_SIZE);
    cache_sync(ctx, block);
    cache_release(block);

    release_spinlock(&bitmap_lock);
    return data_block_no;
}

// see `cache.h`.
static void cache_free(OpContext *ctx, usize block_no) {
    // TODO
    acquire_spinlock(&bitmap_lock);

    usize index = block_no - sblock->num_data_blocks;
    bitmap_clear(bitmap, index);

    Block* bitmap_block = cache_acquire(sblock->bitmap_start);
    memcpy(bitmap_block->data, bitmap, BITMAP_TO_NUM_CELLS(sblock->num_data_blocks));
    cache_sync(ctx, bitmap_block);
    cache_release(bitmap_block);

    release_spinlock(&bitmap_lock);
}

BlockCache bcache = {
    .get_num_cached_blocks = get_num_cached_blocks,
    .acquire = cache_acquire,
    .release = cache_release,
    .begin_op = cache_begin_op,
    .sync = cache_sync,
    .end_op = cache_end_op,
    .alloc = cache_alloc,
    .free = cache_free,
};
