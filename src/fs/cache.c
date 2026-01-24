#include <common/bitmap.h>
#include <common/string.h>
#include <fs/cache.h>
#include <fs/fs.h>
#include <kernel/mem.h>
#include <kernel/printk.h>
#include <kernel/proc.h>
#include <kernel/sched.h>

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

static usize cached_block_num;
static usize data_start;

/**
    @brief the list of all allocated in-memory block.

    We use a linked list to manage all allocated cached blocks.

    You can implement your own data structure if you like better performance.

    @see Block
 */
static ListNode head;

static LogHeader header; // in-memory copy of log header block.
static Block* log_header_block;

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
    usize atom_op_cnt;
    usize commit_cnt;
    usize rm;
    bool checkpointing;
    Semaphore sem;
} log;

static usize data_block_bitmap_num;

// read the content from disk.
static INLINE void device_read(Block *block) {
    //printk("------ CPU %lld is reading block %d\n",cpuid(), (u32)block->block_no); 
    device->read(block->block_no + lba_sector, block->data);
    /*printk("data in block no %lld:\n", block->block_no);
    for(usize i = 0; i < BLOCK_SIZE; i += 16) {
        printk("0x%llx:    ", i);
        for(usize j = 0; j < 16; j++) printk("%x ", block->data[i + j]);
        printk("\n");
    }
    printk("\n==========================================\n");*/

    //printk("======done\n");
}

// write the content back to disk.
static INLINE void device_write(Block *block) {
    //printk("------ CPU %lld is writing block %d\n",cpuid(), (u32)block->block_no); 
    //printk("block addr = 0x%llx, src addr from 0x%llx to 0x%llx\n", (u64)block, (u64)(block->data), (u64)(block->data) + BLOCK_SIZE - 1);
    device->write(block->block_no + lba_sector, block->data);
    //printk("======done\n");
}

// read log header from disk.
static INLINE void read_header() {
    device->read(sblock->log_start + lba_sector, (u8 *)&header);
}

// write log header back to disk.
static INLINE void write_header() {
    device->write(sblock->log_start + lba_sector, (u8 *)&header);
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
    return cached_block_num;
}

// see `cache.h`.
static Block *cache_acquire(usize block_no) {
    /*
    Block *block = (Block*)kalloc(sizeof(Block));
    init_block(block);
    block->block_no = block_no;
    init_list_node(&(block->node));
    block->acquired = true;
    printk("---- read block %d ----\n", (u32)block_no);
    device_read(block);
    printk("---- read done\n");
    block->valid = true;
    head = block->node;
    return block;
    */
    if(block_no == sblock->log_start) {
	log_header_block->acquired = true;
	return log_header_block;
    }

    Block *block = NULL, *temp;
    usize mark;
    acquire_spinlock(&lock);
    if(head.next != NULL && head.prev != NULL) {
	_for_in_list(it, head.next) {
	    temp = container_of(it, Block, node);
            if(temp->block_no == block_no) {
	        block = temp;
	        break;
	    }
        }
    }
    if(block == NULL) {
	if(cached_block_num >= EVICTION_THRESHOLD) {
	    //printk("---- free cached block ----\n");
            Block* evicted_block = NULL;
            mark = sblock->num_data_blocks;
            _for_in_list(it, head.next) {
                temp = container_of(it, Block, node);
                if(temp->pinned == false && temp->acquired == false && temp->timestamp < mark) mark = temp->timestamp;
            }
	    if(mark != sblock->num_data_blocks) {
                _for_in_list(it, head.next) {
                    temp = container_of(it, Block, node);
                    if(temp->timestamp > mark) temp->timestamp--;
                    else if(temp->timestamp == mark) evicted_block = temp;
                }
		ASSERT(evicted_block);
	        ListNode *next_node = evicted_block->node.next;
                _detach_from_list(&(evicted_block->node));
                head = *next_node;
		evicted_block->node.next = evicted_block->node.prev = NULL;
                evicted_block->node.next = evicted_block->node.prev = NULL;
                kfree(evicted_block);
                cached_block_num--;
            }
        }

	block = (Block*)kalloc(sizeof(Block));
	//printk("=========== cached_block_num = %lld, block_no = %lld, block = %llx\n", cached_block_num, block_no, (u64)block);
	block->timestamp = cached_block_num;
	cached_block_num++;
        init_block(block);
	block->block_no = block_no;
	if (cached_block_num > 1) _insert_into_list(head.next, &(block->node));
	else init_list_node(&(block->node));
	head = block->node;
	block->acquired = true;
	release_spinlock(&lock);
	device_read(block);
	block->valid = true;
    } else {
	mark = block->timestamp;
	_for_in_list(it, head.next) {
	    temp = container_of(it, Block, node);
	    if(temp->timestamp > mark) temp->timestamp--;
	}
	block->timestamp = cached_block_num - 1;
        while(block->acquired) {
	    release_spinlock(&lock);
	    wait_sem(&(block->lock));
	    acquire_spinlock(&lock);
	}
        block->acquired = true;
	release_spinlock(&lock);
    }
    return block;
}

