/* nbapp_fwfont.c -- draw text with a font that ships inside the firmware image.
 *
 * The HP Prime application image contains a complete BDF bitmap font as plain
 * ASCII text (HP_mini, 6x8 cell, 226 glyphs).  Nothing is embedded in the
 * application and nothing is copied: the BDF text is parsed in place, out of
 * the firmware's own read-only image, which is always mapped because the
 * machine has no MMU.
 *
 * WHY NOT THE FIRMWARE'S OWN TEXT SERVICES: this build registers no font
 * objects (the id table 0x300DC98C sits in an unimaged RAM area and is never
 * filled), and the ROM text entry points dereference a state block that is not
 * present in the ROM image.  The UI's own face is TrueType ("Prime Sans")
 * rasterised by embedded FreeType behind vtable dispatch, which no evidence
 * shows is callable from an application.  Details: toolchain/sdk/notes/NOTES-firmware-fonts.md.
 *
 * The search is by CONTENT, not by address: we look for "STARTFONT" inside a
 * window of the image.  That keeps working if the font moves between builds,
 * and nb_fwfont_attach() simply reports failure if it is absent.
 */
#include <nbapp.h>
#include <hp_fwtable.h>
#include <string.h>

#define SCAN_START  0x005F0000u          /* image offset where it has been seen */
#define SCAN_END    0x00640000u          /* 320 KB window, well inside image    */

static const char *g_bdf;                /* "STARTFONT ..." or NULL */
static const char *g_end;                /* end of the usable text  */

static int match(const char *p, const char *pat, int n)
{
    int i;
    for (i = 0; i < n; ++i)
        if (p[i] != pat[i]) return 0;
    return 1;
}

static const char *find(const char *p, const char *end, const char *pat, int n)
{
    while (p + n <= end) {
        if (match(p, pat, n)) return p;
        ++p;
    }
    return 0;
}

static int num(const char **ps)
{
    const char *s = *ps;
    int v = 0, neg = 0;
    while (*s == ' ') ++s;
    if (*s == '-') { neg = 1; ++s; }
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); ++s; }
    *ps = s;
    return neg ? -v : v;
}

int nb_fwfont_attach(const char *bdf, unsigned span)
{
    const char *end;

    if (!bdf || !match(bdf, "STARTFONT", 9)) return 0;
    end = bdf + span;

    /* sanity: a real BDF for this firmware declares a font and has glyphs */
    if (!find(bdf, end, "\nFONT ", 6)) return 0;
    if (!find(bdf, end, "STARTCHAR ", 10)) return 0;

    g_bdf = bdf;
    g_end = end;
    return 1;
}

int nb_fwfont_attach_scan(void)
{
    const char *start = (const char *)(uintptr_t)HP_FW_IMAGE_BASE + SCAN_START;
    const char *end   = (const char *)(uintptr_t)HP_FW_IMAGE_BASE + SCAN_END;
    const char *hit;

    if (g_bdf) return 1;

    /* search by content: the font may move between firmware builds */
    hit = find(start, end, "STARTFONT", 9);
    if (!hit) return 0;
    return nb_fwfont_attach(hit, (unsigned)(end - hit));
}

int nb_fwfont_ready(void) { return g_bdf != 0; }

/* Per-glyph lookup: the BDF for a code point may sit anywhere in the file, so
 * this walks the glyph records.  A simple 256-entry cache keeps ordinary text
 * (few dozen distinct characters) from re-walking the file per character. */
#define CACHE 96
static struct { int code; const char *bitmap; int w, h, xo, yo, adv; } g_cache[CACHE];
static int g_cached;

