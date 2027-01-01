# 输入钩子 ABI

> ⚠️ **AI 生成 / 辅助创作：DeepSeek V4.1 Flash（未人工审查）**

固件事件分发入口的钩子位置、事件结构、触摸/按键值。`nbapp` 已在 `HOOK := 1` 时
装好钩子；直接写模块或用 `hp_*` 时才需要按本文件操作。

## 钩子目标

固件入口 `0x307FBFA0` 处保存 16 字节；钩子写入 8 字节：

```text
e51ff004 <hook address>
```

即 `ldr pc, [pc, #-4]; .word hook_address`。写入使用固件的特权字节拷贝/缓存刷新例程
（`prime_hook_install()` / `prime_hook_remove()`）。退出前必须还原原始字节。

## 事件系统调用

钩子在 `R0` 收到事件指针后调用：

```asm
svc #0x1003f
```

事件结构 `ui_event_prime_s`：

```text
+0x04  event_type          uint32
+0x18  available_events    uint16
+0x1C  event[0]            12 字节记录
```

每条记录：

```text
+0x00  action/type         uint16
+0x04  validity field      uint16（可为零）
+0x06  x                   uint16
+0x08  y                   uint16
```

- 触摸动作：`1` 按下、`2` 移动、`8` 抬起；
- 键盘外层事件类型：`0x00100010`（按下）/ `0x00000020`（抬起）；
- **按键动作以 `words[7]`（`+0x1C`）为准**：`16` 按下 / `0x100000` 抬起；
  `+0x04` 随按下/抬起变化，不能只看它。

## 键值（HP Prime G1 实测）

| 键 | 扫描码 |
|---|---|
| ESC / ON | `0x01` / `0x83` |
| ← ↑ → ↓ | `0x02` / `0x03` / `0x04` / `0x05` |
| ENTER / BKSP / 空格 | `0x0D` / `0x0C` / `0x20` |
| Q / 7 | `0x51` |
| HELP / MENU / SYMB | `0x95` / `0x93` / `0x91` |

扫描码即 `words[8] >> 16`，与 `hp_input.h` 的 `HP_KEY_*` 一致。
