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
    /* your fields here */
    usize atom_op_cnt;
    usize commit_cnt;
    usize rm;
    bool checkpointing;
    Semaphore sem;
} log;

static usize data_block_bitmap_num;

// read the content from disk.
static INLINE void device_read(Block *block) {
    //printk("read block %d\n", block->block_no);
    device->read(block->block_no, block->data);
}

// write the content back to disk.
static INLINE void device_write(Block *block) {
    //printk("write block %d\n", block->block_no);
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
    //printk("init block: change pinned state of block no %d into false\n", block->block_no);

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
    //printk("acquire block %d start\n", block_no);

    if(block_no == sblock->log_start) {
	log_header_block->acquired = true;
	return log_header_block;
    }

    Block *block = NULL, *temp;
    usize mark;
    acquire_spinlock(&lock);
    //printk("cache blocks: \n");
    //printk("next block no = %d, this block no = %d, prev block no = %d\n", container_of(head.next, Block, node)->block_no, container_of(head.next->prev, Block, node)->block_no, container_of(head.prev, Block, node)->block_no);
    if(head.next != NULL && head.prev != NULL) {
	_for_in_list(it, head.next) {
	    temp = container_of(it, Block, node);
	    //printk("%d ", temp->block_no);
            if(temp->block_no == block_no) {
	        block = temp;
	        break;
	    }
        }
    }
    //release_spinlock(&lock);
    //printk("\n\n");
    if(block == NULL) {
	//printk("block %d not found in cache\n", block_no);
	if(cached_block_num >= EVICTION_THRESHOLD) {
            Block* evicted_block = NULL;
            mark = sblock->num_data_blocks;
	    //acquire_spinlock(&lock);
            _for_in_list(it, head.next) {
                temp = container_of(it, Block, node);
                if(temp->pinned == false && temp->acquired == false && temp->timestamp < mark) mark = temp->timestamp;
            }
	    if(mark != sblock->num_data_blocks) {
		//printk("evict start\n");
                _for_in_list(it, head.next) {
                    temp = container_of(it, Block, node);
                    if(temp->timestamp > mark) temp->timestamp--;
                    else if(temp->timestamp == mark) evicted_block = temp;
                }
                //printk("evict block no %d\n", evicted_block->block_no);
		//ASSERT(evicted_block->acquired == false);
	        ListNode *next_node = evicted_block->node.next;
                _detach_from_list(&(evicted_block->node));
                head = *next_node;
		evicted_block->node.next = evicted_block->node.prev = NULL;
                evicted_block->node.next = evicted_block->node.prev = NULL;
	        //release_spinlock(&lock);
                kfree(evicted_block);
                cached_block_num--;
                //printk("evict ok\n");
            } //else release_spinlock(&lock);
        }

	block = (Block*)kalloc(sizeof(Block));
        //printk("cache block %d allocated\n", block_no);
	block->timestamp = cached_block_num;
	cached_block_num++;
        init_block(block);
	block->block_no = block_no;
	//printk("cache block info ok\n");
	//acquire_spinlock(&lock);
	//printk("insert into list start\n");
	if (cached_block_num > 1) _insert_into_list(head.next, &(block->node));
	else init_list_node(&(block->node));
	head = block->node;
	//release_spinlock(&lock);
	//printk("insert into list ok\n");
	device_read(block);
	//printk("read data ok\n");
	block->valid = true;
    } else {
	//printk("block %d found in cache\n");
	mark = block->timestamp;
	//printk("have mark = %lld\n", block->timestamp);
	//acquire_spinlock(&lock);
	_for_in_list(it, head.next) {
	    //printk("iterating\n");
	    temp = container_of(it, Block, node);
	    if(temp->timestamp > mark) temp->timestamp--;
	}
	//release_spinlock(&lock);
	//printk("update timestamps ok\n");
	block->timestamp = cached_block_num - 1;
	//printk("update its own timestamp ok\n");
    }
    //printk("wait_sem for block %d start, block_no = %d, addr = %llx\n", block_no, block->block_no, (u64)block);
    while(block->acquired) {
	release_spinlock(&lock);
	wait_sem(&(block->lock));
	acquire_spinlock(&lock);
    }
    //printk("wait_sem ok for block %d, block_no = %d, addr = %llx\n", block_no, block->block_no, (u64)block);
    //ASSERT(block->block_no == block_no);
    block->acquired = true;
    release_spinlock(&lock);
    //printk("acquire block %d ok\n", block_no);
    return block;
}

