#include <aarch64/mmu.h>
#include <common/rc.h>
#include <common/spinlock.h>
#include <common/list.h>
#include <driver/memlayout.h>
#include <kernel/mem.h>
// #include <kernel/printk.h>

RefCount kalloc_page_cnt;

char end[];
char PHYSTOP[];
#define NUM P2N(PHYSTOP) - (end & ~PAGE_SIZE == 0) ? P2N(end) : (P2N(end) + 1)
#define MAPLEN (NUM + 7) >> 3
char[MAPLEN] bitmap;
int prev_page;
SpinLock lock;
typedef struct Node {
    ListNode linker,
    int index
}Node;
Node*[8] inverted_index;
Node*[NUM][8] attribute_index_offset;
#define MAX_NODES (int)(PAGESIZE / sizeof(Node))
int node_cnt;
Node* new_node_ptr;

void kinit() {
    init_rc(&kalloc_page_cnt);

    memset(bitmap, 0xFF, MAPLEN);
    prev_page = 0;
    memset(inverted_index, 0, 8 * 8);
    memset(attribute_index_offset, 0, NUM * 8 * sizeof(Node*));
    node_count = MAX_NODES;
    new_node_ptr = NULL;

    init_spinlock(&lock);
}

void* kalloc_page() {
    acquire_spinlock(&lock);

    increment_rc(&kalloc_page_cnt);
    while(bitmap[prev_page >> 3] & (1 << (prev_page & 7)) == 0)
	prev_page = (prev_page + 1) % NUM;
    int present_page = prev_page;
    bitmap[present_page >> 3] -= 1 << (present_page & 7);
    prev_page = (prev_page + 1) % NUM;
    void* page_ptr = P2K((void*)end + present_page * PAGE_SIZE);

    release_spinlock(&lock);
    return page_ptr;
}

void kfree_page(void* p) {
    acquire_spinlock(&lock);

    decrement_rc(&kalloc_page_cnt);
    int present_page = (K2P(p) - (void*)end) / PAGE_SIZE;
    bitmap[present_page >> 3] += 1 << (present_page & 7);
    
    release_spinlock(&lock);
}

Node* alloc_node() {
    if(node_cnt == MAX_NODES) {
        new_node_ptr = (Node*)K2P(kalloc_page());
	node_cnt = 1;
	return new_node_ptr;
    } else {
        new_node_ptr++;
	node_cnt++;
	return new_node_ptr;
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
    if(vacant_power == 12) {
	void* page_ptr = kalloc_page();
        int index = (K2P(page_ptr) - (void*)end) / PAGE_SIZE;
	int* size_ptr = (int*)(K2P(page_ptr) + 4);
	*size_ptr = power;
	while(power < 12) {
	    if(!attribute_index_offset[index][power - 4]) {
	        Node *node_ptr = alloc_node();
		node_ptr -> index = index;
		insert_into_list(&lock, (ListNode*)inverted_index[power - 4], (ListNode*)node_ptr);
	    }
	    Node *offset_ptr = alloc_node();
	    offset_ptr -> index = (1 << power);
            insert_into_list(&lock, (ListNode*)attribute_index_offset[index][power - 4], (ListNode*)offset_ptr);
            power++;
	}
	return page_ptr + 8;
    } else {
	int index = ((Node*)inverted_index[vacant_power - 4]) -> index;
	int offset = attribute_index_offset[index][vacant_power - 4] -> index;
	void* ptr = (void*)end + index * PAGE_SIZE + offset;
        int* size_ptr = (int*)(ptr + 4);
	*size_ptr = power;
	while(power < vacant_power) {
	    if(!attribute_index_offset[index][power - 4]) {
	        Node *node_ptr = alloc_node();
		node_ptr -> index = index;
		insert_into_list(&lock, (ListNode*)inverted_index[power - 4], (ListNode*)node_ptr);
	    }
	    Node *offset_ptr = alloc_node();
	    offset_ptr -> index = offset + (1 << power);
	    insert_into_list(&lock, (ListNode*)attribute_index_offset[index][power - 4], (ListNode*)offset_ptr);
	    power++;
	}
	detach_from_list(&lock, (ListNode*)attribute_index_offset[index][vacant_power - 4]);
	if(!attribute_index_offset[index][vacant_power - 4]) detach_from_list(&lock, (ListNode*)inverted_index[vacant_power - 4]);
	return P2K(ptr + 8);
    }
}

Node* has_buddy(Node *list, int offset, int power) {
    Node *p = list;
    while((ListNode*)p -> next != (ListNode*)list) {
	if(p -> index == offset - (1 << power) || p -> index == offset + (1 << power)) return p;
	p = (Node*)((ListNode*)p -> next);
    }
    return NULL;
}

void kfree(void* ptr) {
    int* size_ptr = (int*)(K2P(ptr) - 4);
    int power = *size_ptr;
    int index = (K2P(ptr) - 8 - (void*)end) / PAGE_SIZE;
    int offset = K2P(ptr) - 8 - (void*)end - index * PAGE_SIZE;
    Node* buddy;
    while(power < 12 && buddy = has_buddy(attribute_index_offset[index][power - 4], offset, power)) {
	attribute_index_offset[index][power - 4] = buddy;
        detach_from_list(&lock, (ListNode*)attribute_index_offset[index][power - 4]);
	if(!attribute_index_offset[index][power - 4]) detach_from_list(&lock, (ListNode*)inverted_index[power - 4]);
	offset = buddy -> index < offset ? buddy -> index : offset;
	power++;
    }
    if(power < 12) {
	if(!attribute_index_offset[index][power - 4]) {
            Node *node_ptr = alloc_node();
	    node_ptr -> index = index;
            insert_into_list(&lock, (ListNode*)inverted_index[power - 4], (ListNode*)node_ptr);
	}
	Node *offset_ptr = alloc_node();
	offset_ptr -> index = offset;
	insert_into_list(&lock, (ListNode*)attribute_index_offset[index][power - 4], (ListNode*)offset_ptr);
    } else {
	void* page_ptr = P2K((void*)end + index * PAGE_SIZE);
        kfree_page(page_ptr);
    }
}
