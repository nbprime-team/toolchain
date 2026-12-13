# 固件服务地址表（20250915-Backdoor）

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（LCD 已人工审查）**

> 生成工具：`primeshim/tools/fw_map.py`（从 `armfir.elf` + `PRIME_OS.ROM` 直接读出，不是抄的）
> 全量清单：`primeshim/build/fw/firmware-services.csv` —— **742 个服务**，含 id、桩地址、桩形态、veneer 目标、handler 地址、名字。

## 一、三级地址模型

同一个服务在固件里有三个地址，各有用途：

| 级 | 在哪 | 公式 | 谁用 |
|---|---|---|---|
| **1. SVC 桩** | 应用映像内（装于 `0x30600000`） | `0x307FBCAC + 12 × (id − 0x10000)` | **原生代码**：`svc <id>`，固件跳到桩 |
| **2. 指针表** | 1 MB OS ROM 内（`0x30000000`） | `0x3007F45C + 4 × (id − 0x10000)` | 没有 `svc` 能力的一方：Python 经 debug 设备按**地址**调用 |
| **3. handler** | OS ROM | 由第 2 级查出，范围 `0x30000000..0x300FFFFF` | 真正的实现 |

验证过的数字：

```
SVC 桩表      737 项（id 0x10000..0x102E5），每项 12 字节 = push{r0}; push{lr}; svc id
指针表        849 项（id 0x10000..0x103E2）指向 ROM 内地址；742 项有名字
桩形态        A 型 737 项（直接 svc stub） / B 型 5 项（分支 veneer，见下节）
```

**PrimeONS 的硬编码地址全部命中指针表**（8/8）：malloc/free/fopen/fread/fwrite/fclose/fseek/ftell
——它自己写的"读表 + 比对"逻辑，正是对第 2 级做的。这意味着**我们和它的地址模型完全一致**。

## 二、Backdoor 补丁：5 个文件 I/O 服务被改道

Backdoor 版与 Plain 版逐字节比对，只有 **609 字节**不同，其中 5 个桩从 A 型变成 B 型：

| id | 服务 | 桩地址 | 分支目标（映像内） | handler（ROM） |
|---|---|---|---|---|

| `0x100C9` | `_afopen` | `0x307FC618`→`B` | `0x006F2D64` | `0x3003C0E0` |
| `0x100CA` | `_fclose` | `0x307FC624`→`B` | `0x006F2DD8` | `0x3003C710` |
| `0x100D4` | `_fread` | `0x307FC69C`→`B` | `0x006F2DF8` | `0x3003CF04` |
| `0x100D7` | `_fwrite` | `0x307FC6C0`→`B` | `0x006F2E44` | `0x3003D108` |
| `0x1026F` | `__wfopen` | `0x307FD9E0`→`B` | `0x006F2CF0` | `0x3003C0E4` |

这五个目标是**插进映像 `0x6F2CEC..0x6F2F3C`（592 字节）的新代码**——在 Plain 版里那段地址是英文界面字符串。
所以"后门"的实质是：**把两个 open + fclose/fread/fwrite 换成自己的实现**，其余 737 个服务原封不动。

## 三、现有程序实际用到的服务

| id | 服务 | 谁在用 | 备注 |
|---|---|---|---|

| `0x10008` | `OSSleep` | nb_delay / 所有示例 | 延时；shim 用 nanosleep 实现，误差 +0.1% |
| `0x10037` | `lmalloc` | 装载器、nbapp arena | 整块内存；真机上会泄漏，所以我们只调一次 |
| `0x1003A` | `_lfree` | 装载器、nbapp arena | 配合上一行 |
| `0x1003F` | `GetEvent` | 事件钩子（cube3d/paint/keys） | **不能轮询**：只在固件分发路径里有效 |
| `0x1008D` | `GetActiveLCD` | hp_gfx 初始化 | 取 LCD 结构，拿帧缓冲指针 |
| `0x100C9` | `_afopen` | 装载器（读应用映像） | backdoor 版被改成分支 → 0x6F2D64 |
| `0x1026F` | `__wfopen` | 装载器、PrimeONS | backdoor 版被改成分支 → 0x6F2CF0 |
| `0x100CA` | `_fclose` | 同上 | → 0x6F2DD8 |
| `0x100D4` | `_fread` | 同上 | → 0x6F2DF8 |
| `0x100D7` | `_fwrite` | nb_log / PrimeONS | → 0x6F2E44 |
| `0x100CB` | `_filesize` | nb_size |  |
| `0x100CF` | `__fseek` | nb_seek / PrimeONS |  |
| `0x100D0` | `_ftell` | PrimeONS TELL |  |
| `0x102AC` | `DeviceIoControl` | debug 设备（PrimeONS NativeBridge） | 按设备分发；我们还没实现它背后的 debug 驱动 |

桩地址一律 `0x307FBCAC + 12×(id−0x10000)`，handler 地址查表，上表只列 id 与身份。

## 四、ROM 里没有 id 的裸函数（按绝对地址调用）

| 函数 | 地址 | 首字（验签用） | 用途 |
|---|---|---|---|
| `clean_line` | `0x3007E824` | `0xEE070F3A`（`mcr p15,0,r0,c7,c10,3`） | 写完代码刷数据 cache |
| `drain` | `0x3007E854` | `0xE3A00000` + `0xEE070F9A` | 写缓冲排空 |
| `invalidate_i` | `0x3007E7E4` | `0xE3A00000` + `0xEE070F15` | 失效指令 cache |

PrimeONS 也是靠这三个地址做 cache 维护的；我们的装载器装载镜像后同样调用它们，**调用前先验首字**。

## 五、已知缺口（下一个要补的）

- **调用约定（参数个数/类型）全部未知**：上表只能证明"这个 id 对应这个 handler"，
  不能证明"怎么调用它"。**不要把名字当签名**：参数个数/类型未知时调用会让机器重启。
- 只知道两个约定：`svc` 桩的帧（`push{r0}; push{lr}`）和 `GetEvent(ev)` 需要一个缓冲区指针。
- **键码/键名映射表**还没找到。固件里必然有（keymon 显示乱码就是缺它），大概率在 ROM 半区的常量表里。
