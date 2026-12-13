/* print —— 只演示"行打印"这一类：像 PPL 的 PRINT 一样逐行下移、到底换屏。
 * print/print_at/print_color/print_clear/printf。定位绘制在 screen/ 里。 */
#include <nbapp.h>

void nb_main(void)
{
    int i;
    nb_print_clear();
    nb_print_color(NB_BLACK);
    for (i = 1; i <= 6; ++i)
        nb_printf("line %d of the printer", i);
    nb_print_color(NB_GREY);
    nb_print("nb_print advances a line each call");
    nb_delay(5000);
}
