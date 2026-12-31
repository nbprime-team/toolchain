/* nb_relay.h -- 常驻 get_event 中继的状态布局（SDK 与中继 blob 共用）。
 *
 * 为什么要有它：事件钩子原来是应用映像里的一个函数（nbapp.c 的
 * nb_on_event）。固件的事件线程会**阻塞**在这个回调里等下一个事件，
 * 所以退出那一刻它常常还在我们代码里；只要映像/arena 一还，机器就重启
 * （"退出偶发重启"的真身）。
 *
 * 做法：把钩子搬进一块**永不释放**的固件堆块（常驻块），钩子代码是位置
 * 无关的 blob（见 nb_relay.c），状态就放在同一块的后面。槽指向常驻块的
 * trampoline；应用退出时不需要还原槽、也不需要等谁——常驻块不归任何人。
 * 下一次会话通过槽里的 trampoline 地址反查回这块状态（"槽就是注册表"）。
 */
#ifndef NB_RELAY_H
#define NB_RELAY_H

#define NB_RELAY_MAGIC   0x3152424Eu   /* 'NBR1' */
#define NB_RELAY_VERSION 1u
#define NB_RELAY_RING    64

#define NB_RELAY_KIND_KEY   1
#define NB_RELAY_KIND_TOUCH 2
#define NB_RELAY_KIND_KEYUP 3

typedef struct nb_relay_item {
    unsigned short kind, a, b, c;
} nb_relay_item;

typedef struct nb_relay_state {
    unsigned magic;
    unsigned version;
    unsigned self;          /* 本结构自己的地址（反查/校验用） */
    unsigned tramp;         /* trampoline 的地址（槽里存的就是它） */
    unsigned entry;         /* 钩子入口 nb_relay_hook 的地址 */
    unsigned saved[4];      /* 装钩子前槽里的原始 12 字节（诊断用） */
    volatile unsigned in_hook;   /* 此刻有几个线程在钩子里（诊断用） */
    volatile unsigned head, tail;
    volatile unsigned dropped, events;
    unsigned long long pad0;     /* 对齐，留给以后 */
    unsigned reserved[4];
    struct nb_relay_item ring[NB_RELAY_RING];
    unsigned reserved2[4];
} nb_relay_state;

#endif /* NB_RELAY_H */
