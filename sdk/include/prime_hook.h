/*
 * prime_hook.h —— 固件输入钩子（SDK）
 *
 * ⚠️ AI 生成 / 辅助创作：DeepSeek V4.1 Flash / GPT-6.2（未人工审查）
 *
 * 为什么需要它：
 *   取事件用的 SVC #0x1003f（`prime_sys_get_event`）**不能在普通循环里轮询**
 *   —— 它只在固件的事件分发路径中有效。正确做法与 PureDOOM / suika 一致：
 *   把固件 get_event 槽换成指向**用户回调**的 trampoline，固件每次分发事件
 *   都会直接调用该回调；回调**内部**再调用 SVC #0x1003f 取事件。
 *
 *   直接轮询的表现：程序能加载、入口被调用，但随即卡死（SVC 不返回）。
 *
 * 用法（suika、cube3d 均如此）：
 *     static int on_event(void *event) {
 *         int got = prime_sys_get_event(event);   // 取事件（SVC #0x1003f）
 *         ...解析 event...
 *         return got;
 *     }
 *     prime_hook_install(on_event);
 *     while (!quit) { render(); prime_sys_sleep(20); }
 *     prime_hook_remove();              // 退出前务必恢复
 *
 * 注意：
 *   - 适用固件版本与 puredoom.elf 相同（槽地址见 hp_fwtable.h）；
 *   - `prime_hook_install` 保存槽处原始 16 字节，`remove` 时按范围刷新缓存后还原；
 *   - 回调在**固件上下文**中执行，应尽量短小（置标志位，重活留给主循环）；
 *   - 写固件代码只有一条正确路径：写 → clean 范围 → drain → 失效 I-cache。
 *     `prime_privileged_memcpy` 只 clean 了地址 0，单独用它写代码会让 CPU
 *     取到旧指令（详见 prime_hook.c 顶部）。
 */
#ifndef PRIME_HOOK_H
#define PRIME_HOOK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 由 prime_input.S 提供：SVC #0x1003f 的包装（在回调内调用） */
int prime_sys_get_event(void *event);

/* 由 prime_input.S 提供：SVC #0x10008 的包装（主循环节流用） */
void prime_sys_sleep(unsigned int ms);

/* 由 prime_input.S 提供：SVC #0x1008D 的包装（取 LCD 结构指针） */
void *prime_sys_get_lcd(void);

/* 事件回调：event 指向固件的事件缓冲；回调需先调用 prime_sys_get_event(event)
 * 填充它，并回传 get_event 的 1/0。 */
typedef int (*prime_hook_fn)(void *event);

/* 安装钩子。成功返回 1；已安装、指针为空、或槽不是可识别的固件桩时返回 0
 * （返回 0 时固件一个字都没被改动）。 */
int  prime_hook_install(prime_hook_fn cb);

/* 还原固件原始代码（按范围刷新缓存）。未安装时为无操作。 */
void prime_hook_remove(void);

/* 是否已安装 */
int  prime_hook_active(void);

/* 槽的原始 12 字节（3 个字；未安装时全 0）。装载器在覆盖旧映像前用它还原槽。 */
void prime_hook_saved_slot(uint32_t out[4]);

/* 固件缓存例程是否可识别（1 = 会真正执行 clean/drain/失效 I）。
 * 返回 0 时"写代码后刷新"是降级行为，真机状态条会显示 k=0。 */
int  prime_cache_ok(void);

/* 写一段会被当作代码执行的内存之后的缓存维护：逐 32 字节 clean →
 * drain 写缓冲 → 失效整个 I-cache。任何"把字节变成指令"的地方都必须调它。 */
int  prime_flush_code_range(void *addr, unsigned bytes);   /* 1 = 已刷新 */

/* 只 clean（不失效 I-cache），紧循环。退出前把"我们写过的内存"写回主存用：
 * 装载器下一次是旁路缓存地往里写，残留的脏行会盖掉它的内容。 */
void prime_clean_range(void *addr, unsigned bytes);

#ifdef __cplusplus
}
#endif

#endif /* PRIME_HOOK_H */
