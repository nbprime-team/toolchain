/* nb_relay.c -- 常驻 get_event 中继的钩子本体。
 *
 * 这一段被编译成**位置无关的裸 blob**（toolchain/tools/mkrelayblob.py），
 * 拷进固件堆里的常驻块执行，永不释放。因此：
 *   - 没有全局变量（状态通过第二个参数传进来）；
 *   - 没有外部调用（svc 用内联汇编写）；
 *   - 没有 switch/查表（避免绝对地址的重定位）。
 */
#include "nb_relay.h"

static unsigned rr16(const unsigned char *p, int o)
{
    return (unsigned)p[o] | ((unsigned)p[o + 1] << 8);
}

static unsigned rr32(const unsigned char *p, int o)
{
    return rr16(p, o) | (rr16(p, o + 2) << 16);
}

static void rpush(nb_relay_state *st, unsigned kind, unsigned a,
                  unsigned b, unsigned c)
{
    unsigned next = (st->head + 1u) % NB_RELAY_RING;
    if (next == st->tail) { st->dropped++; return; }
    st->ring[st->head].kind = (unsigned short)kind;
    st->ring[st->head].a = (unsigned short)a;
    st->ring[st->head].b = (unsigned short)b;
    st->ring[st->head].c = (unsigned short)c;
    st->head = next;
}

/* 取事件。与 SDK 的 prime_sys_get_event 完全同形：先把 r0/lr 压栈再发
 * svc 0x1003f —— 固件的处理程序从压栈的 LR 返回，r0 里是 1/0。 */
__attribute__((naked)) static unsigned rel_svc_get_event(void *ev)
{
    __asm__ __volatile__(
        "str r0, [sp, #-4]!\n\t"
        "str lr, [sp, #-4]!\n\t"
        "svc #0x1003f\n\t");
}

/* 槽被我们的 trampoline 换掉之后，固件每次要事件就进到这里。
 * r0 = 事件缓冲指针（固件给的），r1 = state（trampoline 给的）。 */
int nb_relay_hook(void *event, nb_relay_state *st)
{
    unsigned got, type, count, i, tries;
    const unsigned char *p = (const unsigned char *)event;

    if (!st) return 0;
    st->in_hook++;
    got = rel_svc_get_event(event);
    /* 返 0 等于告诉固件"没有事件"，它就不再敲这个槽了。多取几次。 */
    tries = 0;
    while (!got && ++tries < 64) got = rel_svc_get_event(event);
    st->events++;
    type = rr32(p, 4);
    if (type != 15u) {
        /* 按键：words[7]（+0x1C）16 = 按下，0x100000 = 抬起 */
        unsigned w7 = rr32(p, 28);
        if (w7 == 16u)
            rpush(st, NB_RELAY_KIND_KEY, rr16(p, 34), 0, 0);
        else if (w7 == 0x100000u)
            rpush(st, NB_RELAY_KIND_KEYUP, rr16(p, 34), 0, 0);
    } else {
        count = rr16(p, 24);
        if (count > 8u) count = 8u;
        for (i = 0; i < count; ++i) {
            const unsigned char *m = p + 28 + i * 12;
            if (rr16(m, 4) != 0u) continue;
            rpush(st, NB_RELAY_KIND_TOUCH, rr16(m, 0), rr16(m, 6), rr16(m, 8));
        }
    }
    st->in_hook--;
    return got;
}
