#include <kernel/console.h>
#include <kernel/sched.h>
#include <kernel/printk.h>
#include <common/string.h>
#include <aarch64/intrinsic.h>
#include <fs/inode.h>
#include <driver/uart.h>

#define BACKSPACE '\x7f'
#define Ctrl(c) (char)((c)-'@')

struct console cons;

void console_init()
{
    init_spinlock(&cons.lock);
    init_sem(&cons.sem, 0);
    memset(&cons.buf, 0, IBUF_SIZE);
    cons.read_idx = 0;
    cons.write_idx = 0;
    cons.edit_idx = 0;
}

void console_putchar(char c) {
    if(c == BACKSPACE) {
	uart_put_char('\b');
	uart_put_char(' ');
	uart_put_char('\b');
    } else uart_put_char(c);
}

isize console_write(Inode *ip, char *buf, isize n)
{
    ASSERT(ip->entry.type == INODE_DEVICE);

    isize i;
    for(i = 0; i < n; i++) uart_put_char(buf[i]);
    return i;
}

isize console_read(Inode *ip, char *dst, isize n)
{
    ASSERT(ip->entry.type == INODE_DEVICE);
    acquire_spinlock(&cons.lock);

    isize rem = n;
    while(rem > 0) {
	while(cons.read_idx == cons.write_idx) {
	    release_spinlock(&cons.lock);
	    wait_sem(&cons.sem);
	    acquire_spinlock(&cons.lock);
        }

	char c = cons.buf[cons.read_idx % IBUF_SIZE];
	cons.read_idx++;
	if(c == Ctrl('D')) {
	    if(rem < n) cons.read_idx--;
	    break;
	}
        dst[n - rem] = c;
	rem--;
	if(c == '\n') break;
    }

    release_spinlock(&cons.lock);
    return n - rem;
}

void console_intr(char c)
{
    acquire_spinlock(&cons.lock);

    if(c == '\r') c = '\n';
    switch(c) {
	case BACKSPACE:
	    if(cons.edit_idx != cons.write_idx) {
		cons.edit_idx--;
		console_putchar(BACKSPACE);
	    }
	    break;
	case Ctrl('U'):
	    while(cons.edit_idx != cons.write_idx && cons.buf[(cons.edit_idx - 1) % IBUF_SIZE] != '\n') {
		cons.edit_idx--;
		console_putchar(BACKSPACE);
	    }
	    break;
	case '\n':
	case Ctrl('D'):
	    console_putchar(c);
	    cons.buf[cons.edit_idx % IBUF_SIZE] = c;
	    cons.edit_idx++;
	    cons.write_idx = cons.edit_idx;
	    post_sem(&cons.sem);
	    break;
	default:
	    console_putchar(c);
	    cons.buf[cons.edit_idx % IBUF_SIZE] = c;
	    cons.edit_idx++;
	    if(cons.edit_idx - cons.read_idx == IBUF_SIZE) {
		cons.write_idx = cons.edit_idx;
		post_sem(&cons.sem);
	    }
	    break;
    }

    release_spinlock(&cons.lock);
}
