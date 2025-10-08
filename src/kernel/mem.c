#include <aarch64/mmu.h>
#include <common/rc.h>
#include <common/spinlock.h>
#include <common/string.h>
#include <common/list.h>
#include <driver/memlayout.h>
#include <kernel/mem.h>
#include <kernel/printk.h>
#define MAXPAGE P2N(PHYSTOP) - P2N(EXTMEM)
#define MAPLEN (MAXPAGE + 7) >> 3

RefCount kalloc_page_cnt;

extern char end[];
int page_num;
int bitmap_len;
char bitmap[MAPLEN];
u64 prev_page;
SpinLock lock;
typedef struct Node {
    ListNode linker;
    int index;
}Node;
Node* inverted_index[8];
typedef struct Bitmap {
    char bitmap[32];
}Bitmap;
int max_nodes;
int node_cnt;
Node* new_node_ptr;
void* start;

void kinit() {
    init_rc(&kalloc_page_cnt);
    page_num = (int)(P2N(PHYSTOP) - (P2N((u64)end) - 1));
    bitmap_len = (page_num + 7) >> 3;
    max_nodes = (int)(PAGE_SIZE / sizeof(Node));
    memset(bitmap, 0xFF, MAPLEN);
    prev_page = 0;
    memset(inverted_index, 0, 8 * 8);
    node_cnt = max_nodes;
    new_node_ptr = NULL;
    start = (void*)((((u64)end  >> 12) + 1) << 12);
    init_spinlock(&lock);
}

void* kalloc_page() {
    acquire_spinlock(&lock);

    increment_rc(&kalloc_page_cnt);
    while(bitmap[prev_page >> 3] && ((1 << (prev_page & 7)) == 0))
	prev_page = (prev_page + 1) % page_num;
    u64 present_page = prev_page;
    bitmap[present_page >> 3] -= 1 << (present_page & 7);
    prev_page = (prev_page + 1) % page_num;
    void* page_ptr = (void*)((u64)start + present_page * PAGE_SIZE);

    release_spinlock(&lock);
    return page_ptr;
}

void kfree_page(void* p) {
    acquire_spinlock(&lock);

    decrement_rc(&kalloc_page_cnt);
    int present_page = (int)((K2P(p) - (u64)start) / PAGE_SIZE);
    bitmap[present_page >> 3] += 1 << (present_page & 7);
    
    release_spinlock(&lock);
}

Node* alloc_node() {
    if(node_cnt == max_nodes) {
        new_node_ptr = (Node*)K2P(kalloc_page());
        node_cnt = 1;
        return new_node_ptr;
    } else {
        new_node_ptr++;
        node_cnt++;
        return new_node_ptr;
    }
}

void init_page(void* p, int index) {
    acquire_spinlock(&lock);

    Bitmap* bits = (Bitmap*)K2P(p);
    bits -> bitmap[31] = 0x3F;
    for(int i = 30; i >= 0; i--) bits -> bitmap[i] = 0xFF;
    for(int power = 5; power < 12; power++) {
        Node *node_ptr = alloc_node();
        node_ptr -> index = index;
        insert_into_list(&lock, (ListNode*)inverted_index[power - 4], (ListNode*)node_ptr);
    }

    release_spinlock(&lock);
}

char available_power(char bits[32]) {
    char s = 0;
    int cnt = 0;
    for(int i = 0; i < 32; i++)
	for(int j = 0; j < 8; j++) {
	    if(bits[i] & (1 << j)) {
                cnt++;
	    } else {
	        if(cnt) s |= (char)cnt;
		cnt = 0;
	    }
	}
    return s;
}

void update_inverted_index(char prev, char present, int index) {
    for(int i = 0; i < 8; i++) {
	if(prev & ~present & (1 << i)) {
	    ListNode *p = (ListNode*)inverted_index[i];
	    while(((Node*)p) -> index != index) p = p -> next;
	    detach_from_list(&lock, p);
	} else if(~prev & present & (1 << i)) {
	    Node *p = alloc_node();
	    p -> index = index;
	    insert_into_list(&lock, (ListNode*)inverted_index[i], (ListNode*)p);
	}
    }
}

void* kalloc(unsigned long long size) {
    int power = 0;
    unsigned long long temp = size + 8;
    while(temp != 1) {
	temp >>= 1;
	power++;
    }
    if((size + 8) ^ (1 << power)) power++;
    int vacant_power = power;
    while(vacant_power < 12 && inverted_index[vacant_power - 4] == NULL) vacant_power++;
    int index;
    if(vacant_power == 12) {
	void* page_ptr = kalloc_page();
        index = (int)((K2P(page_ptr) - (u64)start) / PAGE_SIZE);
	init_page(page_ptr, index);
	vacant_power = (power == 4 ? 5 : power);
    } else {
	index = ((Node*)inverted_index[vacant_power - 4]) -> index;
    }
    void* ptr = start + index * PAGE_SIZE;
    int step_cnt = 0;
    int vacancy_cnt = 0;
    char bits[32];
    for(int k = 0; k < 32; k++) bits[k] = ((Bitmap*)ptr) -> bitmap[k];
    int i, j;
    int target = 1 << (power - 4);
    for(i = 0; i < 32; i++) {
	for(j = 0; j < 8; j++) {
	    if(bits[i] & (1 << j)) {
                vacancy_cnt++;
	    } else {
	        vacancy_cnt = 0;
	    }
	    step_cnt++;
	    if(vacancy_cnt == target) break;
	}
	if(vacancy_cnt == target) break;
    }
    int offset = PAGE_SIZE - (step_cnt << 4);
    char prev_state, present_state;
    prev_state = available_power(bits);
    while(target) {
	bits[i] -= (1 << j);
	j--;
	if(j == -1) {
	    j = 7;
	    i--;
	}
	target--;
    }
    for(int k = 0; k < 32; k++) ((Bitmap*)ptr) -> bitmap[k] = bits[k];
    present_state = available_power(bits);
    update_inverted_index(prev_state, present_state, index);
    ptr += (u64)offset + 8;
    return (void*)P2K(ptr);
}

bool is_init_state(char bitmap[32])
{
    if(bitmap[31] != 0x3F) return false;
    for(int i = 30; i >= 0; i--) if(bitmap[i] != 0xFF) return false;
    return true;
}

void kfree(void* ptr) {
    int* size_ptr = (int*)(K2P(ptr) - 4);
    int power = *size_ptr;
    int index = (int)((K2P(ptr) - 8 - (u64)start) / PAGE_SIZE);
    int offset = (int)(K2P(ptr) - 8 - (u64)start - index * PAGE_SIZE);
    int step_cnt = (PAGE_SIZE - offset) >> 4;
    char bits[32];
    for(int k = 0; k < 32; k++) bits[k] = ((Bitmap*)ptr) -> bitmap[k];
    int i = step_cnt >> 3, j = step_cnt & 7;
    int target = 1 << (power - 4);
    char prev_state, present_state;
    prev_state = available_power(bits);
    while(target) {
	bits[i] -= (1 << j);
	j--;
	if(j == -1) {
	    j = 7;
	    i--;
	}
	target--;
    }
    if(!is_init_state(bits)) {
	for(int k = 0; k < 32; k++) ((Bitmap*)ptr) -> bitmap[k] = bits[k];
	present_state = available_power(bits);
	update_inverted_index(prev_state, present_state, index);
    } else {
	void* page_ptr = (void*)P2K(start + index * PAGE_SIZE);
        kfree_page(page_ptr);
    }
}