// see `cache.h`.
static void cache_release(Block *block) {
    // TODO
    if(block == log_header_block) {
	//printk("block is log_header_block\n");
	log_header_block->acquired = false;
	return;
    }

    //printk("release block %d start\n", block->block_no);
    block->acquired = false;
    //printk("about to post sem\n");
    post_sem(&(block->lock));
    //printk("release block %d ok\n", block->block_no);
}

// see `cache.h`.
void init_bcache(const SuperBlock *_sblock, const BlockDevice *_device) {
    sblock = _sblock;
    device = _device;

    //printk("sblock and device set\n");
    // TODO
    cached_block_num = 0;
    //printk("cache set\n");

    init_spinlock(&lock);
    acquire_spinlock(&lock);
    log.atom_op_cnt = 0;
    log.commit_cnt = 0;
    log.rm = LOG_MAX_SIZE - 1;
    log.checkpointing = false;
    init_sem(&(log.sem), 0);
    log_header_block = (Block*)kalloc(sizeof(Block));
    init_block(log_header_block);
    log_header_block->block_no = sblock->log_start;
    device_read(log_header_block);
    log_header_block->valid = true;
    LogHeader* header_ptr = (LogHeader*)(log_header_block->data);
    header = *header_ptr;
    //printk("header.num_blocks = %d\n", header.num_blocks);
    if(header.num_blocks != 0) {
	log.checkpointing = true;
	Block *block, *log_block;
        for(usize i = 0; i < header.num_blocks; i++) {
	    release_spinlock(&lock);
	    //printk("replay log block %d into block %d\n", sblock->log_start + 1 + i, header.block_no[i]);
	    log_block = cache_acquire(sblock->log_start + 1 + i);
	    //printk("log block acquired\n");
            block = cache_acquire(header.block_no[i]);
	    Block* temp;
	    //printk("block acquired\n");
	    acquire_spinlock(&lock);
	    memcpy(block->data, log_block->data, BLOCK_SIZE);
	    //printk("about to write\n");
	    device_write(block);
	    //printk("write ok\n");
            cache_release(block);
	    cache_release(log_block);
	    //printk("blocks released\n");
	}
	//printk("all log blocks written\n");
	memset(&header, 0, sizeof(LogHeader));
	memset(header_ptr, 0, sizeof(LogHeader));
	device_write(log_header_block);
	log.checkpointing = false;
	//printk("replay ok\n");
    }
    release_spinlock(&lock);
    //printk("data recovered\n");

    data_block_bitmap_num = (sblock->num_data_blocks + BIT_PER_BLOCK - 1) / BIT_PER_BLOCK;
    data_start = sblock->bitmap_start + data_block_bitmap_num;
    //printk("bitmap set\n");
}

//static usize label = 0;

// see `cache.h`.
static void cache_begin_op(OpContext *ctx) {
    // TODO
    ASSERT(ctx);
    acquire_spinlock(&lock);
    while(log.checkpointing || log.rm < OP_MAX_NUM_BLOCKS) {
	release_spinlock(&lock);
	wait_sem(&(log.sem));
	acquire_spinlock(&lock);
    }

    log.atom_op_cnt++;
    ctx->rm = OP_MAX_NUM_BLOCKS;
    ctx->new_block_cnt = 0;
    memset(ctx->block_no, 0, OP_MAX_NUM_BLOCKS * sizeof(usize));
    log.rm -= OP_MAX_NUM_BLOCKS;

    release_spinlock(&lock);
    //printk("begin op lock released\n");
}