// see `cache.h`.
static void cache_release(Block *block) {
    if(block == log_header_block) {
	log_header_block->acquired = false;
	return;
    }

    block->acquired = false;
    post_sem(&(block->lock));
}

// see `cache.h`.
void init_bcache(const SuperBlock *_sblock, const BlockDevice *_device) {
    sblock = _sblock;
    device = _device;

    cached_block_num = 0;

    init_spinlock(&lock);
    log.atom_op_cnt = 0;
    log.commit_cnt = 0;
    log.rm = LOG_MAX_SIZE - 1;
    log.checkpointing = false;
    init_sem(&(log.sem), 0);
    log_header_block = (Block*)kalloc(sizeof(Block));
    //printk("=========== log header block = %llx\n", (u64)log_header_block);

    init_block(log_header_block);
    log_header_block->block_no = sblock->log_start;
    device_read(log_header_block);
    log_header_block->valid = true;
    LogHeader* header_ptr = (LogHeader*)(log_header_block->data);
    header = *header_ptr;
    if(header.num_blocks != 0) {
	//printk("======= header.num_blocks != 0\n");
	log.checkpointing = true;
	Block *block, *log_block;
        for(usize i = 0; i < header.num_blocks; i++) {
	    log_block = cache_acquire(sblock->log_start + 1 + i);
            block = cache_acquire(header.block_no[i]);
	    memcpy(block->data, log_block->data, BLOCK_SIZE);
	    device_write(block);
            cache_release(block);
	    cache_release(log_block);
	}
	memset(&header, 0, sizeof(LogHeader));
	memset(header_ptr, 0, sizeof(LogHeader));
	device_write(log_header_block);
	log.checkpointing = false;
    }

    data_block_bitmap_num = (sblock->num_data_blocks + BIT_PER_BLOCK - 1) / BIT_PER_BLOCK;
    data_start = sblock->bitmap_start + data_block_bitmap_num;
}

// see `cache.h`.
static void cache_begin_op(OpContext *ctx) {
    ASSERT(ctx);
    acquire_spinlock(&lock);
    while(log.checkpointing || log.rm < OP_MAX_NUM_BLOCKS) {
	release_spinlock(&lock);
	//printk("************wait sem in begin op\n");
	wait_sem(&(log.sem));
	acquire_spinlock(&lock);
    }

    log.atom_op_cnt++;
    ctx->rm = OP_MAX_NUM_BLOCKS;
    ctx->new_block_cnt = 0;
    memset(ctx->block_no, 0, OP_MAX_NUM_BLOCKS * sizeof(usize));
    log.rm -= OP_MAX_NUM_BLOCKS;

    release_spinlock(&lock);
}

// see `cache.h`.
static void cache_sync(OpContext *ctx, Block *block) {
    if(ctx == NULL) {
	device_write(block);
	block->pinned = false;
	return;
    }

    bool recorded = false;
    for(usize i = 0; i < OP_MAX_NUM_BLOCKS - ctx->rm; i++) {
	if(ctx->block_no[i] == block->block_no) {
	    recorded = true;
	    break;
	}
    }
    if(!recorded) {
	ASSERT(ctx->rm);
	ctx->block_no[OP_MAX_NUM_BLOCKS - ctx->rm] = block->block_no;
	ctx->rm--;
    }
    acquire_spinlock(&lock);
    usize mark = header.num_blocks;
    for(usize i = 0; i < header.num_blocks; i++) {
        if(header.block_no[i] == block->block_no) {
            mark = i;
            break;
        }
    }
    if(mark == header.num_blocks) {
	block->pinned = true;
	header.block_no[header.num_blocks] = block->block_no;
	header.num_blocks++;
	ctx->new_block_cnt++;
    }
    release_spinlock(&lock);
}

