.syntax unified
.cpu arm926ej-s
.arm
.text

/*
 * DOOM 的 install_input_hack()/remove_input_hack() 所用的精确特权
 * 字节拷贝/缓存刷新原语。
 *
 * r0 = dst, r1 = src, r2 = 字节数
 */
.global prime_privileged_memcpy
.type prime_privileged_memcpy, %function
prime_privileged_memcpy:
    push {r4, r5, r6, lr}
    mrs  r4, apsr
    orr  r5, r4, #128          @ bit7 = I：整段拷贝期间屏蔽 IRQ（不是切模式）
    msr  cpsr_c, r5

    /* 临时授予完整 domain 访问权限，与 PureDOOM 完全一致。 */
    mrc  p15, 0, r6, c3, c0, 0
    mvn  r5, #0
    mcr  p15, 0, r5, c3, c0, 0

1:
    cmp  r2, #0
    beq  2f
    ldrb r3, [r1], #1
    strb r3, [r0], #1
    subs r2, r2, #1
    bne  1b

2:
    /* 与 DOOM 相同的缓存/写缓冲维护序列。 */
    mov  r3, #0
    mcr  p15, 0, r3, c7, c10, 1
    mcr  p15, 0, r3, c7, c5, 0
    mcr  p15, 0, r3, c7, c10, 4

    mcr  p15, 0, r6, c3, c0, 0
    msr  cpsr_c, r4
    pop  {r4, r5, r6, pc}
.size prime_privileged_memcpy, .-prime_privileged_memcpy

/* 程序使用的 Prime 系统调用。 */
.global prime_sys_get_lcd
.type prime_sys_get_lcd, %function
prime_sys_get_lcd:
    str r0, [sp, #-4]!
    str lr, [sp, #-4]!
    svc #0x1008d

.global prime_sys_sleep
.type prime_sys_sleep, %function
prime_sys_sleep:
    str r0, [sp, #-4]!
    str lr, [sp, #-4]!
    svc #0x10008

.global prime_sys_get_event
.type prime_sys_get_event, %function
prime_sys_get_event:
    str r0, [sp, #-4]!
    str lr, [sp, #-4]!
    svc #0x1003f

    /* SVC 返回值保留在 r0：1=有事件，0=无事件。 */

.size prime_sys_get_lcd, .-prime_sys_get_lcd
.size prime_sys_sleep, .-prime_sys_sleep
.size prime_sys_get_event, .-prime_sys_get_event

/*
 * prime_call_rom0 -- 按绝对地址调用一个"只吃一个参数"的固件例程。
 *
 * 为什么需要它：那些例程（CleanLine / Drain / InvalidateI）是 ROM 里的叶子
 * 函数，我们无法从 C 里声明它们遵守 AAPCS。若它们顺手用了 r4-r11，C 编译器
 * 并不知道，局部变量会被悄悄改掉。这里把 callee-saved 全部压栈，调用完再
 * 恢复——无论 ROM 例程怎么写，调用方的状态都不会被破坏。
 *
 *   r0 = 函数地址, r1 = 参数
 */
.global prime_call_rom0
.type prime_call_rom0, %function
prime_call_rom0:
    push {r4-r12, lr}          @ 10 个字：保持 8 字节栈对齐
    mov  r12, r0
    mov  r0, r1
    blx  r12
    pop  {r4-r12, pc}
.size prime_call_rom0, .-prime_call_rom0

/*
 * prime_clean_range -- 只 clean（不失效 I-cache），紧循环，不经过任何函数调用。
 *
 * 退出前要把"我们写过的内存"写回主存：这块映像马上还给固件，装载器下一次会用
 * **旁路缓存**的方式往里写代码/零 .bss，我们残留的脏行若在之后淘汰，就会把它们
 * 盖掉。按行调用固件例程要付每行一次调用+压栈的代价，这里直接在循环里做。
 *
 *   r0 = 起始地址, r1 = 字节数
 */
.global prime_clean_range
.type prime_clean_range, %function
prime_clean_range:
    cmp  r1, #0
    bxeq lr
    push {r4, lr}
    add  r1, r0, r1
    mov  r3, #0
1:  mcr  p15, 0, r0, c7, c10, 1    @ clean D-cache line (MVA)
    add  r0, r0, #32
    cmp  r0, r1
    blo  1b
    mcr  p15, 0, r3, c7, c10, 4    @ drain write buffer
    pop  {r4, pc}
.size prime_clean_range, .-prime_clean_range
