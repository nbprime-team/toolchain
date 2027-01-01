# toolchain/examples —— 一类 API 一个例子

> 应用开发速查见 [`GUIDE.md`](../GUIDE.md)；完整应用源码在
> `nb-package-index/src/apps/`。每个例子只演示 `nbapp.h` 的一组 API，全部自我超时。

| API 组（nbapp.h） | 例子 | 演示 |
|---|---|---|
| 图形原语 + 定位文字 | [`screen/`](screen/) | `cls pixel line fill frame circle fill_circle text printf_at` |
| 行打印 | [`print/`](print/) | `print print_at print_color print_clear printf` |
| 整帧渲染 | [`frame/`](frame/) | `fb present` |
| 键盘轮询 | [`input/`](input/) | `key wait_key_ms key_mask input_events` |
| 时间 | [`time/`](time/) | `delay millis` |
| 内存 | [`mem/`](mem/) | `alloc free heap_used/size/peak`，失败是正常返回 |
| 文件 | [`fileapi/`](fileapi/) | `open read write size close`，返回值全判 |
| 固件 BDF 字体 | [`fwfont/`](fwfont/) | `fwfont_attach_scan text_fw`，回落安全 |
| 可装载模块 | [`modules/`](modules/) | `mini`（NBL1 样板）、`nbui`（NBL2 模块） |

共享库的规范用法（版本化头 + `nb_open_lib`）见
`nb-package-index/src/apps/scdemo/`。

## 跑一个

```bash
cd screen && make            # -> build/screen.hpappdir/
```