static int glyph(int code, const char **bitmap, int *w, int *h, int *xo, int *yo, int *adv)
{
    const char *p;
    int i;

    for (i = 0; i < g_cached; ++i)
        if (g_cache[i].code == code) {
            *bitmap = g_cache[i].bitmap;
            *w = g_cache[i].w; *h = g_cache[i].h;
            *xo = g_cache[i].xo; *yo = g_cache[i].yo;
            *adv = g_cache[i].adv;
            return 1;
        }

    p = g_bdf;
    for (;;) {
        const char *sc = find(p, g_end, "STARTCHAR ", 10);
        const char *ec, *enc, *bbx, *dw, *bm, *q;
        int c;

        if (!sc) return 0;
        ec = find(sc, g_end, "ENDCHAR", 7);
        enc = find(sc, g_end, "ENCODING ", 9);
        bbx = find(sc, g_end, "BBX ", 4);
        dw = find(sc, g_end, "DWIDTH ", 7);
        bm = find(sc, g_end, "BITMAP\n", 7);
        if (!ec || !enc || !bbx || !dw || !bm) return 0;
        if (enc > ec || bbx > ec || dw > ec || bm > ec) { p = ec + 7; continue; }

        q = enc + 9; c = num(&q);
        if (c == code) {
            int W, H, XO, YO, ADV;
            q = bbx + 4; W = num(&q); H = num(&q); XO = num(&q); YO = num(&q);
            q = dw + 7; ADV = num(&q);

            *bitmap = bm + 7; *w = W; *h = H; *xo = XO; *yo = YO; *adv = ADV;
            if (g_cached < CACHE) {
                g_cache[g_cached].code = code;
                g_cache[g_cached].bitmap = *bitmap;
                g_cache[g_cached].w = W; g_cache[g_cached].h = H;
                g_cache[g_cached].xo = XO; g_cache[g_cached].yo = YO;
                g_cache[g_cached].adv = ADV;
                ++g_cached;
            }
            return 1;
        }
        p = ec + 7;
    }
}

int nb_fwfont_height(void) { return 8; }         /* HP_mini cell height */

int nb_fwfont_width(const char *s)
{
    int w = 0;
    for (; s && *s; ++s) {
        const char *bm; int gw, gh, xo, yo, adv;
        if (glyph((unsigned char)*s, &bm, &gw, &gh, &xo, &yo, &adv)) w += adv;
    }
    return w;
}

/* Draw `s` with the pen at (x, baseline).  scale 1 = native cell, 2..8 = whole
 * multiples (a magnification, not a resize: the glyphs stay square). */
int nb_text_fw(int x, int baseline, const char *s, nb_color c, int scale)
{
    int pen = x;

    if (scale < 1) scale = 1;
    if (!g_bdf) {                       /* no firmware font: use ours */
        nb_text(x, baseline - 8, s, c);
        return 6 * (int)strlen(s);      /* built-in cell is 5x8 plus spacing */
    }

    for (; *s; ++s) {
        const char *bm; int gw, gh, xo, yo, adv, row, col;

        if (!glyph((unsigned char)*s, &bm, &gw, &gh, &xo, &yo, &adv)) continue;
        for (row = 0; row < gh; ++row) {
            unsigned bits = 0;
            int nbytes = 0;
            const char *q = bm;

            while (*q && *q != '\n') {
                int v = 0, i;
                for (i = 0; i < 2; ++i) {
                    char ch = *q++;
                    int d = (ch <= '9') ? ch - '0' : ((ch | 32) - 'a' + 10);
                    v = (v << 4) | d;
                }
                bits = (bits << 8) | (unsigned)v;
                ++nbytes;
            }
            if (*q == '\n') ++q;
            bm = q;

            for (col = 0; col < gw && col < nbytes * 8; ++col) {
                int px, py;
                if (!((bits >> (nbytes * 8 - 1 - col)) & 1u)) continue;
                px = pen + xo + col * scale;
                py = baseline - (yo + gh) + row * scale;
                if (scale == 1)
                    nb_pixel(px, py, c);
                else
                    nb_fill(px, py, scale, scale, c);
            }
        }
        pen += adv * scale;
    }
    return pen - x;
}
