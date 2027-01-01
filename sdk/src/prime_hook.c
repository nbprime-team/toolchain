/*
 * prime_hook.c —— 固件输入钩子（SDK）
 *
 * ⚠️ AI 生成 / 辅助创作：DeepSeek V4.1 Flash / GPT-6.2（已人工审查）
 *
 * 机制与 PureDOOM install_input_hack() 同构：把固件 get_event 槽换成两字
 * trampoline（ldr pc,[pc,#-4] + **用户回调地址**）。固件每次分发事件都会
 * 直接调用该回调，回调内部再 `svc 0x1003F` 取事件 —— 与 suika 的
 * suika_event_hook 完全一致的路径。
 *
 * ---- 这个文件存在的主要理由：写完代码必须按范围维护缓存 ----------------
 *
 * `prime_privileged_memcpy` 结尾是 `mcr p15,0,r3,c7,c10,1`，r3 = 0，而
 * 0xEE070F3A 解出来正是 **MVA 形式**的 clean（c7,c10,1）：它只清了**地址 0**
 * 那一条 cache line。我们刚写的那一段并没有写回内存，随后它又失效了整个
 * I-cache —— 于是 CPU 从内存取指，看到的是**旧内容**。
 *
 * 这在槽上有一个非常具体、可预测的后果（真机表现为"约 1/3 概率退出重启"）：
 *
 *   install：写槽之前刚读过槽的三个字，那条 line 必然已驻留 → 字节写命中，
 *            行变脏，**内存里仍是固件原桩**。I-cache 失效后下一次调用取到
 *            原桩 → 钩子暂时不生效（这就是"刚装上时按键不灵"）。
 *   remove ：把原桩写回同一条 line → 行变脏、**内存里仍是 trap**。
 *            I-cache 失效后下一次调用取到 **trap** → 跳进正要被释放的映像。
 *
 * 所以正确说法是"**还原从未到达内存**"，而不是"脏行把 trap 复活"——trap 和
 * 原桩在同一条 line 上，任何写路径都不可能留下"内存=原桩、cache=trap"。
 * 脏行被淘汰的那一刻，才是还原真正生效的时刻；而释放映像发生在它之前，
 * 中间那段窗口就是重启窗口。修法相同：**写完立刻按范围 clean**。
 *
 * 装载器 main.py 一直是对的（逐 32 字节 clean 整段），所以"映像里的回调"能活，
 * 凡是把代码写进别处却没按范围 clean 的，都会死在上面这条规则下。
 *
 * 本文件因此把"写代码"统一收口到 write_code()：写 → 逐行 clean → drain →
 * 失效 I-cache。顺序不可调换。
 */
#include <stdint.h>
#include "prime_hook.h"
#include "hp_sys.h"
#include "hp_fwtable.h"

extern void prime_privileged_memcpy(void *dst, const void *src, uint32_t size);
/* 按绝对地址调用固件例程，且保证 callee-saved 寄存器不被它破坏 */
extern void prime_call_rom0(uint32_t fn, uint32_t arg);

/* ---- 缓存维护 ------------------------------------------------------------
 *
 * 三个固件例程按绝对地址调用（取自 PRIME_OS.ROM），调用前先校验机器码：
 * 版本不对就不刷，宁可钩子不生效也不乱写。
 *
 * 注意这里只能"校验后跳过"，不能"假装刷过"——`prime_cache_ok()` 的结果会
 * 显示在应用状态条上（k=1/0），所以真机上它到底成没成立是**看得见**的。
 */
#define FW_CLEAN_LINE   (HP_ROM_BASE + HP_ROM_CLEAN_LINE)
#define FW_DRAIN        (HP_ROM_BASE + HP_ROM_DRAIN)
#define FW_INVALIDATE_I (HP_ROM_BASE + HP_ROM_INVALIDATE_I)

int prime_cache_ok(void)
{
    const uint32_t *p = (const uint32_t *)(uintptr_t)FW_CLEAN_LINE;
    if (p[0] != 0xEE070F3Au) return 0;                       /* mcr p15,0,r0,c7,c10,1 */
    p = (const uint32_t *)(uintptr_t)FW_DRAIN;
    if (p[1] != 0xEE070F9Au) return 0;                       /* ... c7,c10,4 */
    p = (const uint32_t *)(uintptr_t)FW_INVALIDATE_I;
    if (p[1] != 0xEE070F15u) return 0;                       /* ... c7,c5,0 */
    return 1;
}

int prime_flush_code_range(void *addr, unsigned bytes)
{
    uint32_t a = (uint32_t)(uintptr_t)addr;
    uint32_t end = a + bytes;

    /* 刷不了就返回 0。任何"看起来成功但只 clean 了地址 0"的降级实现都
     * 会让调用方装上一个自己看不见的补丁。 */
    if (!prime_cache_ok()) return 0;

    /* 注意：`c7,c10,4`（FW_DRAIN）只是 **drain write buffer**，它不会把
     * 脏的 D-cache 行写回内存。刚写的字节只有按地址 clean（`c7,c10,1`）
     * 才真的到得了内存——少了这一遍，写槽/写代码就"只到 cache"，
     * 钩子不生效（真机表现：按键极不灵敏 / 完全没反应）。 */
    for (; a < end; a += 32)
        prime_call_rom0(FW_CLEAN_LINE, a);
    prime_call_rom0(FW_DRAIN, 0);
    prime_call_rom0(FW_INVALIDATE_I, 0);
    return 1;
}

