/* screen —— 只演示"图形原数"这一类：屏幕上直接画。
 * cls/pixel/line/fill/frame/circle/fill_circle/text/printf_at。
 * 整帧渲染在 frame/；行打印在 print/；固件字休在 fwfont/(nbpi)。 */
#include <nbapp.h>

void nb_main(void)
{
    int i;
    nb_cls(NB_WHITE);
    for (i = 0; i < 12; ++i)                     /* 线 */
        nb_line(60, 120, 20 + i * 4, 20 + i * 6, NB_BLUE);
    nb_fill(140, 20, 60, 40, NB_YELLOW);          /* 矩形 */
    nb_frame(140, 70, 60, 40, NB_RED);
    nb_circle(250, 50, 28, NB_GREEN);              /* 圆 */
    nb_fill_circle(250, 120, 24, NB_RED);
    for (i = 0; i < 40; ++i)                      /* 点 */
        nb_pixel(20 + i * 7, 200, NB_BLACK);
    nb_text(6, 6, "screen", NB_BLACK);             /* 这组唯一的字休调用 */
    nb_printf_at(6, 220, NB_GREY, "w=%d h=%d", nb_screen_w(), nb_screen_h());
    nb_delay(5000);
}
