# toolchain/examples —— 一类 API 对一个例子

> 完整开发指南：[`GUIDE.md`](../GUIDE.md) ｜ 范例级应用在 `nb-package-index/examples/`
> 每个例子**只**演示 `nbapp.h` 的一组 API；全部自我超时；退出路径零 `free`。
> 需要触摸/整帧游戏/共享库的场景看右列"完整形态"。

| API 组（nbapp.h） | 例子 | 证明什么 | 完整形态在 |
|---|---|---|---|
| 图形原语 + 定位文字 | [`screen/`](screen/) | `cls pixel line fill frame circle fill_circle text printf_at` | `paint` |
| 行打印（PRINT 语义） | [`print/`](print/) | `print print_at print_color print_clear printf` | `graph` |
| 整帧渲染 | [`frame/`](frame/) | `fb present`（HUD 直接画屏幕不被覆盖） | `cube3d` `life` |
| 键盘轮询（零补丁） | [`input/`](input/) | `key wait_key_ms key_mask input_events` | `graph` |
| 触摸（事件钩子） | ——（走 `input`+指针说明） | 见 `nbpi` `paint`/`cube3d` | `paint` |
| 时间 | [`time/`](time/) | `delay millis` | 所有动画类 |
| 内存 | [`mem/`](mem/) | `alloc free heap_used/size/peak`、失败是正常返回 | —— |
| 文件 | [`fileapi/`](fileapi/) | `open read write size close`，返回值全判 | `nbhello`（读字体面） |
| 固件 BDF 字体 | [`fwfont/`](fwfont/) | `fwfont_attach_scan text_fw`，回落安全 | `fwfont`（nbpi/tools） |
| 共享库装载 | ——（见 `nbpi` `nbhello`） | `lib_open lib_entry lib_close` | `nbhello` `nbdash` |

## 跑一个

```bash
cd screen && make            # -> build/screen.hpappdir/
```
