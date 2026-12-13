# 工程笔记索引

这些是**研究记录**，不是使用文档。使用文档在 `toolchain/GUIDE.md`；每个仓库的
README 讲它自己。这里的文件回答"为什么是这样"，并且刻意保留了当时的失败与推翻，
因为它们比结论更能防止同一个坑再踩一次。

| 笔记 | 回答什么 | 性质 |
|---|---|---|
| [NOTES-native-input-predicament.md](NOTES-native-input-predicament.md) | 纯原生应用怎么拿到事件；为什么必须替换固件槽；退出重启的因果链（含 §十三 更正） | 当前结论 |
| [NOTES-resident-reboot.md](NOTES-resident-reboot.md) | 常驻桩为什么会重启：把"已证"与"未证"分开，六条假设排序，一个 60 秒判别实验 | 当前结论 + 未决问题 |
| [NOTES-invariants.md](NOTES-invariants.md) | 从 PrimeONS / prime-player 的源码学到的四条不变量（无 MMU 下的生命周期、退出、回调上下文） | 当前结论（§11 有更正） |
| [NOTES-migration.md](NOTES-migration.md) | 从 MicroPython / PPL 迁移到 nbapp 的对照与陷阱 | 当前结论 |
| [NOTES-firmware-services.md](NOTES-firmware-services.md) | 固件服务地址表（742 条，来自反汇编） | 数据 |
| [NOTES-firmware-signatures.md](NOTES-firmware-signatures.md) | 141 个服务的调用约定（反汇编恢复） | 数据 |
| [NOTES-firmware-fonts.md](NOTES-firmware-fonts.md) | 固件字体引擎的真实结构，以及为什么本 build 不能直接用它 | 研究记录 |
| [NOTES-primesans.md](NOTES-primesans.md) | Prime Sans 三份 TTF 的提取位置与可达性 | 研究记录 |
| [NOTES-nb-freetype.md](NOTES-nb-freetype.md) | 为什么把 FreeType 裁成一个独立模块 | 设计说明 |

完整的时间线（每次上机的现象、假设、结论、以及被推翻的结论）在
[`legacy/DELIVERY-2026-12.md`](../../../legacy/DELIVERY-2026-12.md)。
