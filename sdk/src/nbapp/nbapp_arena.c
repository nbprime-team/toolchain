/* nbl_arena.c -- the allocator an application gets instead of the firmware's.
 *
 * WHY THIS EXISTS AT ALL: the calculator's own heap both leaks and fragments
 * under repeated large allocations, and an application that calls it 130k
 * times to load an image is the worst case for it.  The arena below is taken
 * from the firmware exactly ONCE, at entry, and never returned -- every later
 * request is served from inside it, so the firmware's allocator sees one big
 * block per session instead of thousands of small ones.
 *
 * DESIGN (v0): boundary tags + first fit + coalescing, minimum block 64 bytes
 * so that the tags cannot dominate.  Deliberately no free lists per size yet:
 * one list is measurable, and the measurement is what tells us whether pools
 * are worth the code.  `stats()` reports the numbers that decision needs.
 *
 * NO GLOBALS, NO STRING LITERALS: the image has to be loadable at whatever
 * address the stub got, with no relocation pass, so it may not contain a
 * single absolute reference.  Everything lives in the caller's arena.
 */
#include "nbapp_arena.h"

#define NBL_ALIGN      8u
#define NBL_HDR        16u
#define NBL_MIN_BLOCK  64u          /* smallest payload we ever split off */
#define NBL_FREE_BIT   1u
#define NBL_SIZE_MASK  (~(uint32_t)(NBL_ALIGN - 1u))
#define NBL_TAG        0xB10C4B10u  /* 'BLOCK' -- catches wild pointers */

typedef struct blk {
    uint32_t size;      /* payload bytes; bit0 = free                    */
    uint32_t prev;      /* payload size of the block before this one     */
    uint32_t tag;
    uint32_t reserved;
} blk;

#define PAYLOAD(b)   ((void *)((uint8_t *)(b) + NBL_HDR))
#define BLKOF(p)     ((blk *)((uint8_t *)(p) - NBL_HDR))
#define NEXTOF(b)    ((blk *)((uint8_t *)PAYLOAD(b) + ((b)->size & NBL_SIZE_MASK)))
#define ISFREE(b)    (((b)->size & NBL_FREE_BIT) != 0)
#define SIZE(b)      ((b)->size & NBL_SIZE_MASK)
#define SET(b, sz, fr) ((b)->size = (sz) | ((fr) ? NBL_FREE_BIT : 0u))

static uint32_t align_up(uint32_t v) {
    return (v + (NBL_ALIGN - 1u)) & ~(uint32_t)(NBL_ALIGN - 1u);
}

static int in_arena(const nbl_ctx *ctx, const void *p) {
    const uint8_t *b = (const uint8_t *)p;
    return b >= ctx->arena && b < ctx->arena + ctx->arena_size;
}

static int sane(const nbl_ctx *ctx, const blk *b) {
    if (!in_arena(ctx, b)) return 0;
    if (b->tag != NBL_TAG) return 0;
    if (SIZE(b) == 0) return 0;
    if ((uint8_t *)NEXTOF(b) > ctx->arena + ctx->arena_size) return 0;
    return 1;
}

/* Every block records the payload size of the one before it, which is what
 * makes a backward merge O(1).  The invariant is easy to break: any operation
 * that changes a block's size must repair the record kept by its successor.
 * Missing it in ONE place is enough to walk into the middle of a live block --
 * which is how this allocator corrupted the shim's heap twice.  So every size
 * change goes through this one function. */
static void fix_successor_prev(nbl_ctx *ctx, blk *b) {
    blk *after = (blk *)((uint8_t *)PAYLOAD(b) + SIZE(b));
    if ((uint8_t *)after + NBL_HDR > ctx->arena + ctx->arena_size) return;
    if (after->tag != NBL_TAG) return;
    after->prev = SIZE(b);
}

/* merge b with the block that follows it, when that one is free and inside
 * the arena.  Boundary check first: the last block in the arena has no
 * successor, and reading past the end of a carved-out region is exactly the
 * kind of bug this whole file exists to avoid. */
static void coalesce_next(nbl_ctx *ctx, blk *b) {
    blk *n = NEXTOF(b);
    if ((uint8_t *)n + NBL_HDR > ctx->arena + ctx->arena_size) return;
    if (n->tag != NBL_TAG || !ISFREE(n)) return;
    SET(b, SIZE(b) + NBL_HDR + SIZE(n), 1);
    fix_successor_prev(ctx, b);
}

int nbl_arena_init(nbl_ctx *ctx, uint8_t *base, uint32_t size) {
    uint32_t span;
    blk *first;

    if (!ctx || !base) return NBL_E_ARG;
    if ((uintptr_t)base & (NBL_ALIGN - 1u)) return NBL_E_ARG;
    size &= NBL_SIZE_MASK;
    if (size < NBL_HDR + NBL_MIN_BLOCK) return NBL_E_ARG;

    ctx->arena = base;
    ctx->arena_size = size;
    ctx->used = 0;
    ctx->watermark = 0;
    ctx->allocs = 0;
    ctx->frees = 0;
    ctx->failures = 0;
    ctx->last_error = NBL_OK;

    first = (blk *)base;
    first->size = 0;
    first->prev = 0;
    first->tag = NBL_TAG;
    first->reserved = 0;
    span = size - NBL_HDR;
    SET(first, span, 1);
    return NBL_OK;
}

