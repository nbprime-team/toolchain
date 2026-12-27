# fw —— 固件服务签名（自动初筛）

`firmware-signatures.csv` 是 **183 个「活服务但还没签名」** 的调用约定候选，
由 `toolchain/tools/fwsig.py` 从 `PRIME_OS.ROM` 反汇编自动推出来的。

## 它覆盖什么

- `primeshim/build/fw/firmware-services.csv` 里有 **742** 个固件 SVC 服务；
- 其中 **417** 个是空桩（`mov r0,#0; bx lr` 或 `bx lr`，见 `docs/FIRMWARE-SERVICES.md` §1）；
- 活的 **325** 个里，**142** 个已有签名（`docs/FIRMWARE-SIGNATURES.md`）；
- 本表是余下的 **183** 个的候选。

## 怎么生成

```sh
PATH=$PATH:$PWD/toolchain/armtc-tools \
python3 toolchain/tools/fwsig.py --todo --out toolchain/sdk/fw/firmware-signatures.csv
```

`--todo` 只对「非空桩 + 文档里没有」的服务出候选；不带 `--todo` 会对 742 个全跑一遍。

## 方法（与 `docs/FIRMWARE-SIGNATURES.md` 同一套）

- 从 handler 地址线性反汇编；**入口**上的无条件 `b`（纯 thunk）跟进去，函数体里的尾调用不跟（会把被调者的代码算成自己的参数）。
- 对 `r0..r3` 做 read-before-write：读之前没被写过的寄存器 = 参数。
- 参数被用作访存基址（`[rN…]`）= 指针（`ptr` 列）。
- `push {r0..r3}` 只在函数入口算「参数保护」，并靠 `sp` 偏移把 `ldr rX,[sp,#N]` 映射回参数（含第 5 个以后的栈参数）。
- `bl` 之后 `r0..r3` 视为被写（clobber）。

## 栏位

| 列 | 含义 |
|---|---|
| `svc_id` / `name` / `handler` | 与 `firmware-services.csv` 一致 |
| `args` | 候选参数寄存器（`r0..r3`，按寄存器号） |
| `ptr` | 其中被当访存基址（指针）的那些 |
| `nargs` | 候选参数个数（含从 `[sp,#N]` 推出的栈参数） |
| `flags` | `SPILL` = 入口 push 含 r0..r3（参数可能被转存，需人工看）；`COND` = 有条件分支（线性扫可能多/少算）；`BLn` = 调了 n 次子函数 |

## 可信度（校准）

把同一个分析器跑在 **已有签名** 的 142 条上，参数**个数**一致 **118/136（87%）**。
所以：

- 无 `SPILL`、`nargs <= 3` 的行大多是可信的；
- 带 `SPILL` / 大 `nargs`（图形类，很多栈参数）/ 带 `COND` 的行 **必须人工复核** 再用；
- 未在真机/模拟器上验证过 **任何** 一条。

判据同 `docs/PITFALLS.md`：**没把握的不要调**——参数个数不对的 svc 会把机器重启。
