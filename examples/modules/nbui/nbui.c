/* nbui.c -- panels, buttons, rules and labels, painted by hand.
 *
 * Everything here is integer arithmetic on a 32bpp 0x00RRGGBB buffer.  There is
 * no half of a graphics library being borrowed: the module is loaded into an
 * application whose SDK it cannot call, so it owns its pixels and nothing else.
 *
 * The one dependency, text, comes in as a host table (see nbui.h).  That table
 * is the whole reason nbui can be said to "depend on the renderer" without either
 * module knowing the other's addresses: the application holds both offset
 * tables and hands nbui a function it can call.
 *
 * COLOUR: every fill blends by integer weight, so a panel over a coloured
 * background keeps the background's sheen instead of punching a hole in it.
 * Antialiased corners fall out of the same blend.
 */
#define NBUI_IMPLEMENTATION 1
#include "nbui.h"

/* ---- theme ------------------------------------------------------------- */
#define C_BG        0x00F2F4F7u
#define C_PANEL     0x00FFFFFFu
#define C_BORDER    0x00C9D2DBu
#define C_HEADER    0x002A4A6Bu
#define C_HEADER_HI 0x00385F85u
#define C_TEXT      0x00171A1Du
#define C_MUTED     0x00707C88u
#define C_ACCENT    0x001B6FB8u
#define C_BTN       0x00E8EEF4u
#define C_BTN_HI    0x00F7FAFCu
#define C_BTN_DOWN  0x00D3DFEAu
#define C_BTN_EDGE  0x00A9B6C2u

typedef struct {
    const nbui_host *host;
    nbui_surface     s;
    int              ready;
} nbui_state;

static nbui_state U;      /* module .bss, zeroed by the loader */

/* ================================================================ pixels == */

static void put(int x, int y, unsigned c)
{
    if (x < 0 || y < 0 || x >= U.s.w || y >= U.s.h) return;
    U.s.px[(unsigned)y * (unsigned)U.s.stride + (unsigned)x] = c;
}

static unsigned get(int x, int y)
{
    if (x < 0 || y < 0 || x >= U.s.w || y >= U.s.h) return C_BG;
    return U.s.px[(unsigned)y * (unsigned)U.s.stride + (unsigned)x];
}

/* mix `src` into `dst` by a/255 */
static unsigned mix(unsigned dst, unsigned src, unsigned a)
{
    unsigned dr, dg, db, sr, sg, sb;
    if (a == 0) return dst;
    if (a >= 255) return (dst & 0xFF000000u) | (src & 0x00FFFFFFu);
    dr = (dst >> 16) & 0xFFu; dg = (dst >> 8) & 0xFFu; db = dst & 0xFFu;
    sr = (src >> 16) & 0xFFu; sg = (src >> 8) & 0xFFu; sb = src & 0xFFu;
    dr = (dr * (255u - a) + sr * a) / 255u;
    dg = (dg * (255u - a) + sg * a) / 255u;
    db = (db * (255u - a) + sb * a) / 255u;
    return (dst & 0xFF000000u) | (dr << 16) | (dg << 8) | db;
}

static void fill(int x, int y, int w, int h, unsigned c)
{
    int i, j;
    for (j = y; j < y + h; ++j)
        for (i = x; i < x + w; ++i) put(i, j, c);
}

/* A rounded rectangle, radius r, blended into whatever is underneath.  The
 * inset per row comes from the circle equation in integers; a corner pixel is
 * blended by how far outside the arc it is, which is what makes the corner look
 * drawn rather than chipped. */
static void round_fill(int x, int y, int w, int h, int r, unsigned c)
{
    int j;
    if (r < 0) r = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    for (j = 0; j < h; ++j) {
        int inset = 0;
        if (j < r) {
            int dy = r - j - 1;
            /* largest dx with dx*dx + dy*dy <= r*r, scaled for antialiasing */
            int dx = 0;
            while ((dx + 1) * (dx + 1) + dy * dy <= r * r) ++dx;
            inset = r - dx - 1;
            if (inset < 0) inset = 0;
        } else if (j >= h - r) {
            int dy = j - (h - r);
            int dx = 0;
            while ((dx + 1) * (dx + 1) + dy * dy <= r * r) ++dx;
            inset = r - dx - 1;
            if (inset < 0) inset = 0;
        }
        if (inset) {
            /* the straggling couple of pixels get a partial blend */
            put(x + inset - 1, y + j, mix(get(x + inset - 1, y + j), c, 110));
            put(x + w - inset, y + j, mix(get(x + w - inset, y + j), c, 110));
        }
        {
            int i;
            for (i = x + inset; i < x + w - inset; ++i) put(i, y + j, c);
        }
    }
}

/* ================================================================ helpers == */

static int text_w(const char *s, int size)
{
    if (!U.host || !U.host->measure || !s) return 0;
    return (int)U.host->measure(U.host->ctx, s, size);
}

static void text(int x, int baseline, const char *s, int size, unsigned colour)
{
    if (!U.host || !U.host->draw || !s) return;
    U.host->draw(U.host->ctx, x, baseline, s, colour, size);
}

static int line_h(int size)
{
    if (!U.host || !U.host->line_height) return 12;
    return U.host->line_height(U.host->ctx, size);
}

/* ================================================================== API == */

int nbui_version(void)
{
    return NBUI_API_VERSION;
}

int nbui_init(const nbui_host *host)
{
    if (!host || !host->draw || !host->measure) return NBUI_E_ARG;
    U.host = host;
    U.ready = 0;
    return NBUI_OK;
}

