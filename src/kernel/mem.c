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

void* unlocked_kalloc_page() {
    increment_rc(&kalloc_page_cnt);
    while(bitmap[prev_page >> 3] && ((1 << (prev_page & 7)) == 0))
        prev_page = (prev_page + 1) % page_num;
    u64 present_page = prev_page;
    bitmap[present_page >> 3] -= 1 << (present_page & 7);
    prev_page = (prev_page + 1) % page_num;
    void* page_ptr = (void*)((u64)start + present_page * PAGE_SIZE);
    return page_ptr;
}

void* kalloc_page() {
    acquire_spinlock(&lock);

    void* page_ptr = unlocked_kalloc_page();

    release_spinlock(&lock);
    return page_ptr;
}

void unlocked_kfree_page(void* p) {
    decrement_rc(&kalloc_page_cnt);
    int present_page = (int)(((u64)p - (u64)start) / PAGE_SIZE);
    bitmap[present_page >> 3] += 1 << (present_page & 7);
}

void kfree_page(void* p) {
    acquire_spinlock(&lock);

    unlocked_kfree_page(p);

    release_spinlock(&lock);
}

Node* alloc_node() {
    if(node_cnt == max_nodes) {
        new_node_ptr = (Node*)K2P(unlocked_kalloc_page());
        node_cnt = 1;
        return new_node_ptr;
    } else {
        new_node_ptr++;
        node_cnt++;
        return new_node_ptr;
    }
}

void insertion(ListNode** list, ListNode* node) {
    if(*list) _insert_into_list(*list, node);
    else {
        *list = node;
	(*list) -> prev = *list;
	(*list) -> next = *list;
    }
}

void detachment(ListNode** list) {
    if((*list) -> next == *list) *list = NULL;
    else {
	ListNode* p = (*list) -> next;
        _detach_from_list(*list);
	*list = p;
    }
}

void init_page(void* p, int index) {
    Bitmap* bits = (Bitmap*)K2P(p);
    bits -> bitmap[31] = 0x3F;
    for(int i = 30; i >= 0; i--) bits -> bitmap[i] = 0xFF;
    for(int power = 5; power < 12; power++) {
        Node *node_ptr = alloc_node();
	node_ptr -> index = index;
        insertion((ListNode**)(&inverted_index[power - 4]), (ListNode*)node_ptr);
    }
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
	    while(inverted_index[i] -> index != index)
	        inverted_index[i] = (Node*)(((ListNode*)inverted_index[i]) -> next);
	    detachment((ListNode**)(inverted_index + i));
	} else if(~prev & present & (1 << i)) {
	    Node *p = alloc_node();
	    p -> index = index;
	    insertion((ListNode**)(inverted_index + i), (ListNode*)p);
	}
    }
}

void* kalloc(unsigned long long size) {
    printk("alloc start\n");
    acquire_spinlock(&lock);
    printk("spinlock okay\n");

    int power = 0;
    printk("size = %llu\n", size);
    unsigned long long temp = size + 8;
    while(temp != 1) {
	temp >>= 1;
	printk("temp = %llu\n", temp);
	power++;
    }
    printk("power = %d\n",power);
    if((size + 8) ^ (1 << power)) power++;
    printk("power okay!\n");
    int vacant_power = power;
    while(vacant_power < 12 && inverted_index[vacant_power - 4] == NULL) vacant_power++;
    printk("vacant power okay!\n");
    int index;
    if(vacant_power == 12) {
	printk("new page\n");
	void* page_ptr = unlocked_kalloc_page();
	printk("new page okay!\n");
        index = (int)(((u64)page_ptr - (u64)start) / PAGE_SIZE);
	init_page(page_ptr, index);
	printk("page okay!\n");
	vacant_power = (power == 4 ? 5 : power);
    } else {
	index = ((Node*)inverted_index[vacant_power - 4]) -> index;
    }
    printk("power = %d, vacant_power = %d, index = %d\n", power, vacant_power, index);
    void* ptr = (void*)K2P(start) + index * PAGE_SIZE;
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
    printk("offset = %x\n", offset);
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
    for(int k = 31; k >= 0; k--) printk("%x ", bits[k]);
    for(int k = 0; k < 32; k++) ((Bitmap*)ptr) -> bitmap[k] = bits[k];
    printk("\n");
    present_state = available_power(bits);
    printk("prev = %x, present = %x\n", prev_state, present_state);
    update_inverted_index(prev_state, present_state, index);
    printk("Update inverted index okay!\n");
    ptr += (u64)offset + 8;
    printk("kalloc okay!\n");

    release_spinlock(&lock);
    return (void*)P2K(ptr);
}

bool is_init_state(char bitmap[32])
{
    if(bitmap[31] != 0x3F) return false;
    for(int i = 30; i >= 0; i--) if(bitmap[i] != 0xFF) return false;
    return true;
}

void kfree(void* ptr) {
    acquire_spinlock(&lock);
	
    int* size_ptr = (int*)(K2P(ptr) - 4);
    int power = *size_ptr;
    int index = (int)(((u64)(ptr) - 8 - (u64)start) / PAGE_SIZE);
    int offset = (int)((u64)(ptr) - 8 - (u64)start - index * PAGE_SIZE);
    int step_cnt = (PAGE_SIZE - offset) >> 4;
    printk("power = %d, index = %d, offset = %d, step_cnt = %d\n", power, index, offset, step_cnt);
    char bits[32];
    for(int k = 0; k < 32; k++) bits[k] = ((Bitmap*)ptr) -> bitmap[k];
    printk("bitmap: ");
    for(int k = 31; k >= 0; k--) printk("%x ", bits[k]);
    printk("\n");
    int i = step_cnt >> 3, j = step_cnt & 7;
    int target = 1 << (power - 4);
    char prev_state, present_state;
    prev_state = available_power(bits);
    printk("prev = %c\n", prev_state);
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
	printk("present = %c\n", present_state);
	update_inverted_index(prev_state, present_state, index);
	printk("update inverted index okay!\n");
    } else {
	printk("page to be released\n");
	for(int k = 5; k < 12; k++) {
	    while(inverted_index[k - 4] -> index != index) inverted_index[k - 4] = (Node*)(((ListNode*)inverted_index[k - 4]) -> next);
	    detachment((ListNode**)(inverted_index + k - 4));
	}
	printk("detach inverted index okay!\n");
	void* page_ptr = (void*)(start + index * PAGE_SIZE);
        unlocked_kfree_page(page_ptr);
	printk("page freed\n");
    }

    release_spinlock(&lock);
}
