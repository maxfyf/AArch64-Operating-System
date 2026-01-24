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
    /*printk("read block no 0\n");
    for(usize i = 0; i < BLOCK_SIZE; i += 16) {
        printk("0x%llx:    ", i);
        for(usize j = 0; j < 16; j++) printk("%x ", *(buffer + i + j));
        printk("\n");
    }
    printk("\n==========================================\n");
    printk("parse lba_sector = %x, sector_num = %x\n", lba_sector, sector_num);*/

    block_device.read(lba_sector + 1, (u8*)sblock);
    /*printk("read block no %x\n", lba_sector + 1);
    for(usize i = 0; i < BLOCK_SIZE; i += 16) {
        printk("0x%llx:    ", i);
        for(usize j = 0; j < 16; j++) printk("%x ", *((u8*)sblock + i + j));
        printk("\n");
    }
    printk("\n==========================================\n");*/

    /*printk("num blocks = %d\n", sblock->num_blocks);
    printk("num data blocks = %d\n", sblock->num_data_blocks);
    printk("num inodes = %d, inodes per block = %d\n", sblock->num_inodes, (int)(BLOCK_SIZE / sizeof(InodeEntry)));
    printk("num log blocks = %d\n", sblock->num_log_blocks);
    printk("log start = %d\n", sblock->log_start);
    printk("inode start = %d\n", sblock->inode_start);
    printk("bitmap start = %d\n", sblock->bitmap_start);*/

    init_bcache(sblock, &block_device);
    init_inodes(sblock, &bcache);
    init_ftable();
}
