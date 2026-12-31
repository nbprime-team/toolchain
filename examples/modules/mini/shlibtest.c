/* shlibtest -- the minimal shared-library test.
 *
 * libmath.nso is a separate file on the calculator; none of its code is linked
 * into this application.  Loading it at run time only works because the library
 * image has ZERO relocations and keeps no state of its own.
 */
#include <nbapp.h>
#include <nbapp_diag.h>

typedef struct {
    unsigned magic, api_version, code_size, bss_size, reloc_count, n_funcs;
    unsigned func[4];
} nbl_hdr;

#define NBL_MAGIC 0x314C424Eu          /* 'NBL1' */
#define HDR_SIZE  40

typedef int (*fn2)(int, int);
typedef int (*fnp)(int *);
typedef int (*fnv)(void);

/* Load one library. Returns the image base, or 0 with *why set to a reason. */
static void *load(const char *name, int *why, unsigned *func)
{
    nbl_hdr h;
    void *f;
    unsigned char *img;
    int i, n;

    *why = 0;
    f = nb_open(name, "rb");
    if (!f)                                       { *why = 1; return 0; }
    if (nb_read(f, &h, HDR_SIZE) != HDR_SIZE)     { nb_close(f); *why = 2; return 0; }
    if (h.magic != NBL_MAGIC)                     { nb_close(f); *why = 3; return 0; }
    if (h.reloc_count != 0)                       { nb_close(f); *why = 4; return 0; }
    if (h.api_version != 1)                       { nb_close(f); *why = 5; return 0; }
    if (h.n_funcs < 4 || h.code_size > 65536u)    { nb_close(f); *why = 6; return 0; }

    img = (unsigned char *)nb_alloc(h.code_size + h.bss_size);
    if (!img)                                     { nb_close(f); *why = 7; return 0; }
    n = nb_read(f, img, (int)h.code_size);
    nb_close(f);
    if (n != (int)h.code_size)                    { *why = 8; return 0; }

    for (i = 0; i < (int)h.bss_size; ++i)         /* the image has no .bss bytes */
        img[h.code_size + i] = 0;

    for (i = 0; i < 4; ++i)
        func[i] = h.func[i];

    /* Code was just written; without this the CPU can execute stale bytes at a
     * reused address.  Invisible in an emulator, fatal on hardware. */
    nb_flush_code(img, (int)(h.code_size + h.bss_size));
    return img;
}

void nb_main(void)
{
    void *a, *b;
    unsigned fa[4], fb[4];
    int why, counter = 0, y = 44;
    fn2 add, mul;
    fnp bump;
    fnv ver;

    nb_cls(NB_WHITE);
    nb_text(6, 6, "shared library test (NBL1)", NB_BLACK);
    nb_printf_at(6, 24, NB_GREY, "arena %u B free", nb_heap_size() - nb_heap_used());

    /* --- 1. load and use ------------------------------------------------ */
    a = load("libmath.nbl", &why, fa);
    nb_printf_at(6, y, a ? 0x1a7f37 : 0xC00000, "load            %s",
                 a ? "ok" : "FAIL"); y += 16;
    if (!a) {
        nb_printf_at(6, y, NB_RED, "reason %d (1=open 2=short 3=magic 4=reloc 5=version 6=size 7=heap 8=read)", why);
        nb_delay(8000);
        return;
    }

    add  = (fn2)(void *)((char *)a + fa[0]);
    mul  = (fn2)(void *)((char *)a + fa[1]);
    bump = (fnp)(void *)((char *)a + fa[2]);
    ver  = (fnv)(void *)((char *)a + fa[3]);

    nb_printf_at(6, y, NB_BLACK, "add(2,3)        %d", add(2, 3));       y += 16;
    nb_printf_at(6, y, NB_BLACK, "mul(7,6)        %d", mul(7, 6));       y += 16;
    nb_printf_at(6, y, NB_BLACK, "bump x2         %d %d", bump(&counter), bump(&counter)); y += 16;
    nb_printf_at(6, y, NB_BLACK, "api_version()   %d", ver());           y += 16;

    /* --- 2. a library we must refuse ------------------------------------ */
    why = 0;
    b = load("badver.nso", &why, fb);
    nb_printf_at(6, y, (!b && why == 5) ? 0x1a7f37 : 0xC00000,
                 "refuse api v2   %s (reason %d)", b ? "LOADED" : "refused", why); y += 16;

    /* --- 3. second independent instance --------------------------------- */
    why = 0;
    b = load("libmath.nbl", &why, fb);
    nb_printf_at(6, y, (b && b != a) ? 0x1a7f37 : 0xC00000,
                 "2nd instance    %s", (b && b != a) ? "distinct base" : "FAIL"); y += 16;
    if (b) {
        fn2 add2 = (fn2)(void *)((char *)b + fb[0]);
        int c2 = 100;
        fnp bump2 = (fnp)(void *)((char *)b + fb[2]);
        nb_printf_at(6, y, NB_GREY, "same call there %d, own counter %d", add2(40, 2), bump2(&c2));
        y += 16;
    }

    nb_printf_at(6, y + 8, NB_GREY, "heap after: %u B used", nb_heap_used());
    nb_text(6, 220, "0 relocations: the image is position independent", NB_GREY);
    nb_delay(8000);
}
