/* fileapi —— 只演示"文件"这一类：每个返回值都判。
 * 裸文件名 = 应用目录里的文件。 */
#include <nbapp.h>
#define NAME "notes.txt"

void nb_main(void)
{
    void *f;
    int n, i;
    char buf[32];
    nb_cls(NB_WHITE);
    nb_text(6, 6, "fileapi", NB_BLACK);
    f = nb_open(NAME, "wb");                    /* 写 */
    if (!f) { nb_text(6, 30, "open for write FAILED", NB_RED); nb_delay(4000); return; }
    nb_write(f, "hello from nbapp\n", 17);
    nb_close(f);
    f = nb_open(NAME, "rb");                    /* 读回 */
    if (!f) { nb_text(6, 30, "open for read FAILED", NB_RED); nb_delay(4000); return; }
    n = nb_size(f);
    nb_printf_at(6, 30, NB_BLACK, "size: %d bytes", n);
    if (n > (int)sizeof buf - 1) n = (int)sizeof buf - 1;
    nb_read(f, buf, n);
    buf[n] = 0;
    nb_close(f);
    for (i = 0; i < n; ++i) if (buf[i] == '\n') buf[i] = '|';
    nb_printf_at(6, 50, NB_BLUE, "content: %s", buf);
    nb_text(6, 80, "bare names resolve to the app folder", NB_GREY);
    nb_delay(5000);
}
