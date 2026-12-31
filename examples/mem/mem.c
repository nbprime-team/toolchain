/* mem —— 只演示"内存"这一类：arena 分配/释放/水位/峰值。
 * 分配失败是正常返回值，不是异常。 */
#include <nbapp.h>
#include <nbapp_diag.h>
#define ROUNDS 200

void nb_main(void)
{
    void *blocks[16];
    int i, k, ok = 0, failed = 0;
    nb_cls(NB_WHITE);
    nb_text(6, 6, "mem", NB_BLACK);
    nb_printf_at(6, 26, NB_GREY, "arena: %u bytes", nb_heap_size());
    for (k = 0; k < ROUNDS; ++k) {
        for (i = 0; i < 16; ++i) {
            blocks[i] = nb_alloc(256);
            if (blocks[i]) ok++; else failed++;
        }
        for (i = 0; i < 16; ++i) if (blocks[i]) nb_free(blocks[i]);
    }
    nb_printf_at(6, 46, NB_BLACK, "requests: %d ok, %d failed", ok, failed);
    nb_printf_at(6, 64, NB_BLACK, "used:  %u", nb_heap_used());
    nb_printf_at(6, 82, NB_BLACK, "peak:  %u", nb_heap_peak());
    nb_printf_at(6, 108, NB_BLUE, "used after free: %u (合并生效)", nb_heap_used());
    nb_delay(5000);
}
