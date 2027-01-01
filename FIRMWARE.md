# 固件 20250915（后门版）

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（未人工审查）**

Nbprime 用的 HP Prime G1 `20250915` 固件镜像**不放仓库**（33 MB ×2），放在
**Release**：<https://github.com/nbprime-team/toolchain/releases/tag/firmware-20250915>

## 下载哪个

| 资产 | 是什么 |
|---|---|
| `20250915-backdoor.zip` | 20250915 + 后门，**不含** Upsilon。给 Nbprime（nbapp）用的标准镜像 |
| `20250915-backdoor-upsilon.zip` | 20250915 + 后门 + **Upsilon** 系统（自带文件管理器等） |
| `PRIME_APP-20250915-backdoor.DAT` | 第一项的 `PRIME_APP.DAT` 单文件（只想换这一个文件时用） |
| `PRIME_APP-20250915-backdoor-upsilon.DAT` | 第二项的 `PRIME_APP.DAT` 单文件 |
| `SHA256SUMS` | 上面四个的 sha256 |

zip 里是**完整一套**固件文件（`PRIME_APP.DAT`、`PRIME_MASTER.DAT`、`PRIME_OS.ROM`、
`release_info*.html`、`version_20250915`、`Prime_FW.md5`），整包交给
HP Connectivity Kit 更新固件。

## 怎么刷

1. 备份计算器（刷机会清数据）。
2. HP Connectivity Kit → 右键设备 → **更新固件** → 选这个目录。
3. 刷写时**别拔线、别断电**。中途断开会变砖。

> 只支持 **HP Prime G1**（V1 硬件 A / V2 硬件 C）的 `20250915` 固件；G2 不行，其他版本不行。

## 后门是什么

把 5 个文件 I/O 服务（`_afopen` / `__wfopen` / `_fclose` / `_fread` / `_fwrite`）的桩
改道到映像里新插的一段代码，其余 737 个服务原封不动。细节见
[`sdk/docs/FIRMWARE-SERVICES.md`](sdk/docs/FIRMWARE-SERVICES.md)。

## 校验

`Prime_FW.md5` 里 `PRIME_APP.DAT` 那一行已按补丁后的文件重算
（官方原版 `663d1f7e4d4279286387f9c29e688f78`；后门版 `891add12ecd7b4962c4b372cde4c9a9f`；
后门 + Upsilon 版 `1fe4ff3f91049f619bfa02c48b8ad77e`）。整包 sha256 见 Release 的 `SHA256SUMS`。

## 许可

固件版权归 HP；这里是**给拥有 HP Prime G1 的机主自用**的修改版镜像，不做商业用途。
后门补丁随 Nbprime 项目（MIT）。
