/* time —— 只演示"时间"这一类：delay/millis。 */
#include <nbapp.h>

void nb_main(void)
{
    int i;
    nb_cls(NB_WHITE);
    nb_text(6, 6, "time", NB_BLACK);
    for (i = 1; i <= 5; ++i) {
        nb_printf_at(6, 30 + i * 20, NB_BLACK, "tick %d at %u ms", i, (unsigned)nb_millis());
        nb_delay(250);
    }
    nb_delay(2000);
}
