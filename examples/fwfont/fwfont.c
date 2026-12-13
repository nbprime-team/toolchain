/* fwfont —— 只演示"固件自带字体"这一类：运行时原地解析固件映像里的 BDF。
 * attach_scan/ready/height/width/text_fw。找不到自动回落内置 5x8。 */
#include <nbapp.h>

void nb_main(void)
{
    int have;
    nb_fwfont_attach_scan();
    have = nb_fwfont_ready();
    nb_cls(NB_WHITE);
    nb_text(6, 6, "fwfont", NB_GREY);
    nb_text(6, 22, have ? "firmware HP_mini, 1:1:" : "firmware font NOT found", have ? NB_GREY : NB_RED);
    if (have) {
        nb_text_fw(6, 42, "The quick brown fox 0123456789", NB_BLACK, 1);
        nb_text_fw(6, 84, "HP Prime", NB_RED, 3);
        nb_printf_at(6, 120, NB_GREY, "height %d px  width %d px", nb_fwfont_height(), nb_fwfont_width("0123456789"));
    }
    nb_delay(6000);
}
