#ifndef NBAPP_ARENA_H
#define NBAPP_ARENA_H
#include <stdint.h>
#include <stddef.h>
typedef struct nbl_ctx {
    uint8_t *arena;
    uint32_t arena_size;
    uint32_t used;
    uint32_t watermark;
    uint32_t allocs;
    uint32_t frees;
    uint32_t failures;
    int32_t  last_error;
    uint32_t reserved[6];
} nbl_ctx;

enum { NBL_OK = 0, NBL_E_ARG = 1, NBL_E_NOMEM = 2, NBL_E_BADMAGIC = 3,
       NBL_E_DOUBLEFREE = 4, NBL_E_ABI = 5, NBL_E_STATE = 6 };
#endif
