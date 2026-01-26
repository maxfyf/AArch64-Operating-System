#pragma once

#include <aarch64/mmu.h>
#include <kernel/proc.h>
#include <fs/file.h>

#define ST_FILE 1
#define ST_SWAP (1 << 1)
#define ST_RO (1 << 2)
#define ST_HEAP (1 << 3)
#define ST_TEXT (ST_FILE | ST_RO)
#define ST_DATA ST_FILE
#define ST_BSS ST_FILE

#define USER_STACK_TOP 0x7ffffffff000ULL
#define MAX_STACK_SIZE 0x8000000ULL
#define STACK_GUARD_SIZE PAGE_SIZE

#define USER_HEAP_BOTTOM 0x1000000ULL

#define VMA_START 0x100000000ULL

struct section {
    u64 flags;
    u64 begin;
    u64 end;
    ListNode stnode;

    /* The following fields are for the file-backed sections. */

    struct file *fp;
    u64 offset; // Offset in file
    u64 length; // Length of mapped content in file
};

struct vma {
    u64 start;
    u64 end;
    u64 length;
    u64 off;
    int permission;
    int flags;
    File *file;
    struct vma *next;

    SpinLock lock;
};

int pgfault_handler(u64 iss);
void init_sections(ListNode *section_head);
void free_sections(struct pgdir *pd);
void copy_sections(ListNode *from_head, ListNode *to_head);
u64 get_htop(struct pgdir *pd);
u64 sbrk(i64 size);
struct vma *vma_alloc();
void copyin_file(struct pgdir *pd, struct vma *v, u64 addr, usize len);
