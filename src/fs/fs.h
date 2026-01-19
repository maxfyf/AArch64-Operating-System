#pragma once

#include <fs/defines.h>

extern int lba_sector;
extern int sector_num;

void init_filesystem();
/**
 * this file contains on-disk representations of primitives in our filesystem.
 */
