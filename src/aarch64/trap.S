#define pushp(a, b) stp a, b, [sp, #-0x10]!
#define popp(a, b) ldp a, b, [sp], #0x10 

/* `exception_vector.S` send all traps here. */
.global trap_entry
trap_entry:
pushp(x28, x29)
pushp(x26, x27)
pushp(x24, x25)
pushp(x22, x23)
pushp(x20, x21)
pushp(x18, x19)
pushp(x16, x17)
pushp(x14, x15)
pushp(x12, x13)
pushp(x10, x11)
pushp(x8, x9)
pushp(x6, x7)
pushp(x4, x5)
pushp(x2, x3)
pushp(x0, x1)
add sp, sp, #-40
str q0, [sp, #24]
mrs x0, tpidr_el0
str x0, [sp, #16]
str x30, [sp, #8]
mrs x0, spsr_el1
mrs x1, elr_el1
pushp(x0, x1)
tst x0, #0xC
bne entry_end
mrs x0, sp_el0
str x0, [sp, #16]
entry_end:
mov x0, sp

bl trap_global_handler

.global trap_return
trap_return:
popp(x0, x1)
msr spsr_el1, x0
msr elr_el1, x1
ldr x30, [sp, #8]
ldr x1, [sp, #16]
msr tpidr_el0, x1
ldr q0, [sp, #24]
tst x0, #0XC
bne skip_usp
ldr x0, [sp]
msr sp_el0, x0
skip_usp:
add sp, sp, #40
popp(x0, x1)
popp(x2, x3)
popp(x4, x5)
popp(x6, x7)
popp(x8, x9)
popp(x10, x11)
popp(x12, x13)
popp(x14, x15)
popp(x16, x17)
popp(x18, x19)
popp(x20, x21)
popp(x22, x23)
popp(x24, x25)
popp(x26, x27)
popp(x28, x29)

eret