void *nbl_alloc(nbl_ctx *ctx, uint32_t bytes) {
    uint32_t want;
    blk *b;

    if (!ctx || !ctx->arena || bytes == 0) {
        if (ctx) { ctx->last_error = NBL_E_ARG; ctx->failures++; }
        return 0;
    }
    if (bytes > ctx->arena_size) {
        ctx->last_error = NBL_E_NOMEM; ctx->failures++;
        return 0;
    }
    want = align_up(bytes);

    /* BEST FIT, not first fit.  The tie/truetype loaders allocate thousands of
     * short-lived small blocks while a face is opened; with first-fit that
     * leaves the arena carpeted with free blocks that are all a little too
     * small, and later 400-byte requests failed while 1.4 MB was "free".
     * Best-fit keeps the big holes whole. */
    {
        blk *best = 0;
        uint32_t best_size = 0xFFFFFFFFu;
        blk *scan;
        for (scan = (blk *)ctx->arena; sane(ctx, scan); scan = NEXTOF(scan)) {
            if (!ISFREE(scan) || SIZE(scan) < want) continue;
            if (SIZE(scan) < best_size) { best_size = SIZE(scan); best = scan; }
        }
        b = best;
        if (!b) {
            ctx->last_error = NBL_E_NOMEM;
            ctx->failures++;
            return 0;
        }
    }

    {
        /* split only when the tail can hold a real block, otherwise hand the
         * whole thing over: a 8-byte remainder is worse than a wasted 8 bytes */
        if (SIZE(b) >= want + NBL_HDR + NBL_MIN_BLOCK) {
            blk *tail = (blk *)((uint8_t *)PAYLOAD(b) + want);
            tail->size = 0;
            tail->prev = want;
            tail->tag = NBL_TAG;
            tail->reserved = 0;
            SET(tail, SIZE(b) - want - NBL_HDR, 1);
            SET(b, want, 0);
            fix_successor_prev(ctx, tail);
        } else {
            SET(b, SIZE(b), 0);
        }
        ctx->used += SIZE(b);
        if (ctx->used > ctx->watermark) ctx->watermark = ctx->used;
        ctx->allocs++;
        ctx->last_error = NBL_OK;
        return PAYLOAD(b);
    }
}

int nbl_free(nbl_ctx *ctx, void *ptr) {
    blk *b, *prev;

    if (!ctx || !ptr) { if (ctx) ctx->last_error = NBL_E_ARG; return NBL_E_ARG; }
    b = BLKOF(ptr);
    if (!sane(ctx, b)) { ctx->last_error = NBL_E_BADMAGIC; return NBL_E_BADMAGIC; }
    if (ISFREE(b)) { ctx->last_error = NBL_E_DOUBLEFREE; return NBL_E_DOUBLEFREE; }

    ctx->used -= SIZE(b);
    ctx->frees++;
    SET(b, SIZE(b), 1);
    coalesce_next(ctx, b);

    /* and backwards: if the previous block is free, merge into it */
    if (b->prev) {
        prev = (blk *)((uint8_t *)b - NBL_HDR - b->prev);
        if (sane(ctx, prev) && ISFREE(prev)) {
            /* b is already marked free, so this merge cannot lose data: it
             * only extends the previous block over b's header and payload */
            SET(prev, SIZE(prev) + NBL_HDR + SIZE(b), 1);
            fix_successor_prev(ctx, prev);
            coalesce_next(ctx, prev);
        }
    }
    ctx->last_error = NBL_OK;
    return NBL_OK;
}

uint32_t nbl_usable(nbl_ctx *ctx, void *ptr) {
    blk *b;
    if (!ctx || !ptr) return 0;
    b = BLKOF(ptr);
    if (!sane(ctx, b)) return 0;
    return SIZE(b);
}

/* out: [used, watermark, allocs, frees, failures, arena_size,
 *       free_bytes, largest_free, blocks, free_blocks, frag_ppm, last_error] */
void nbl_stats(nbl_ctx *ctx, uint32_t *out, uint32_t out_words) {
    uint32_t vals[12];
    uint32_t free_bytes = 0, largest = 0, blocks = 0, free_blocks = 0;
    blk *b;

    if (!ctx || !out) return;
    if (ctx->arena) {
        for (b = (blk *)ctx->arena; sane(ctx, b); b = NEXTOF(b)) {
            blocks++;
            if (ISFREE(b)) {
                uint32_t s = SIZE(b);
                free_bytes += s;
                if (s > largest) largest = s;
                free_blocks++;
            }
        }
    }
    vals[0] = ctx->used;
    vals[1] = ctx->watermark;
    vals[2] = ctx->allocs;
    vals[3] = ctx->frees;
    vals[4] = ctx->failures;
    vals[5] = ctx->arena_size;
    vals[6] = free_bytes;
    vals[7] = largest;
    vals[8] = blocks;
    vals[9] = free_blocks;
    /* fragmentation: how much of the free space is NOT in the largest hole */
    vals[10] = (free_bytes && free_bytes > largest)
                   ? (uint32_t)(((uint64_t)(free_bytes - largest) * 1000000ull) / free_bytes)
                   : 0u;
    vals[11] = (uint32_t)ctx->last_error;

    for (uint32_t i = 0; i < out_words && i < 12u; ++i) out[i] = vals[i];
}