// see `cache.h`.
static void cache_sync(OpContext *ctx, Block *block) {
    // TODO
    if(ctx == NULL) {
	device_write(block);
	block->pinned = false;
	//printk("sync with null ctx: change pinned state of block no %d into false\n", block->block_no);
	return;
    }

    acquire_spinlock(&lock);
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
    usize mark = header.num_blocks;
    for(usize i = 0; i < header.num_blocks; i++) {
        if(header.block_no[i] == block->block_no) {
            mark = i;
            break;
        }
    }
    if(mark == header.num_blocks) {
	//printk("label %d: lock acquired\n", label);
	block->pinned = true;
	header.block_no[header.num_blocks] = block->block_no;
	//printk("label %d: map data block no %d to log block no %d; pinned state = %d\n", label, block->block_no, header.num_blocks, block->pinned);
	header.num_blocks++;
	/*printk("header.num_blocks = %d\n", header.num_blocks);
        for(usize i = 0; i < header.num_blocks; i++) {
            printk("%d ", header.block_no[i]);
        }
        printk("\n");*/
	ctx->new_block_cnt++;
	//printk("label %d: lock released\n", label);
	//label++;
    } else if(block->pinned == false) { /*printk("block no %d with wrong pinned state\n", block->block_no);*/ PANIC(); }
    release_spinlock(&lock);
}

// see `cache.h`.
static void cache_end_op(OpContext *ctx) {
    // TODO
    ASSERT(ctx);
    acquire_spinlock(&lock);
    //printk("end op lock acquired\n");

    //printk("end op start\n");
    Block *block, *log_block;
    //printk("dirty block num: %d\n", header.num_blocks);
    usize mark;
    for(usize i = 0; i < OP_MAX_NUM_BLOCKS - ctx->rm; i++) {
	//printk("deal with data block no %d\n", ctx->block_no[i]);
	release_spinlock(&lock);
	block = cache_acquire(ctx->block_no[i]);
	acquire_spinlock(&lock);
	for(usize j = 0; j < header.num_blocks; j++) {
	    if(header.block_no[j] == ctx->block_no[i]) {
		mark = j;
		break;
	    }
	}
	//printk("match with log block no %d, where offset in log is %d\n", sblock->log_start + 1 + mark, mark);
	release_spinlock(&lock);
	log_block = cache_acquire(sblock->log_start + 1 + mark);
	acquire_spinlock(&lock);
	memcpy(log_block->data, block->data, BLOCK_SIZE);
	//printk("write data block no %d into dirty log block no %d\n", header.block_no[mark], log_block->block_no);
	device_write(log_block);
	//printk("write ok\n");
	cache_release(block);
	cache_release(log_block);
    }
    log.rm += OP_MAX_NUM_BLOCKS - ctx->new_block_cnt;
    log.commit_cnt++;
    //printk("released block num: %d\n", OP_MAX_NUM_BLOCKS - ctx->new_block_cnt);
    //printk("start op num = %d, end op num = %d\n", log.atom_op_cnt, log.commit_cnt);
    //printk("log block num = %d, with %d empty\n", LOG_MAX_SIZE - 1, log.rm);
    /*printk("header.num_blocks = %d\n", header.num_blocks);
    for(usize i = 0; i < header.num_blocks; i++) {
	printk("%d ", header.block_no[i]);
    }
    printk("\n\n");*/
    
    //printk("atom op cnt = %d, commit cnt = %d\n", log.atom_op_cnt, log.commit_cnt);
    if(log.commit_cnt == log.atom_op_cnt) {
	//printk("checkpoint start\n");
	log.checkpointing = true;
        LogHeader* header_ptr = (LogHeader*)(log_header_block->data);
        *header_ptr = header;
	device_write(log_header_block);
	//printk("log header block no is %d\n", log_header_block->block_no);
        for(usize i = 0; i < header.num_blocks; i++) {
	    release_spinlock(&lock);
            log_block = cache_acquire(sblock->log_start + 1 + i);
	    block = cache_acquire(header.block_no[i]);
	    acquire_spinlock(&lock);
            memcpy(block->data, log_block->data, BLOCK_SIZE);
	    device_write(block);
	    //printk("copy log block no %d into data block no %d\n", sblock->log_start + 1 + i, block->block_no);
            cache_release(log_block);
	    cache_release(block);
        }
        memset(&header, 0, sizeof(LogHeader));
        memset(header_ptr, 0, sizeof(LogHeader));
        device_write(log_header_block);
	usize sem_cnt = log.atom_op_cnt;
	log.atom_op_cnt = 0;
	log.commit_cnt = 0;
	post_all_sem(&(log.sem));
	log.rm = LOG_MAX_SIZE - 1;
	log.checkpointing = false;
	//printk("checkpoint ok\n");
        release_spinlock(&lock);
        //printk("end op lock released\n");
	
	for(usize i = 0; i < header.num_blocks; i++) {
            Block* block = cache_acquire(header.block_no[i]);
            block->pinned = false;
	    printk("end op: change pinned state of block no %d into false\n", block->block_no);
            cache_release(block);
        }

    } else release_spinlock(&lock);
    //printk("end op ok\n");
}