int nbui_begin(const nbui_surface *s)
{
    if (!s || !s->px || s->w <= 0 || s->h <= 0 || !s->stride) return NBUI_E_ARG;
    U.s = *s;
    U.ready = 1;
    return NBUI_OK;
}

void nbui_end(void)
{
    U.ready = 0;
}

void nbui_rule(int x, int y, int w, unsigned colour)
{
    if (!U.ready) return;
    fill(x, y, w, 1, colour);
}

void nbui_panel(int x, int y, int w, int h, const char *title)
{
    int head;

    if (!U.ready || w < 8 || h < 8) return;
    head = title && *title ? line_h(NBUI_NORMAL) + 8 : 4;
    if (head > h) head = h;

    /* drop shadow: two rows of increasing blend under the panel */
    {
        int i;
        for (i = 0; i < w; ++i) {
            put(x + i, y + h, mix(get(x + i, y + h), 0x00303A44u, 40));
            put(x + i, y + h + 1, mix(get(x + i, y + h + 1), 0x00303A44u, 20));
        }
    }
    round_fill(x, y, w, h, 6, C_PANEL);

    /* header band, clipped to the rounded corners by drawing it inset */
    if (head > 6) {
        int j;
        for (j = 1; j < head; ++j) {
            int inset = 1;
            if (j < 5) inset = 6 - j;
            if (j >= head - 1) inset = 1;
            {
                int i;
                for (i = x + inset; i < x + w - inset; ++i) {
                    unsigned c = (j < 3) ? C_HEADER_HI : C_HEADER;
                    put(i, y + j, c);
                }
            }
        }
        if (title && *title)
            text(x + 9, y + head - 7, title, NBUI_NORMAL, 0x00FFFFFFu);
    }

    /* 1 px border, drawn as four lines so it never fights the header */
    nbui_rule(x + 1, y, w - 2, C_BORDER);
    nbui_rule(x + 1, y + h - 1, w - 2, C_BORDER);
    {
        int j;
        for (j = 1; j < h - 1; ++j) {
            put(x, y + j, C_BORDER);
            put(x + w - 1, y + j, C_BORDER);
        }
    }
    /* re-lay the header over the border's top-left/right pixels */
    if (head > 6) {
        int j;
        for (j = 1; j < head; ++j) {
            int inset = 1;
            if (j < 5) inset = 6 - j;
            if (j >= head - 1) inset = 1;
            {
                int i;
                for (i = x + inset; i < x + w - inset; ++i)
                    put(i, y + j, (j < 3) ? C_HEADER_HI : C_HEADER);
            }
        }
        if (title && *title)
            text(x + 9, y + head - 7, title, NBUI_NORMAL, 0x00FFFFFFu);
    }
}

void nbui_label(int x, int baseline, const char *s, int size, unsigned colour)
{
    if (!U.ready) return;
    text(x, baseline, s, size, colour);
}

void nbui_button(int x, int y, int w, int h, const char *label, int state)
{
    unsigned face = C_BTN, edge = C_BTN_EDGE, ink = C_TEXT;
    int tw, tx, ty, i;

    if (!U.ready || w < 8 || h < 8) return;

    if (state == NBUI_DOWN)      { face = C_BTN_DOWN; ink = 0x000000u; }
    else if (state == NBUI_FOCUS){ face = C_BTN_HI;   edge = C_ACCENT; ink = C_ACCENT; }

    /* a two-tone body: lighter across the top third, like every button ever */
    round_fill(x, y, w, h, 5, face);
    {
        int j;
        for (j = 1; j < h / 3 && j < h - 1; ++j) {
            int inset = 1;
            if (j < 5) inset = 5 - j;
            for (i = x + inset; i < x + w - inset; ++i)
                put(i, y + j, mix(get(i, y + j), 0x00FFFFFFu, 45));
        }
    }
    /* outline */
    {
        int j;
        nbui_rule(x + 2, y, w - 4, edge);
        nbui_rule(x + 2, y + h - 1, w - 4, edge);
        for (j = 1; j < h - 1; ++j) { put(x, y + j, edge); put(x + w - 1, y + j, edge); }
    }

    if (label && *label) {
        tw = text_w(label, NBUI_NORMAL);
        tx = x + (w - tw) / 2;
        if (tx < x + 4) tx = x + 4;
        ty = y + (h + line_h(NBUI_NORMAL) - 4) / 2;
        if (state == NBUI_DOWN) { tx += 1; ty += 1; }   /* pressed: text sinks */
        text(tx, ty, label, NBUI_NORMAL, ink);
    }
}

void nbui_field(int x, int y, int w, const char *key, const char *value)
{
    int kw, vw;

    if (!U.ready) return;
    if (key && *key) text(x, y, key, NBUI_NORMAL, C_MUTED);
    if (value && *value) {
        vw = text_w(value, NBUI_NORMAL);
        kw = (key && *key) ? text_w(key, NBUI_NORMAL) : 0;
        if (x + kw + 12 + vw < x + w)
            text(x + w - vw, y, value, NBUI_NORMAL, C_TEXT);
        else
            text(x, y + line_h(NBUI_NORMAL), value, NBUI_NORMAL, C_TEXT);
    }
    nbui_rule(x, y + 4, w, 0x00E6EBF0u);
}

/* A background fill is not in the API list; the caller clears the screen with
 * its own SDK call and nbui draws on top.  Keeping nbui from owning "clear the
 * screen" is what lets it be used inside a sub-rectangle. */
