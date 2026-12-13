# Firmware service calling conventions (recovered by disassembling the ROM)

> Companion to `toolchain/sdk/docs/FIRMWARE-SERVICES.md` / `primeshim/build/fw/firmware-services.csv`.
> Everything below comes from **disassembling the 20250915-Backdoor images**, not from headers or names.
> Where the evidence is thin the row says `unknown` / `low` — **do not call a service whose row is `unknown`.**
>
> *Housekeeping (2026-11-28 22:0x):* while this file was being written, `docs/` was re-cloned from
> `github.com/nbprime-team/docs` and the untracked files `FIRMWARE-SERVICES.md`, `primeshim/NOTES-fidelity.md`,
> `toolchain/sdk/docs/PITFALLS.md`, `toolchain/sdk/docs/MODULE-ABI.md` and `firmware-services.csv` disappeared. `firmware-services.csv`
> was regenerated with `primeshim/tools/fw_map.py` (identical content, 742 rows); `FIRMWARE-SERVICES.md` was
> **not** restored, so the one-line pointer to this document still has to be appended to it when it comes back:
> `> 各服务的**调用约定**（参数个数/类型/返回值）见 docs/FIRMWARE-SIGNATURES.md —— 反汇编恢复，141 个服务。`

## Method

For every service the handler address is taken from the ROM pointer table
(`handler(id) = *(u32*)(0x3007F45C + 4*(id-0x10000))`, ROM is flat at `0x30000000`), the handler is
disassembled, and the signature is read off the code with three rules: (a) a register that is **read
before it is written** is a parameter, in `r0..r3` order; (b) a parameter that is **dereferenced**
(`ldr/ldrb/ldrh [rX]`, `str/strh [rX]`) is a pointer/handle, one that is only compared/multiplied/shifted
is a scalar; (c) a `bl` clobbers `r0`, so `cmp r0,#…` after a call is *not* evidence of an argument.
Two extra patterns matter on this firmware: prologues such as `push {r0,r1,r2,r3,…}` spill the argument
registers, so a parameter that is "never read" may be reloaded later with `ldr rX,[sp,#N]`
(e.g. `WriteString` uses `r1` only through `[sp,#88]`), and wrappers read **caller stack words**
(`ldr r3,[sp,#8]` after `push {r3,lr}` = 5th argument, `ldm` off `sp+frame` = args 5,6,7,…).

Two checks were run on all 742 rows: a read-before-write scan for `r0..r3`, and a check for
`push {r0..r3}` prologues (stack-spill risk). Rows marked `high` were additionally read instruction by
instruction, including the stack-argument slots and the epilogue that produces `r0`.

Three invariants fall out of the code and are used throughout the table:

* **Argument/return convention is plain AAPCS**: `r0..r3`, then stack words at `[sp+0],[sp+4],…` on entry,
  result in `r0`. Handlers that read stack arguments (e.g. `DrawLine`, `DeviceIoControl`, `_BitBlt`) index
  them from the *caller's* frame, which means the `svc` dispatcher removes the stub's
  `push {r0}; push {lr}` frame before entering the handler — so `svc id` and a direct call to
  `handler(id)` see identical arguments.
* **Handles are tagged structs**: `[handle+0]` is a type word — `0x100` = thread, `0x200` = semaphore,
  `0x201` = event — and every thread/sync entry point starts with `ldr r0,[r4]; cmp r0,#tag`. A wrong tag
  returns error **110 (0x6E)** through `OSSetLastError` plus a BOOL-ish `0`/`120` in `r0`; other codes seen:
  `42` (priority out of range), `43` (no free thread slot), `102`/`103` (thread create failures),
  `140` (semaphore still has waiters). This protects you from a *wrong* handle value only if the pointer is
  readable — a garbage **pointer** still faults on the `ldr`.
* **Nearly 60 % of the table is dead**: 417 of the 742 handlers are four-byte stubs — `261 × (mov r0,#0; bx lr)`
  and `156 × (bx lr)` — clustered at `0x3007AB08…0x3007BFFC` (widgets, DB, IME, audio, clipboard, voice).
  The classic "SDKLIB" control API is simply not implemented in this build; calling it does nothing.

## Disassembly recipe

```sh
export PATH=$PATH:$PWD/toolchain/armtc-tools
# handler address of a service id (pointer table, ROM file offset == guest address - 0x30000000)
python3 -c "import struct;r=open('primeshim/firmware/20250915/PRIME_OS.ROM','rb').read();\
print(hex(struct.unpack_from('<I',r,0x7F45C+4*(0x10037-0x10000))[0]))"     # -> 0x30003A1C
# flat ROM, no ELF header:
arm-none-eabi-objdump -D -b binary -m arm --adjust-vma=0x30000000 \
    --start-address=0x30003A1C --stop-address=0x30003A60 \
    primeshim/firmware/20250915/PRIME_OS.ROM
# code patched into the *application* image (the 5 backdoor stubs branch here), vaddr = image offset + 0x30600000:
arm-none-eabi-objdump -D -m arm --start-address=0x30CF2CEC --stop-address=0x30CF2F80 \
    primeshim/firmware/20250915/armfir.elf
```

Notes that cost time to learn: handlers are frequently a two-instruction tail branch
(`b 0x30003xxx`) or `push{...}; bl wrapper`; follow them (`lmalloc` itself is only `b 0x3000356C`).
`objdump -D` on the ELF uses section offsets, on the ROM the file offset is the address, so the two need
different commands for the same guest address.