// see `cache.h`.
static void cache_end_op(OpContext *ctx) {
    ASSERT(ctx);

    //printk("end op\n");
    Block *block, *log_block;
    usize mark = 0;
    for(usize i = 0; i < OP_MAX_NUM_BLOCKS - ctx->rm; i++) {
	block = cache_acquire(ctx->block_no[i]);
	acquire_spinlock(&lock);
	for(usize j = 0; j < header.num_blocks; j++) {
	    if(header.block_no[j] == ctx->block_no[i]) {
		mark = j;
		break;
	    }
	}
	release_spinlock(&lock);
	log_block = cache_acquire(sblock->log_start + 1 + mark);
	memcpy(log_block->data, block->data, BLOCK_SIZE);
	device_write(log_block);
	cache_release(block);
	cache_release(log_block);
    }
    //printk("writing into log blocks ok\n");
    acquire_spinlock(&lock);
    log.rm += OP_MAX_NUM_BLOCKS - ctx->new_block_cnt;
    log.commit_cnt++;
    release_spinlock(&lock);
    //printk("update log ok\n");
    
    if(log.commit_cnt == log.atom_op_cnt) {
	//printk("checkpoint start\n");
	acquire_spinlock(&lock);
	log.checkpointing = true;
	memcpy(log_header_block->data, &header, sizeof(LogHeader));
	release_spinlock(&lock);
	//printk("device write start\n");
	device_write(log_header_block);
        //printk("device write ok\n");
	for(usize i = 0; i < header.num_blocks; i++) {
            log_block = cache_acquire(sblock->log_start + 1 + i);
	    block = cache_acquire(header.block_no[i]);
            memcpy(block->data, log_block->data, BLOCK_SIZE);
	    device_write(block);
            cache_release(log_block);
	    cache_release(block);
        }
	for(usize i = 0; i < header.num_blocks; i++) {
            Block* block = cache_acquire(header.block_no[i]);
            block->pinned = false;
            cache_release(block);
        }
        memset(&header, 0, sizeof(LogHeader));
	device_write(log_header_block);
	acquire_spinlock(&lock);
	log.atom_op_cnt = 0;
	log.commit_cnt = 0;
	post_all_sem(&(log.sem));
	log.rm = LOG_MAX_SIZE - 1;
	log.checkpointing = false;
        release_spinlock(&lock);
	//printk("checkpoint ok\n");
    }
}

// see `cache.h`.
static usize cache_alloc(OpContext *ctx) {
    ASSERT(ctx);
    BitmapCell* bitmap = NULL;
    Block* bitmap_block = NULL;
    usize bitmap_no, offset = 0;
    usize index;
    for(index = 0; index < sblock->num_data_blocks; index++) {
	bitmap_no = (data_start + index) / BIT_PER_BLOCK;
	offset = (data_start + index) % BIT_PER_BLOCK;
	bitmap_block = cache_acquire(sblock->bitmap_start + bitmap_no);
	bitmap = (BitmapCell*)(bitmap_block->data);
        if(!bitmap_get(bitmap, offset)) break;
	cache_release(bitmap_block);
    }
    if(index == sblock->num_data_blocks) PANIC();
    usize data_block_no = data_start + index;
    
    bitmap_set(bitmap, offset);
    cache_sync(ctx, bitmap_block);
    cache_release(bitmap_block);

    Block* block = cache_acquire(data_block_no);
    memset(block->data, 0, BLOCK_SIZE);
    block->valid = true;
    cache_sync(ctx, block);
    cache_release(block);
    return data_block_no;
}

// see `cache.h`.
static void cache_free(OpContext *ctx, usize block_no) {
    ASSERT(ctx);
    BitmapCell* bitmap;
    Block* bitmap_block;
    usize bitmap_no, offset;
    bitmap_no = block_no / BIT_PER_BLOCK;
    offset = block_no % BIT_PER_BLOCK;
    bitmap_block = cache_acquire(sblock->bitmap_start + bitmap_no);
    bitmap = (BitmapCell*)(bitmap_block->data);
    
    bitmap_clear(bitmap, offset);
    cache_sync(ctx, bitmap_block);
    cache_release(bitmap_block);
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
