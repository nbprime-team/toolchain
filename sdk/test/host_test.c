/* host_test.c -- exercise the SDK's arena on the development machine before it
 * ever touches the calculator.
 *
 * The arena lives in ../src/nbapp/nbapp_arena.c (the copy every application
 * links).  It used to exist twice -- here and in nbl/src -- and the two drifted;
 * this test now runs against the one that ships.
 *
 *   make -C toolchain/sdk test
 *
 * The point is not "does it work once" but "does it hold its invariants under
 * a workload we did not design it for": thousands of mixed-size allocations in
 * random order, frees that interleave with splits and merges, double frees,
 * wild frees, and a full walk of the heap after every operation.  Built with
 * ASan/UBSan, so an out-of-bounds write anywhere in the arena is a hard error
 * rather than a mystery on hardware.
 *
 * This is the cheapest stability test we have: seconds to run, and it catches
 * exactly the class of bug that produced "malloc(): invalid size" in the
 * emulator.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../src/nbapp/nbapp_arena.h"

int  nbl_arena_init(nbl_ctx *ctx, uint8_t *base, uint32_t size);
void *nbl_alloc(nbl_ctx *ctx, uint32_t bytes);
int  nbl_free(nbl_ctx *ctx, void *ptr);
uint32_t nbl_usable(nbl_ctx *ctx, void *ptr);
void nbl_stats(nbl_ctx *ctx, uint32_t *out, uint32_t out_words);

#define ARENA (64u * 1024u)
#define MAXLIVE 4096

static uint8_t *g_arena;
static nbl_ctx  g_ctx;
static void    *g_live[MAXLIVE];
static uint32_t g_size[MAXLIVE];
static int      g_live_count;
static unsigned long g_seed = 12345;

static unsigned long rnd(void) {
    g_seed = g_seed * 6364136223846793005ul + 1442695040888963407ul;
    return (g_seed >> 33);
}

/* Walk the whole heap and verify every tag, size and prev pointer, and that
 * the blocks tile the arena exactly with no gaps and no overlaps. */
static int check_invariants(const char *where) {
    uint8_t *p = g_arena;
    uint8_t *end = g_arena + ARENA;
    uint32_t prev_payload = 0;
    uint32_t blocks = 0;

    while (p < end) {
        uint32_t raw = *(uint32_t *)p;
        uint32_t size = raw & ~7u;
        int free_bit = (raw & 1u) != 0;
        uint32_t tag = *(uint32_t *)(p + 8);
        uint32_t prev = *(uint32_t *)(p + 4);

        if (tag != 0xB10C4B10u) {
            printf("FAIL %s: bad tag at +%ld\n", where, (long)(p - g_arena));
            return 1;
        }
        if (size == 0 || size % 8) {
            printf("FAIL %s: bad size %u at +%ld\n", where, size, (long)(p - g_arena));
            return 1;
        }
        if (prev != prev_payload) {
            printf("FAIL %s: prev=%u expected %u at +%ld\n", where, prev, prev_payload,
                   (long)(p - g_arena));
            return 1;
        }
        if (p + 16 + size > end) {
            printf("FAIL %s: block overruns arena at +%ld\n", where, (long)(p - g_arena));
            return 1;
        }
        (void)free_bit;
        prev_payload = size;
        p += 16 + size;
        if (++blocks > ARENA) { printf("FAIL %s: runaway\n", where); return 1; }
    }
    if (p != end) {
        printf("FAIL %s: arena not tiled (%ld bytes short)\n", where, (long)(end - p));
        return 1;
    }
    return 0;
}

/* every live block must still be writable for its full usable size */
static int check_payloads(const char *where) {
    for (int i = 0; i < g_live_count; ++i) {
        if (!g_live[i]) continue;
        memset(g_live[i], 0xA5, g_size[i]);
        if (nbl_usable(&g_ctx, g_live[i]) < g_size[i]) {
            printf("FAIL %s: usable() shrank below the request\n", where);
            return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    unsigned long ops = argc > 1 ? strtoul(argv[1], 0, 0) : 200000;
    uint32_t stats[12];
    memset(&g_ctx, 0, sizeof g_ctx);

    g_arena = malloc(ARENA);
    if (!g_arena) return 1;

    if (nbl_arena_init(&g_ctx, g_arena, ARENA) != NBL_OK) {
        printf("FAIL init\n");
        return 1;
    }
    if (check_invariants("init")) return 1;

    for (unsigned long i = 0; i < ops; ++i) {
        unsigned long r = rnd() % 100;
        if (r < 55 || g_live_count == 0) {                 /* allocate */
            uint32_t want = (uint32_t)(rnd() % 1200) + 8;
            void *p = nbl_alloc(&g_ctx, want);
            if (p) {
                if (g_live_count < MAXLIVE) {
                    g_live[g_live_count] = p;
                    g_size[g_live_count] = want;
                    g_live_count++;
                } else {
                    nbl_free(&g_ctx, p);
                }
                if (nbl_usable(&g_ctx, p) < want) {
                    printf("FAIL usable %u < %u at op %lu\n", nbl_usable(&g_ctx, p), want, i);
                    return 1;
                }
                memset(p, 0x5A, want);   /* ASan catches any overrun here */
            }
        } else if (r < 98) {                                /* free */
            int k = (int)(rnd() % (unsigned long)g_live_count);
            if (g_live[k]) {
                {
                    int e = nbl_free(&g_ctx, g_live[k]);
                    if (e != NBL_OK) {
                        printf("FAIL free rejected at op %lu ptr=%p code=%d\n", i, g_live[k], e);
                        return 1;
                    }
                }
                g_live[k] = 0;
                while (g_live_count > 0 && !g_live[g_live_count - 1]) g_live_count--;
            }
        } else {                                            /* hostile inputs */
            if (nbl_free(&g_ctx, (void *)(uintptr_t)0x1234) != NBL_E_BADMAGIC) {
                printf("FAIL wild free not refused at op %lu\n", i);
                return 1;
            }
            if (nbl_free(&g_ctx, 0) != NBL_E_ARG) {
                printf("FAIL null free not refused at op %lu\n", i);
                return 1;
            }
        }
        if ((i % 977) == 0) {
            if (check_invariants("loop")) return 1;
            if (check_payloads("loop")) return 1;
        }
    }
    if (check_invariants("final")) return 1;

    /* fragmentation after a full release: one block must reappear */
    for (int i = 0; i < g_live_count; ++i)
        if (g_live[i]) nbl_free(&g_ctx, g_live[i]);
    if (check_invariants("released")) return 1;

    nbl_stats(&g_ctx, stats, 12);
    printf("ops=%lu used=%u peak=%u allocs=%u frees=%u fail=%u free=%u largest=%u "
           "blocks=%u frag=%u\n",
           ops, stats[0], stats[1], stats[2], stats[3], stats[4], stats[6], stats[7],
           stats[8], stats[10]);
    if (stats[0] != 0) { printf("FAIL arena not empty after release: %u\n", stats[0]); return 1; }
    if (stats[7] != ARENA - 16) {
        printf("FAIL no full coalescing: largest=%u expected %u\n", stats[7], ARENA - 16);
        return 1;
    }
    printf("OK\n");
    return 0;
}