## Coverage

141 services recovered below (107 `high`, 32 `medium`, 2 `low`), grouped by use. `handler` is the pointer-table entry; `args` lists the register/stack arguments in order; `return` is what the handler leaves in `r0`. Convention used in the `return` column: `void` = `r0` on exit is a leftover scalar/state and not a usable result, `noreturn` = the handler does not come back, `unknown` = the exit path was not resolvable.

## 1. The 16 required services

| svc_id | name | handler | args | return | confidence | evidence |
|---|---|---|---|---|---|---|
| `0x10008` | SDKLIB_OSSleep | `0x30001D18` | `(int ticks)` | void | high | only r0 read, saved to r4; strh r4,[cur_thread+0x1E] then tail-call scheduler |
| `0x10037` | SDKLIB_lmalloc | `0x30003A1C` | `(unsigned bytes)` | void * | high | only r0 read; size+3 &~3, min 16; r0 = block+8; NULL if size==0 |
| `0x10038` | SDKLIB_lcalloc | `0x30003A20` | `(unsigned n, unsigned size)` | void * | high | mul r5,r0,r1 read as n*size, zero-filled |
| `0x10039` | SDKLIB_lrealloc | `0x30003A24` | `(void *p, unsigned size)` | void * | high | r0 old block, r1 new size; size==0 -> free, p==0 -> lmalloc |
| `0x1003A` | SDKLIB__lfree | `0x30003A28` | `(void *p)` | void | high | r0 deref'd at [r0-4] (block header); no other reg read |
| `0x1003F` | SDKLIB_GetEvent | `0x300365DC` | `(EVENT *ev)` | int (blocks) | high | r0 deref'd (str [r4+4],[r4+8],[r4+12],[r4+0x14]); loops until r6!=0 |
| `0x1008D` | SDKLIB_GetActiveLCD | `0x3002A40C` | `()` | LCD * | high | 3 insns: ldr;ldr [r0+8];ldr [r0+8]; no register read |
| `0x100C9` | SDKLIB__afopen | `0x3003C0E0` | `(const char *path, const char *mode)` | FILE * | high | r0 ldrb scanned, r1 ldrb (mode flags); r2/r3 unused |
| `0x1026F` | SDKLIB___wfopen | `0x3003C0E4` | `(const u16 *path, const u16 *mode)` | FILE * | high | r0/r1 both ldrh-scanned (UTF-16), r1 -> mode parser 0x3003BF3C |
| `0x100CA` | SDKLIB__fclose | `0x3003C710` | `(FILE *f)` | int (0/-1) | high | r0 deref'd [r4+0x28]=fd; r1-r3 unused |
| `0x100D4` | SDKLIB__fread | `0x3003CF04` | `(void *buf, size_t size, size_t nmemb, FILE *f)` | size_t | high | mul r1*r2 = bytes, r3 deref'd [r3+0x28]; result/bysize via __aeabi_uidiv |
| `0x100D7` | SDKLIB__fwrite | `0x3003D108` | `(const void *buf, size_t size, size_t nmemb, FILE *f)` | size_t | high | same shape as fread: mul r1*r2, r3 = FILE*, uidiv at exit |
| `0x100CB` | SDKLIB__filesize | `0x3003C7B0` | `(FILE *f)` | int (bytes) | high | r0 deref'd [r7+0x28], returns r0=size |
| `0x100CF` | SDKLIB___fseek | `0x3003CABC` | `(FILE *f, int offset, int whence)` | int (0/-1) | high | r0 deref'd, r1/r2 -> fseek core 0x3005330C; only 32-bit offset |
| `0x100D0` | SDKLIB__ftell | `0x3003CB60` | `(FILE *f)` | int (pos) | high | r0 deref'd [r7+0x28] -> ftell core 0x30053434 |
| `0x102AC` | SDKLIB_DeviceIoControl | `0x3001DC28` | `(HANDLE h, u32 ioctl, void *in, u32 inSize, void *out, u32 outSize, u32 *ret, void *ovl)` | int (bool) | high | r0..r3 + 4 stack words (ldr [sp,#48..60]); *arg7=0 first; Win32 shape |

## 2. Threads and synchronisation

| svc_id | name | handler | args | return | confidence | evidence |
|---|---|---|---|---|---|---|
| `0x10000` | SDKLIB_OSCreateThread | `0x3000170C` | `(u32 a0, u32 a1, u32 stackSize, u32 flags)` | THREAD * | medium | r0->[t+0x18] & initial stack slot; r1 eaten by stub 0x30003084 (returns 0x80000000); r2 clamped>=4096; r3 bit0=suspend |
| `0x10001` | SDKLIB_OSTerminateThread | `0x30001554` | `(THREAD *t, int exitCode)` | int (0/-1) | high | r0 deref'd, tag==0x100; r1 stored [t+12]; 110=bad handle |
| `0x10002` | SDKLIB_OSSetThreadPriority | `0x30001280` | `(THREAD *t, int priority)` | int | high | r0 deref'd tag 0x100, r1 cmp #63 -> err 42, indexed 64-entry table |
| `0x10003` | SDKLIB_OSGetThreadPriority | `0x30001C44` | `(THREAD *t)` | int | high | r0 deref'd; returns ldrh [t+0x22]; 120 on bad handle |
| `0x10004` | SDKLIB_OSSuspendThread | `0x30001C80` | `(THREAD *t)` | int | high | r0 deref'd tag 0x100; r1-r3 unused |
| `0x10005` | SDKLIB_OSResumeThread | `0x300011B0` | `(THREAD *t)` | int | high | r0 deref'd; clears state bit 8 ([t+0x20]) |
| `0x10006` | SDKLIB_OSWakeUpThread | `0x30001DAC` | `(THREAD *t)` | int | high | r0 deref'd; clears wake field [t+0x1E] |
| `0x10007` | SDKLIB_OSExitThread | `0x300016C0` | `(int exitCode)` | noreturn | high | r1=r0 then r0=current thread; tail b OSTerminateThread |
| `0x10009` | SDKLIB_OSCreateSemaphore | `0x300020A0` | `(int initialCount)` | SEM * | high | r0 -> strh [s+8]; allocates 20 bytes, tag 0x200 |
| `0x1000A` | SDKLIB_OSWaitForSemaphore | `0x30002104` | `(SEM *s, int timeout)` | int | high | r0 deref'd tag 0x200; r1 -> strh [thread+0x1E] = wait value |
| `0x1000B` | SDKLIB_OSReleaseSemaphore | `0x30002244` | `(SEM *s)` | int | high | r0 deref'd only; 0 ok / 140 while waiters |
| `0x1000C` | SDKLIB_OSCloseSemaphore | `0x30002370` | `(SEM *s)` | int | high | r0 deref'd only; 0 ok / 140 |
| `0x1000D` | SDKLIB_OSCreateEvent | `0x300023DC` | `(int a0, int a1)` | EVENT * | medium | r7=r0 -> [e+8], r6=r1 -> [e+4]; both stored, tag 0x201 |
| `0x1000E` | SDKLIB_OSWaitForEvent | `0x30002444` | `(EVENT *e, int timeout)` | int | high | r0 deref'd tag 0x201; r1 timeout |
| `0x1000F` | SDKLIB_OSSetEvent | `0x300025A0` | `(EVENT *e)` | int | high | r0 deref'd tag 0x201 only |
| `0x10010` | SDKLIB_OSResetEvent | `0x300026C4` | `(EVENT *e)` | int | high | r0 deref'd tag 0x201 only |
| `0x10011` | SDKLIB_OSCloseEvent | `0x30002710` | `(EVENT *e)` | int | high | r0 deref'd tag 0x201 only |
| `0x10012` | SDKLIB_OSInitCriticalSection | `0x30002780` | `(CRITSEC *cs)` | void | high | r0 = caller buffer, memset 20 bytes + tag; returns nothing |
| `0x10013` | SDKLIB_OSEnterCriticalSection | `0x300027B0` | `(CRITSEC *cs)` | void | high | r0 only; recursive count [cs+8], owner [cs+4] from current thread |
| `0x10014` | SDKLIB_OSLeaveCriticalSection | `0x30002884` | `(CRITSEC *cs)` | void | high | r0 only; decrements [cs+8] |
| `0x10015` | SDKLIB_OSDeleteCriticalSection | `0x300029A0` | `(CRITSEC *cs)` | void | medium | r0 only (one block of code); no r1-r3 read before write |
| `0x10016` | SDKLIB_OSSetLastError | `0x3000317C` | `(int err)` | void | high | r0 -> [global] only |
| `0x10017` | SDKLIB_OSGetLastError | `0x300031A8` | `()` | int | high | reads one global, bx lr |

## 3. Keyboard / event services

| svc_id | name | handler | args | return | confidence | evidence |
|---|---|---|---|---|---|---|
| `0x10033` | SDKLIB_SetSysKeyState | `0x30009D1C` | `(const u16 state[2])` | void | high | r0 deref'd: ldrh [r0] and [r0+2] copied to a global; leaf |
| `0x10034` | SDKLIB_GetSysKeyState | `0x30009D34` | `(u16 out[2])` | void | high | r0 deref'd: two strh [r0]/[r0+2] from global; leaf |
| `0x1004B` | SDKLIB_TestKeyEvent | `0x300369A4` | `(EVENT *ev)` | int (1=event, 0=idle) | high | r0 deref'd (str [r4+4],[r4+8]); returns mov r0,#1 / #0 |
| `0x1003E` | SDKLIB_PutSystemEvent | `0x30036268` | `(const EVENT *ev)` | void | high | r0 deref'd ldr [r0+4] = type; only r0 read |
| `0x10043` | SDKLIB_PutEvent | `0x300368D8` | `(const EVENT *ev)` | void | high | r0 deref'd [r0+4]; returns early if type==0 |
| `0x10044` | SDKLIB_PutEventExt | `0x3003695C` | `(int type, int p1, int p2)` | void | high | 3 scalars staged into a 124-byte local event then PutEvent |
| `0x10041` | SDKLIB_SetEventType | `0x300368A8` | `(int type)` | int (old type) | high | tst r0,#32 then [global]=r0; returns previous |
| `0x10042` | SDKLIB_GetEventType | `0x300368CC` | `()` | int | medium | one global load, bx lr |
| `0x10045` | SDKLIB_GetLastEvent | `0x3003699C` | `()` | int | high | mov r0,#0; bx lr (stub) |
| `0x10046` | SDKLIB_TestPendEvent | `0x3003650C` | `(EVENT *ev)` | int | high | r0 = destination, memcpy from pend queue; r1-r3 unused |
| `0x10040` | SDKLIB_GetPendEvent | `0x30036498` | `(EVENT *ev)` | int | high | r0 destination pointer only |
| `0x1003B` | SDKLIB_GetPenEvent | `0x30036118` | `(EVENT *ev)` | int | high | r0 destination pointer only |
| `0x1003C` | SDKLIB_CheckPenEvent | `0x30036224` | `()` | int | medium | no argument register read |
| `0x1003D` | SDKLIB_ClearPenEvent | `0x30036254` | `()` | void | medium | no argument register read |
| `0x10047` | SDKLIB_ClearPendEvent | `0x30036A90` | `()` | void | medium | no argument register read |
| `0x10048` | SDKLIB_ClearPenState | `0x30036AB0` | `()` | void | medium | no argument register read |
| `0x1004A` | SDKLIB_ClearAllEvents | `0x30036AD0` | `()` | void | medium | no argument register read |

## 4. LCD and graphics

| svc_id | name | handler | args | return | confidence | evidence |
|---|---|---|---|---|---|---|
| `0x10084` | SDKLIB_GetRealLCD | `0x3002A41C` | `()` | LCD * | high | ldr;[+8];[+0];bx lr, no args |
| `0x1008B` | SDKLIB_SetActiveLCD | `0x3002A3C4` | `(LCD *lcd)` | LCD * (previous) | high | r0 cmp #0, strne [cur+8]; returns old pointer |
| `0x1008C` | SDKLIB_SetRealLCD | `0x3002A3E0` | `(LCD *lcd)` | LCD * (previous) | high | same shape as SetActiveLCD |
| `0x10087` | SDKLIB_CreateVirtualLCD | `0x3002A654` | `(int width, int height, int strideHint)` | LCD * | medium | r2 clamped >= 4*width; size = stride*height+276 via lcalloc |
| `0x10088` | SDKLIB_DeleteVirtualLCD | `0x3002A1A0` | `(LCD *lcd)` | void | medium | r0 cmp #0 then free path |
| `0x10090` | SDKLIB_DeleteLCD | `0x3002A534` | `(LCD *lcd)` | int | medium | r0 cmp #0; tag check then free |
| `0x1006F` | SDKLIB_GetPixel | `0x30030078` | `(short x, short y)` | int (color) | medium | r0/r1 both scaled lsl#16 (16-bit coords); no stack arg |
| `0x10070` | SDKLIB_SetPixel | `0x3003011C` | `(short x, short y, int color)` | void | medium | r0/r1 coords, r2 color; no stack arg |
| `0x10071` | SDKLIB_GetImage | `0x3002EBC0` | `(short x0, short y0, short x1, short y1, GRAPHIC *dst)` | size_t | high | w=r2-r0+1,h=r3-r1+1; 5th arg from [sp,#32] deref'd |
| `0x10072` | SDKLIB_PutImage | `0x3002ED80` | `(short x, short y, GRAPHIC *src, u16 flags)` | void | high | r2 deref'd (ldrsh [r2+2]); r0/r1 coords, r3 flags |
| `0x10073` | SDKLIB_SetDrawArea | `0x3002E6A4` | `(short x0, short y0, short x1, short y1)` | void | high | 4 scalars range-checked vs 0..239 |
| `0x10074` | SDKLIB_GetDrawArea | `0x3002E708` | `(short *x0, short *y0, short *x1, short *y1)` | void | high | 4 pointers, one strh each ([r0],[r1],[r2],[r3]) |
| `0x10075` | SDKLIB_DrawLine | `0x3003024C` | `(short x0, short y0, short x1, short y1, u32 flags)` | void | high | 5th arg read from [sp,#8]; forwarded as callee arg5 |
| `0x10076` | SDKLIB_DrawRect | `0x30030268` | `(short x0, short y0, short x1, short y1, u32 flags)` | void | high | identical wrapper to DrawLine |
| `0x10077` | SDKLIB_FillRect | `0x300302B8` | `(short x0, short y0, short x1, short y1, u32 flags)` | void | high | identical wrapper shape |
| `0x10078` | SDKLIB_DrawRoundRect | `0x30030284` | `(short x0, short y0, short x1, short y1, u32 a5, u32 a6, u32 a7)` | void | medium | prologue ldm 3 caller stack words and re-stages them |
| `0x10079` | SDKLIB_DrawCircle | `0x300301C4` | `(short x, short y, short r, int flags)` | void | medium | r0..r3 all read; r2 used as radius (subs/bmi) |
| `0x1007A` | SDKLIB_FillCircle | `0x300302B4` | `(short x, short y, short r, int flags)` | void | medium | r0..r3 all read |
| `0x1007E` | SDKLIB_ClearScreen | `0x3002EEA4` | `(int color)` | void | medium | r0==0 means default colour, else scalar |
| `0x1007F` | SDKLIB_ClearSetArea | `0x3002EFB8` | `(short x0, short y0, short x1, short y1, int color)` | void | high | 4 regs + [sp,#16] fifth arg |
| `0x10089` | SDKLIB__BitBlt | `0x3001E88C` | `(GRAPHIC *dst, short xd, short yd, short xsize, short ysize, GRAPHIC *src, int xs, int ys, u16 flags)` | void | high | ldm 3 caller stack words + 2 more ([sp,#68],[sp,#72]) => 5 stack args |
| `0x1008A` | SDKLIB___fillrect | `0x300272AC` | `(short x0, short y0, short x1, short y1, int a5, int a6)` | void | medium | [sp,#40] and [sp,#44] read = 2 stack args |
| `0x10065` | SDKLIB_SetTransparentColor | `0x3002E754` | `(int color)` | int (old) | high | r2=r0, [lcd+0x10]=r2, returns old |
| `0x10067` | SDKLIB_rgbSetBkColor | `0x3002E784` | `(int color)` | int | medium | r0 -> [lcd+0x14] |
| `0x10068` | SDKLIB_rgbSetColor | `0x3002E7A0` | `(int color)` | int | medium | r0 -> [lcd+0x18] |
| `0x10069` | SDKLIB_rgbGetBkColor | `0x3002E7BC` | `()` | int | high | ldr [lcd+0x14], no args |
| `0x1006A` | SDKLIB_rgbGetColor | `0x3002E7D0` | `()` | int | high | ldr [lcd+0x18], no args |
| `0x10094` | SDKLIB_GetWindowSize | `0x3002CDE4` | `(short x0, short y0, short x1, short y1)` | int (bytes) | high | w=x1-x0+1,h=y1-y0+1 then tail b GetImageSize(r0,r1) |
| `0x10095` | SDKLIB_GetImageSize | `0x3002CDB4` | `(short width, short height)` | size_t | high | mul bpp*width, (x+31)/8*4, *height, +20 |
| `0x10096` | SDKLIB_GetImageSizeExt | `0x3002CE08` | `(short width, short height, int bpp)` | size_t | high | r2 = bits/pixel (cmp #8 -> shift), +20 header |
| `0x10097` | SDKLIB_ImageData | `0x3002CE50` | `(GRAPHIC *g)` | void * | high | add r0,#20; bx lr |
| `0x10098` | SDKLIB_SizeofImage | `0x3002CE58` | `(GRAPHIC *g)` | int | high | ldrh [r0+4], no other arg |
| `0x10099` | SDKLIB_FreeImage | `0x3002CFF8` | `(GRAPHIC *g)` | void | medium | r0 cmp #0 then free path |
| `0x10093` | SDKLIB_SetDCObject | `0x3002A570` | `(void *dst, const void *src)` | void | medium | takes cursor lock; `[dst+0]=src`, `[dst+8]=src->stride*src->height` |
| `0x1008E` | SDKLIB_CreateCompatibleLCD | `0x3002A42C` | `(LCD *lcd)` | LCD * | medium | r0 saved r5, lcalloc(1,256)+copy |

## 5. Text and fonts

| svc_id | name | handler | args | return | confidence | evidence |
|---|---|---|---|---|---|---|
| `0x1004D` | SDKLIB_GetCharWidth | `0x3003202C` | `(int ch, int font)` | int | high | r0 char, r1 -> font lookup 0x30030564; 2 args |
| `0x1004E` | SDKLIB_GetFontHeight | `0x3003378C` | `(int font)` | int | high | r0 = font id (range check r4-12<=3); ldrh result |
| `0x10050` | SDKLIB_GetStringLength | `0x3003259C` | `(const char *str, int font)` | int | high | r4=r0 string, r1 font (range 12..15) |
| `0x10053` | SDKLIB_WriteChar | `0x300315DC` | `(short x, short y, int ch)` | void | high | r4/r5/r10 = x,y,char; r3 not read |
| `0x10054` | SDKLIB_WriteString | `0x30033C60` | `(short x, short y, const char *str, int flags)` | void | high | all 4 used; r1 recovered from spill [sp,#88]; r3 tst #2816=flags |
| `0x10057` | SDKLIB_Printf | `0x300341C0` | `(const char *fmt, ...)` | void | high | prologue spills r0-r3, fmt read from [sp,#8], va_list at [sp,#12] |
| `0x10058` | SDKLIB_PrintfXY | `0x3003423C` | `(short x, short y, const char *fmt, ...)` | void | high | x=r0,y=r1, fmt from spill [sp,#32], va_list from [sp,#36] |
| `0x1004F` | SDKLIB_GetFontType | `0x30033EB8` | `()` | int | medium | no argument register read |

## 6. stdio and filesystem

| svc_id | name | handler | args | return | confidence | evidence |
|---|---|---|---|---|---|---|
| `0x100D2` | SDKLIB__fgetc | `0x3003CDB8` | `(FILE *f)` | int | high | r0 deref'd [r6+0x28]; single arg |
| `0x100D3` | SDKLIB__fgets | `0x3003CE58` | `(char *buf, int n, FILE *f)` | char * | high | r0 buf, r1 n, r2 FILE* (deref'd) |
| `0x100D5` | SDKLIB__fputc | `0x3003CFB8` | `(int ch, FILE *f)` | int | high | r0 char, r1 FILE* deref'd |
| `0x100D6` | SDKLIB__fputs | `0x3003D054` | `(const char *str, FILE *f)` | int | high | r0 str, r1 FILE* deref'd |
| `0x100D8` | SDKLIB__afindfirst | `0x3003E430` | `(const char *pattern, int attr, FIND *out)` | HANDLE | high | r0/r1/r2 all read; r2 output buffer |
| `0x100D9` | SDKLIB__afindnext | `0x3003E7C4` | `(HANDLE find)` | int | high | r0 only |
| `0x100DA` | SDKLIB__findclose | `0x3003E7C8` | `(HANDLE find)` | int | high | r0 only |
| `0x100DB` | SDKLIB__afgetattr | `0x3003D22C` | `(const char *path)` | int | high | r0 string, only arg |
| `0x100DC` | SDKLIB__afsetattr | `0x3003D328` | `(const char *path, int attr)` | int | high | r0 string, r1 attr |
| `0x100DD` | SDKLIB__aremove | `0x3003D638` | `(const char *path, int attr)` | int | medium | r0 string; r1 compared (attr/flag) |
| `0x100DE` | SDKLIB__arename | `0x3003D760` | `(const char *old, const char *new)` | int | high | r0/r1 both strings |
| `0x100DF` | SDKLIB__afcopy | `0x3003D894` | `(const char *src, const char *dst)` | int | high | r0/r1 both read |
| `0x100E0` | SDKLIB__amkdir | `0x3003DA08` | `(const char *path)` | int | high | r0 string only |
| `0x100E2` | SDKLIB__achdir | `0x3003DCF8` | `(const char *path)` | int | high | r0 string only |
| `0x102A7` | SDKLIB_CreateFile | `0x3001D47C` | `(const char *path, u32 mode, void *out, ?, ?, ?)` | HANDLE | low | r0 ldrb-scanned, r1..r3 + 2 stack words; r2 deref'd; arity uncertain |
| `0x102A8` | SDKLIB_DeleteFile | `0x3001D8A0` | `(const char *path)` | int | high | r0 deref'd string only |
| `0x102A9` | SDKLIB_ReadFile | `0x3001D974` | `(HANDLE h, void *buf, u32 n, u32 *read, void *ovl)` | int | high | r0 tag-checked handle, r1,r2,r3 + [sp,#24] = 5th |
| `0x102AA` | SDKLIB_WriteFile | `0x3001DA4C` | `(HANDLE h, const void *buf, u32 n, u32 *written, void *ovl)` | int | high | same shape as ReadFile |
| `0x102AB` | SDKLIB_SetFilePointer | `0x3001DB20` | `(HANDLE h, int lo, int *hi, int method)` | int | high | r2 deref'd as dword out, r3 = method |
| `0x102AD` | SDKLIB_CloseHandle | `0x3001D804` | `(HANDLE h)` | int | high | r0 tag-checked handle, decrements refcount [h+0x5C] |

## 7. System / misc

| svc_id | name | handler | args | return | confidence | evidence |
|---|---|---|---|---|---|---|
| `0x100A5` | SDKLIB_GetSysTime | `0x3000AA90` | `(SYSTIME *out)` | void | high | r0 deref'd, 7 strh into caller buffer |
| `0x100A6` | SDKLIB_SetSysTime | `0x3000AC80` | `(const SYSTIME *in)` | int | high | r0 deref'd, range-checked fields |
| `0x1009A` | SDKLIB_Delay | `0x3001A4F8` | `(int n)` | void | high | sleeps n*10 ticks in 0x7FFF chunks via OSSleep (0x30001D18) |
| `0x1009F` | SDKLIB_LockSystem | `0x30037A94` | `()` | void | high | increments a global lock counter, no args |
| `0x100A0` | SDKLIB_UnlockSystem | `0x30037AB4` | `()` | void | high | decrements the same counter, no args |
| `0x10032` | SDKLIB_SysPowerOff | `0x3000407C` | `()` | int (0/-1) | high | no argument register read; shutdown path |
| `0x10027` | SDKLIB_GetLCDContrast | `0x3000BF18` | `()` | int | high | ldrsh from a global, bx lr |
| `0x10028` | SDKLIB_SetLCDContrast | `0x3000BFCC` | `(int contrast)` | void | high | r0 & 0xff -> contrast core |
| `0x10029` | SDKLIB_LCDOn | `0x3000C438` | `()` | void | medium | no argument register read |
| `0x1002B` | SDKLIB_CheckLCDOn | `0x3000BFF8` | `()` | int (0/1) | high | reads LCD status bits, returns 0/1 |
| `0x10063` | SDKLIB_CursorLock | `0x30026ED8` | `()` | void | medium | called with no args from draw paths; no r0-r3 read |
| `0x10064` | SDKLIB_CursorUnlock | `0x30026F54` | `()` | void | medium | no argument register read |
| `0x1006B` | SDKLIB_SetPenStyle | `0x3002E804` | `(int style, int size)` | void | medium | r0 cmp #256, r1 cmp #0; both scalars |
| `0x1006C` | SDKLIB_GetPenStyle | `0x3002E854` | `(int *styleOut?)` | int | low | r0 deref'd ([r0] compare + strne); arity/order not resolvable |
| `0x1006D` | SDKLIB_GetPenSize | `0x3002E87C` | `()` | int | high | ldrsh [lcd+0x20], no args |
| `0x1006E` | SDKLIB_SetPenSize | `0x3002E890` | `(int size)` | void | medium | r0 scalar (subs r2,r0,#0) |
| `0x100A9` | SDKLIB_GetLanguageType | `0x30037170` | `()` | int | high | one global read + compare chain, no args |
| `0x100AA` | SDKLIB_SetLanguageType | `0x300371C8` | `(int lang)` | void | medium | r0 -> global |
| `0x100AD` | SDKLIB_SetShiftState | `0x30037A54` | `(int state)` | void | high | r2=r0 -> global |
| `0x100AE` | SDKLIB_SetCapsState | `0x30037A68` | `(int state)` | void | high | r2=r0 -> global |
| `0x100AF` | SDKLIB_GetShiftState | `0x30037A7C` | `()` | int | high | ldrh [global+2], bx lr |
| `0x100B0` | SDKLIB_GetCapsState | `0x30037A88` | `()` | int | high | ldrh [global+0], bx lr |

## 8. The five patched ("backdoor") file services

`0x100C9 __afopen`, `0x100CA _fclose`, `0x100D4 _fread`, `0x100D7 _fwrite`, `0x1026F ___wfopen` are the only
ids whose SVC stub is a branch veneer. The first word of the stub was overwritten with `b <target>` and the
target is **code inserted into the application image** (`0x30CF2CF0…0x30CF2F3C`), not a ROM handler:

| svc | patched entry (app image) | what it does |
|---|---|---|
| `0x1026F` `__wfopen` | `0x30CF2CF0` | scans the UTF-16 path, and if the last 5 wide chars are `debug` returns the **fake handle `0xDEADC0DE`** instead of calling the ROM handler |
| `0x100C9` `__afopen` | `0x30CF2D64` | same test on a byte string (`…debug`), returns `0xDEADC0DE` |
| `0x100CA` `_fclose` | `0x30CF2DD8` | `if (f == 0xDEADC0DE) return 0;` else `svc 0x100CA` |
| `0x100D4` `_fread` | `0x30CF2DF8` | `if (r3 != 0xDEADC0DE) svc 0x100D4;` else copies *n* bytes from the pointer kept at `0x30CF2CEC` into `buf` (a **read pointer you set through `fwrite`**) |
| `0x100D7` `_fwrite` | `0x30CF2E44` | `if (r3 != 0xDEADC0DE) svc 0x100D7;` else `r0` is a command block: `{0: *(u32*)0x30CF2CEC = arg1, 1: *(u32*)arg1 = arg2, 2: ((void(*)(...))arg2)(arg1, args…)}` — i.e. **arbitrary memory write and arbitrary call** |

Consequences for us, and they are the reason the "backdoor" build exists:

* The real signatures are plain stdio (`fread(buf, size, nmemb, FILE*)`); the patch only adds a check of the
  4th argument against `0xDEADC0DE`. Called with a real `FILE*` the shim tail-calls the ROM handler unchanged.
* `fread`/`fwrite` therefore have **4** parameters where the historical notes assumed 3 — `r3` is the stream.
  Calling `fread(buf,n,1)` without `r3` compares garbage against the magic; if it happens to match, the
  "read" walks a stale pointer from `0x30CF2CEC`. Always pass a valid `FILE*`.
* Anything that can open a file named `*debug` gets **peek/poke/execute** in the firmware. Do not wire this
  path into code that parses untrusted file names.

## 9. Lessons for the SDK

**Safe to call from an application (no firmware context needed)**

* Pure getters, no allocation, no lock: `GetActiveLCD` `0x1008D`, `GetRealLCD` `0x10084`,
  `GetDrawArea` `0x10074`, `GetWindowSize` `0x10094`, `GetImageSize(Ext)` `0x10095/96`, `ImageData` `0x10097`,
  `rgbGet*` `0x10069/0x1006A`, `GetPenSize` `0x1006D`, `GetShiftState/GetCapsState` `0x100AF/0x100B0`,
  `GetLanguageType` `0x100A9`, `GetEventType` `0x10042`, `GetLCDContrast` `0x10027`, `CheckLCDOn` `0x1002B`,
  `GetLastError` `0x10017`.
* Setters that only write a field: `rgbSet*` `0x10067/0x10068`, `SetPenStyle/Size` `0x1006B/0x1006E`,
  `SetDrawArea` `0x10073`, `SetLCDContrast` `0x10028`, `SetShiftState/SetCapsState`, `SetActiveLCD` `0x1008B`
  (returns the old surface — remember to restore it).
* The shape/line primitives are **already synchronised**: `DrawLine/DrawRect` (`0x3002F110`:
  `bl 0x30026ED8` … tail `b 0x30026F54`), `__fillrect` `0x300272AC`, `ClearSetArea` `0x3002EFB8` and
  `_BitBlt` `0x3001E88C` all take the cursor lock themselves. **Do not** wrap them in your own
  `CursorLock`/`LockSystem` — the lock is a plain counter and one unbalanced pair freezes the UI.
  (`GetPixel/SetPixel/PutImage/ClearScreen` do *not* show the lock pattern; they are single-touch anyway.)
* The whole file API (`__afopen/__wfopen/_fclose/_fread/_fwrite/_fseek/_ftell/_filesize/_fgetc/_fgets/
  _fputc/_fputs/_afindfirst/_afindnext`) is self-contained: own lock, own tables, returns `0`/`-1`
  style errors. This is the surface we already use.

**Hazardous — legal but easy to get wrong**

* `lmalloc/lcalloc/lrealloc/_lfree` `0x10037–0x1003A`: this is the **firmware heap** shared with the OS and
  the interpreter. There is no way to return memory on app exit, blocks are never coalesced across owners,
  and `_lfree` trusts a header at `[p-4]` (freeing a pointer you did not get from `lmalloc` corrupts the heap).
* `OSSleep` `0x10008`: the count is stored in a **16-bit** field (`strh`), and `0` takes a different path
  (it does not fall through the normal "wait N" code). `Delay` `0x1009A` multiplies its argument by 10 and
  feeds `OSSleep` in `0x7FFF` chunks — so the unit of `OSSleep` is not the unit of `Delay`;
  **treat the tick unit as unverified** (see §10).
* `SetSysKeyState/GetSysKeyState` `0x10033/0x10034`: both take a **pointer** to a 4-byte (2×u16) block
  (`ldrh [r0]`, `ldrh [r0,#2]`), they are not `void`. Passing them as zero-argument calls hands the firmware
  whatever is in `r0`.
* `CreateVirtualLCD` `0x10087` and `CreateCompatibleLCD` `0x1008E` allocate 276-byte surface headers from the
  same heap; leaked surfaces are permanent. `DeleteLCD/DeleteVirtualLCD` must be paired.
* `SetDCObject` `0x10093` `(dst, src)` takes the cursor lock and rebinds `[dst+0] = src`, recomputing
  `[dst+8] = src->stride * src->height` — i.e. it swaps the drawing target of a live LCD object.

**Do not call from an application**

| service | why |
|---|---|
| `GetEvent` `0x1003F` | the handler **loops** (`b 0x300365F4`) until an event arrives and only then returns `r6!=0`. Polling it from an app thread with an empty queue hangs that thread forever. It is only valid inside the firmware's own dispatch path (which is what our event hook does). |
| `OSCreateThread` `0x10000`, `OSExitThread/OSTerminateThread` `0x10007/0x10001`, `OSSuspend/Resume/WakeUp` `0x10004–0x10006` | the creator builds a fake exception frame on the new stack, depends on the OS thread table and on the timer tick, and one of its two "hooks" is a stub returning `0x80000000`; killing a thread you did not create tears down the scheduler lists (`[t+0x2C]/[t+0x30]`) of a running OS thread. |
| `OSEnterCriticalSection/OSLeave/LockSystem/UnlockSystem` `0x10013/0x10014/0x1009F/0x100A0` | recursive counters (`[cs+8]`, and a global lock depth) with no timeout: one unbalanced call and the whole firmware deadlocks, including the key scanner. Never wrap firmware-owned objects. |
| `SysPowerOff` `0x10032` | powers the calculator off (and its `r0` is *not* an argument — the shutdown path is unconditional). |
| `InterruptInitialize/Enable/Disable/Done/SetMode` `0x1001E–0x10022`, `RemapMemory` `0x10031`, `SysPowerOff`, `SetTimer1IntHandler` `0x1002E` | direct MMIO/vector manipulation on a machine with no MMU and no recovery path. |
| `DeviceIoControl` `0x102AC` | 8 arguments and a real device handle from `CreateFile` `0x102A7`; without one it dereferences `[h+0x50]/[h+0x6C]` on garbage. Our debug device is not implemented, so all we can get is `0`. |
| `GetSysTime/SetSysTime` `0x100A5/0x100A6` | they take a pointer to a **7×u16 RTC image**; the field order was not verified here, writing the wrong layout re-programs the clock. |
| `__afopen/__wfopen/_fread/_fwrite` **with `0xDEADC0DE`** | see §8: reachable arbitrary write/execute. |

**Free but useless**: the 417 stub services (all `*_handleEvent`, `*_draw`, `CreateButton`, the whole
`DB*` family `0x100F5–0x1010D`, `AllocBlock/FreeBlock` `0x10145/0x10146`, clipboard `0x100A1–0x100A4`,
`SetPenSilenceArea`, voice/audio `0x100B4–0x100BB`). They return `0` or leave `r0` untouched; they are
safe but doing nothing. `setvect/getvect` `0x10025/0x10026` are stubs too — the SVC vector cannot be
redirected from an application on this build.

## 10. Where the evidence stops (do not guess these)

* **`OSSleep` tick unit.** The value goes into a 16-bit thread field and is consumed by the scheduler at
  `0x30001920`; `Delay` `0x1009A` computes `n*10` and chunks at `0x7FFF`. Nothing in these two functions
  fixes the unit (ms vs. tick); measure it on hardware, do not assume milliseconds.
* **`OSCreateThread` argument meaning.** Arity is 4 (`r0..r3`), but `r1` is swallowed by a stub
  (`0x30003084` returns `0x80000000`), `r0` is both stored at `[t+0x18]` and pushed into the initial frame,
  and `r3` bit 0 selects "start suspended". The mapping (entry point vs. user parameter) is *not* settled.
* **`CreateFile` `0x102A7`** — 5 or 6 arguments (r0, r1, r2-as-pointer, plus two caller stack words), the
  meaning of each is unclear; `ReadFile/WriteFile/SetFilePointer/CloseHandle` are clean by contrast.
* **`DrawRoundRect` `0x10078`** — the prologue re-stages 3 caller stack words, giving 7 arguments; which of
  them is the corner radius could not be pinned down (contrast `DrawLine/DrawRect/FillRect`, which are a clean
  4 + `flags`).
* **`GetPenStyle` `0x1006C`** — `r0` is both compared and stored through; could be `(int *out)` or
  `(int style)`. Marked `low`, treat as unknown.
* **`SetEventType`/`PutEventExt` semantics** — arity and value/scalar nature are solid, the meaning of the
  second/third words is not.
* The `0x100C9/0x100CA/0x100D4/0x100D7/0x1026F` rows describe the **ROM** handlers; the code that actually
  runs in this build is the patched image code of §8 (same signatures, extra magic check).
