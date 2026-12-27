/* nbapp_diag.h -- 诊断面：只在排查问题时用，写应用不需要它。
 *
 * 全是"读一个计数器"的函数：不给应用逻辑用，只给人看。正常的应用只
 * #include <nbapp.h>。头文件里的东西一个都不会多占内存——它们只是
 * nbapp.c 里的全局计数器。
 */
#ifndef NBAPP_DIAG_H
#define NBAPP_DIAG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 输入通道 ----------------------------------------------------------- */
/* 固件回调被调用了几次（0 = 钩子装了但 OS 没分发 -> 和"收到了但解析错"是两回事） */
uint32_t nb_input_events(void);
/* 最近一次事件的 type 字段 / 按键原始码（看事件到底长什么样） */
unsigned nb_last_event_type(void);
unsigned nb_last_event_key(void);
/* 环满丢掉的事件数。必须恒为 0；涨了说明应用抽得太慢。 */
uint32_t nb_input_dropped(void);
/* 固件键盘位掩码（svc 0x10034）。当前固件下恒为 0，仅作对照。 */
unsigned nb_key_mask(void);
/* 清空挂起事件（PEND 对照构建用） */
void     nb_clear_events(void);

/* ---- 内存账 ------------------------------------------------------------- */
/* 退出时还欠固件堆多少字节（正常为 0）。nb_main() 返回前读一下就是自检。 */
uint32_t nb_leak_bytes(void);
/* arena 的地址：连续两次启动相同 = 上一次真的还回去了。 */
uint32_t nb_heap_addr(void);
/* 固件堆往返探测：1 = 还回去后被复用，0 = 没还回来，-1 = 固件给不出这么大。 */
int      nb_fw_roundtrip(uint32_t bytes);
uint32_t nb_fw_blocks_live(void);     /* 仍在使用的固件回退块数（应恒 0） */
uint32_t nb_fw_unlisted(void);        /* 记账表满没记上的块数（应恒 0） */
uint32_t nb_heap_used(void);          /* arena 已用字节 */
uint32_t nb_heap_size(void);          /* arena 实际拿到的字节数（0 = 没拿到） */
uint32_t nb_heap_peak(void);
uint32_t nb_alloc_size(void *p);      /* 块的可用字节数（realloc 用） */
uint32_t nb_alloc_fallbacks(void);    /* 回退到固件堆的次数；>0 = arena 不够 */
uint32_t nb_alloc_fail_max(void);
uint32_t nb_fw_live(void);            /* 当前占用固件堆的字节；泄漏看它 */
uint32_t nb_fw_peak(void);

/* ---- 环境 --------------------------------------------------------------- */
int      nb_cache_ok(void);           /* 固件缓存例程可识别 = 1 */
unsigned nb_self_base(void);          /* 本映像被装载到的地址 */
const unsigned *nb_boot_words(void);  /* 装载器写的启动记录（4 个字，诊断看） */

#ifdef __cplusplus
}
#endif

#endif /* NBAPP_DIAG_H */
