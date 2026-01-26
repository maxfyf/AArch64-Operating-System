#include <fs/block_device.h>
#include <fs/cache.h>
#include <fs/defines.h>
#include <fs/fs.h>
#include <fs/inode.h>
#include <fs/file.h>
#include <common/defines.h>
#include <kernel/printk.h>

int lba_sector;
int sector_num;

void init_filesystem() {
    init_block_device();

    const SuperBlock* sblock = get_super_block();

    u8 buffer[BLOCK_SIZE];
    block_device.read(0, buffer);
    lba_sector = *(int*)&buffer[0x1CE + 0x8];
    sector_num = *(int*)&buffer[0x1CE + 0xC];

    block_device.read(lba_sector + 1, (u8*)sblock);

    init_bcache(sblock, &block_device);
    init_inodes(sblock, &bcache);
    init_ftable();
}
