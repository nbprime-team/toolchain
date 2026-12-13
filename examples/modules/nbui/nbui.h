/* nbui.h -- the ABI of nbui.nso, a small widget library that sits on nb-freetype.
 *
 * nbui is a DEPENDENT of the text renderer, and the dependency is explicit rather than
 * linked: nbui is another loaded module, so it cannot call the renderer's symbols
 * either.  What it gets instead is a host table, filled by the application with
 * the offsets it obtained from the nb-freetype module:
 *
 *     nbui_host h;
 *     h.draw    = <app trampoline that picks a face and calls nbfreetype_draw>;
 *     h.measure = <app trampoline that calls nbfreetype_measure>;
 *
 * This is the shape every module-to-module dependency has to take on a machine
 * with no dynamic linker, and it has a useful side effect: nbui has no opinion
 * about fonts at all.  Swap the host table for one that prints in the firmware
 * font and the same widgets keep working -- which is exactly what the
 * fallback path does when the renderer cannot load.
 *
 * Painting is nbui's own: rounded panels, buttons, rules, blended in integer
 * maths into the same 32bpp buffer the renderer draws into.  It borrows nothing from
 * the application but the pixel pointer.
 */
#ifndef NBUI_H
#define NBUI_H

#define NBUI_API_MAJOR 1
#define NBUI_API_MINOR 0
#define NBUI_API_VERSION ((NBUI_API_MAJOR << 16) | NBUI_API_MINOR)

/* Text size classes: the host maps these onto whatever real sizes it has.
 * A widget library that hard-codes 14 px is a widget library that cannot be
 * reused on a screen that is not 320x240. */
#define NBUI_SMALL  0
#define NBUI_NORMAL 1
#define NBUI_LARGE  2

enum {
    NBUI_FN_VERSION = 0,     /* int  version(void)                          */
    NBUI_FN_INIT,            /* int  init(const nbui_host*)                 */
    NBUI_FN_BEGIN,           /* int  begin(const nbui_surface*)             */
    NBUI_FN_PANEL,           /* void panel(x,y,w,h,const char *title)       */
    NBUI_FN_LABEL,           /* void label(x,baseline,s,size,colour)        */
    NBUI_FN_BUTTON,          /* void button(x,y,w,h,label,state)            */
    NBUI_FN_RULE,            /* void rule(x,y,w,colour)                     */
    NBUI_FN_FIELD,           /* void field(x,y,w,const char *k,const char *v) */
    NBUI_FN_END,             /* void end(void)                              */
    NBUI_FN_COUNT
};

enum {
    NBUI_OK = 0,
    NBUI_E_ARG = 1,
    NBUI_E_STATE = 2
};

/* Button states */
#define NBUI_UP      0
#define NBUI_DOWN    1
#define NBUI_FOCUS   2

typedef struct nbui_surface {
    unsigned *px;
    int w, h, stride;
} nbui_surface;

typedef struct nbui_host {
    void    *ctx;
    unsigned (*measure)(void *ctx, const char *utf8, int size);
    void     (*draw)(void *ctx, int x, int baseline, const char *utf8,
                     unsigned colour, int size);
    int      (*line_height)(void *ctx, int size);
    void    *(*alloc)(unsigned bytes);
    void     (*free)(void *p);
} nbui_host;

typedef struct nbui_api {
    int  (*version)(void);
    int  (*init)(const nbui_host *host);
    int  (*begin)(const nbui_surface *s);
    void (*panel)(int x, int y, int w, int h, const char *title);
    void (*label)(int x, int baseline, const char *s, int size, unsigned colour);
    void (*button)(int x, int y, int w, int h, const char *label, int state);
    void (*rule)(int x, int y, int w, unsigned colour);
    void (*field)(int x, int y, int w, const char *key, const char *value);
    void (*end)(void);
} nbui_api;

#if defined(NBUI_IMPLEMENTATION)
int  nbui_version(void);
int  nbui_init(const nbui_host *host);
int  nbui_begin(const nbui_surface *s);
void nbui_panel(int x, int y, int w, int h, const char *title);
void nbui_label(int x, int baseline, const char *s, int size, unsigned colour);
void nbui_button(int x, int y, int w, int h, const char *label, int state);
void nbui_rule(int x, int y, int w, unsigned colour);
void nbui_field(int x, int y, int w, const char *key, const char *value);
void nbui_end(void);
#endif

#endif /* NBUI_H */