/* 写一段"会被当作代码执行"的内存。这是本文件唯一允许改固件代码的入口。
 * 返回 1 = 已写并且已刷新；0 = 写了但刷不进内存（调用方必须自己决定是否继续）。 */
static int write_code(void *dst, const void *src, unsigned bytes)
{
    prime_privileged_memcpy(dst, src, bytes);
    return prime_flush_code_range(dst, bytes);
}

/* ---- 槽 ------------------------------------------------------------------ */

/* The hook target is not a magic address: it is table[0x1003F], the get_event
 * stub.  Derived here so there is one source of truth for firmware layout. */
#define PRIME_HOOK_TARGET HP_FW_EVENT_SLOT

#define SLOT_TRAP 0xE51FF004u     /* ldr pc, [pc, #-4] */

/* 桩只有 12 字节（表项 stride = 12）：紧邻的下一个表项是 GetPendEvent(0x10040)。
 * 任何写槽的动作都**只能写 12 字节**，多写一个字就把邻居改坏了。 */
#define SLOT_BYTES 12u

/* 固件原始桩（ARM926 编码）。只在"上一次会话死在半路、槽里还留着我们的 trap、
 * 又没有可信的原始副本"时用来把槽救回可用状态——写成 NOP 会让这台机器在下次
 * 重启前所有应用的输入都失效。 */
static const uint32_t original_stub[3] = {
    0xE52D0004u,   /* push {r0}   */
    0xE52DE004u,   /* push {lr}   */
    0xEF01003Fu,   /* svc  0x1003F */
};

static uint32_t saved_code[3] __attribute__((aligned(4)));
static uint32_t trampoline[2] __attribute__((aligned(4)));
static int g_installed;

/* 槽是不是固件原桩。两种 push 编码都认（STMDB 形式 / STR 形式）。
 * 只校验第 2 个字（push {lr}）与第 3 个字的 svc 号——第 1 个字在已知的几种
 * 固件里编码不一致，多校验只会把能用的机器挡在外面。 */
static int slot_is_original_stub(void)
{
    const uint32_t *p = (const uint32_t *)PRIME_HOOK_TARGET;
    int push1 = (p[1] == 0xE92D4000u || p[1] == 0xE52DE004u ||
                 p[1] == 0xE92D4001u || p[1] == 0xE52D0004u);
    int svc   = (p[2] & 0x0F000000u) == 0x0F000000u &&
                (p[2] & 0x00FFFFFFu) == HP_FW_ID_GET_EVENT;
    return push1 && svc;
}

static int slot_is_our_trap(void)
{
    const uint32_t *p = (const uint32_t *)PRIME_HOOK_TARGET;
    return p[0] == SLOT_TRAP;
}

int prime_hook_install(prime_hook_fn cb)
{
    if (g_installed || !cb) return 0;

    if (slot_is_original_stub()) {
        prime_privileged_memcpy(saved_code, (const void *)PRIME_HOOK_TARGET, SLOT_BYTES);
    } else if (slot_is_our_trap()) {
        /* 上一次会话没走完退出流程（崩溃/断电）。把槽救回固件原桩，再按正常
         * 流程安装——否则"没有可信原始副本"会让这台机器永远装不上钩子。 */
        write_code((void *)PRIME_HOOK_TARGET, original_stub, SLOT_BYTES);
        prime_privileged_memcpy(saved_code, original_stub, SLOT_BYTES);
    } else {
        return 0;                       /* 不认识：不动固件 */
    }

    trampoline[0] = SLOT_TRAP;
    trampoline[1] = (uint32_t)(uintptr_t)cb;
    if (!write_code((void *)PRIME_HOOK_TARGET, trampoline, 8u)) {
        /* 刷不进内存：把槽按原样写回并拒绝安装。此时若直接返回，槽里已经
         * 是我们的 trap 而 g_installed 仍是 0，remove() 不会还原它。 */
        prime_privileged_memcpy((void *)PRIME_HOOK_TARGET, saved_code, SLOT_BYTES);
        return 0;
    }
    /* 回读是缓存命中，检测不了"只写进 cache"——所以真正的判据是 write_code
     * 的返回值，不是这次回读。回读只用来挡住写错地址这种低级错误。 */
    if (*(const uint32_t *)PRIME_HOOK_TARGET != SLOT_TRAP) return 0;
    if (*(const uint32_t *)(PRIME_HOOK_TARGET + 4u) != (uint32_t)(uintptr_t)cb) return 0;

    g_installed = 1;
    return 1;
}

void prime_hook_remove(void)
{
    if (!g_installed) return;
    /* 必须刷：不刷的话原桩只到 cache，内存里仍是 trap，而下一次槽调用
     * 正发生在映像被释放之后。 */
    write_code((void *)PRIME_HOOK_TARGET, saved_code, SLOT_BYTES);
    g_installed = 0;
}

int prime_hook_active(void)
{
    return g_installed;
}

/* 槽的原始 12 字节（3 个字；未安装时全 0）。装载器在覆盖旧映像前用它还原槽。 */
void prime_hook_saved_slot(uint32_t out[4])
{
    int i;
    for (i = 0; i < 3; ++i) out[i] = saved_code[i];
    out[3] = 0;
}
