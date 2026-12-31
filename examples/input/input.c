/* input —— 只演示"键盘输入"这一类。
 *
 * 输入**必须装事件钩子**（本目录 Makefile 里 HOOK := 1）：不装钩子时
 * GetSysKeyState 在应用前台恒返回 0，按键完全没反应（见 GUIDE §6）。
 * 需要触摸的应用见 nb-package-index 的 paint/cube3d。 */
#include <nbapp.h>
#include <nbapp_diag.h>
#define LIMIT_MS 20000

/* 键名：扫描码来自 hp_input.h 的矩阵表（硬件验证） */
static const char *key_name(int k)
{
    switch (k) {
    case NB_KEY_ESC:  return "ESC";
    case NB_KEY_ON:   return "ON";
    case NB_KEY_LEFT: return "LEFT";
    case NB_KEY_UP:   return "UP";
    case NB_KEY_RIGHT:return "RIGHT";
    case NB_KEY_DOWN: return "DOWN";
    case NB_KEY_ENTER:return "ENTER";
    case NB_KEY_BACKSPACE: return "BACKSPACE";
    case NB_KEY_SPACE:return "SPACE";
    case NB_KEY_APPS: return "APPS";
    case NB_KEY_PLOT: return "PLOT";
    case NB_KEY_NUM:  return "NUM";
    case NB_KEY_VIEW: return "VIEW";
    case NB_KEY_MENU: return "MENU";
    case NB_KEY_SYMB: return "SYMB";
    case NB_KEY_HELP: return "HELP";
    case NB_KEY_SHIFT:return "SHIFT";
    case NB_KEY_ALPHA:return "ALPHA";
    case NB_KEY_CAS:  return "CAS";
    case NB_KEY_MINUS:return "MINUS";
    case NB_KEY_DOT:  return "DOT";
    default:          return "?";
    }
}

void nb_main(void)
{
    int last = NB_KEY_NONE, count = 0;
    for (;;) {
        int k = nb_key();
        if (k != NB_KEY_NONE) {
            last = k; count++;
            if (NB_KEY_IS_EXIT(k)) break;     /* Esc 或 ON 退出 */
        }
        nb_cls(NB_WHITE);
        nb_text(6, 6, "input", NB_BLACK);
        nb_text(6, 34, "press keys:", NB_GREY);
        nb_printf_at(6, 56, NB_BLACK, "code  0x%02x  (%d)", last, last);
        nb_text(6, 74, key_name(last), NB_BLUE);
        nb_printf_at(6, 94, NB_GREY, "count %d  events %u", count, (unsigned)nb_input_events());
        nb_printf_at(6, 112, NB_GREY, "mask  0x%08x", nb_key_mask());
        nb_text(6, 134, "ESC or ON leaves; 20 s timeout", NB_GREY);
        if (nb_millis() > LIMIT_MS) break;   /* 自我超时 */
        nb_delay(30);
    }
}
