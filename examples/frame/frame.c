/* frame -- 整帧渲染（只演示一类函数：帧缓冲 + 上屏）。
 *
 * 适合 3D、游戏这类每帧整屏重画的程序：先画进自己的缓冲，再一次性上屏。
 */
#include <nbapp.h>

void nb_main(void)
{
    nb_color *fb = nb_fb();
    int x = 0, dir = 4, frames = 0, i;

    if (!fb) {
        nb_cls(NB_RED);
        nb_text(8, 8, "no framebuffer", NB_WHITE);
        nb_delay(2000);
        return;
    }

    for (;;) {
        /* 整帧：自己清、自己画 */
        for (i = 0; i < 320 * 240; ++i) fb[i] = 0x101820;

        for (i = 0; i < 24; ++i) {
            int y;
            for (y = 0; y < 24; ++y) {
                int px = x + i, py = 100 + y;
                if ((unsigned)px < 320u) fb[py * 320 + px] = 0x39C5BB;
            }
        }
        /* HUD 画进同一缓冲，最后一次性上屏（present 之后再画就会闪） */
        nb_printf_at(6, 6, 0xFFFFFF, "frame %d", frames);
        nb_printf_at(6, 220, 0x8B949E, "fb = %u bytes", (unsigned)(320u * 240u * 4u));
        nb_present();

        x += dir;
        if (x > 296 || x < 0) dir = -dir;
        frames++;
        if (frames > 150) break;             /* 约 2.5 秒后自己退出 */
        nb_delay(16);
    }
}