// see `cache.h`.
static usize cache_alloc(OpContext *ctx) {
    // TODO
    ASSERT(ctx);
    //printk("BIT_PER_BLOCK = %d, data block num = %d\n", BIT_PER_BLOCK, sblock->num_data_blocks);
    BitmapCell* bitmap;
    Block* bitmap_block;
    usize bitmap_no, offset;
    usize index;
    for(index = 0; index < sblock->num_data_blocks; index++) {
	//printk("get index %d\n", index);
	bitmap_no = (data_start + index) / BIT_PER_BLOCK;
	offset = (data_start + index) % BIT_PER_BLOCK;
	//printk("bitmap_no = %d, offset = %d\n", bitmap_no, offset);
	bitmap_block = cache_acquire(sblock->bitmap_start + bitmap_no);
	bitmap = (BitmapCell*)(bitmap_block->data);
        if(!bitmap_get(bitmap, offset)) break;
	cache_release(bitmap_block);
	//printk("next index = %d\n", index);
    }
    if(index == sblock->num_data_blocks) PANIC();
    usize data_block_no = data_start + index;
    
    bitmap_set(bitmap, offset);
    //printk("alloc bit %d in block %d with offset %d\n", index, bitmap_no, offset);
    cache_sync(ctx, bitmap_block);
    cache_release(bitmap_block);

    /*bitmap_block = cache_acquire(sblock->bitmap_start + bitmap_no);
    bitmap = (BitmapCell*)(bitmap_block->data);
    ASSERT(bitmap_get(bitmap, offset));
    cache_release(bitmap_block);*/

    Block* block = cache_acquire(data_block_no);
    memset(block->data, 0, BLOCK_SIZE);
    block->valid = true;
    cache_sync(ctx, block);
    cache_release(block);
    return data_block_no;
}

// see `cache.h`.
static void cache_free(OpContext *ctx, usize block_no) {
    // TODO
    ASSERT(ctx);
    BitmapCell* bitmap;
    Block* bitmap_block;
    usize bitmap_no, offset;
    bitmap_no = block_no / BIT_PER_BLOCK;
    offset = block_no % BIT_PER_BLOCK;
    bitmap_block = cache_acquire(sblock->bitmap_start + bitmap_no);
    bitmap = (BitmapCell*)(bitmap_block->data);
    
    bitmap_clear(bitmap, offset);
    //printk("free bit %d in block %d with offset %d\n", index, bitmap_no, offset);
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
