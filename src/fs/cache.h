#pragma once
#include <common/list.h>
#include <common/sem.h>
#include <fs/block_device.h>
#include <fs/defines.h>

#define OP_MAX_NUM_BLOCKS 10

#define EVICTION_THRESHOLD 20

typedef struct {
    usize block_no;
    ListNode node;
    bool acquired;
    bool pinned;
    usize timestamp;
    SleepLock lock;
    bool valid;
    u8 data[BLOCK_SIZE];
} Block;

typedef struct {
    usize rm;
    usize ts;

    usize block_no[OP_MAX_NUM_BLOCKS];
    usize new_block_cnt;
} OpContext;


typedef struct {
    usize (*get_num_cached_blocks)();
    Block *(*acquire)(usize block_no);
    void (*release)(Block *block);
    void (*begin_op)(OpContext *ctx);
    void (*sync)(OpContext *ctx, Block *block);
    void (*end_op)(OpContext *ctx);
    usize (*alloc)(OpContext *ctx);
    void (*free)(OpContext *ctx, usize block_no);
} BlockCache;

extern BlockCache bcache;

void init_bcache(const SuperBlock *sblock, const BlockDevice *device);
