# nb-freetype — FreeType 2.14 as a standalone renderer module

Status: **working and measured on the emulator.** `nb-freetype` builds
`nb-freetype.nbl`; two dependents (`nbui`, and three applications) use it; the
stability claims in §7 are printed by `nbstress` itself into its `log.txt`.

Nothing here replaces the SDK's own text. `nb_fwfont_*` / `nb_text_fw()` are
untouched and keep working; nb-freetype is the shared renderer dependency.

---

## 1. What "a module" means, and why relocations are unavoidable

A module is a file on the card. The application opens it, the runtime copies the
image into one block from its arena, applies the relocations the file declares,
flushes the caches, and calls into it **by index** through the offset table in
the header. No symbol is resolved at run time, and none of the module's code is
linked into the application.

The old `nbl/mini` contract was "zero relocations". FreeType cannot keep it:
its module and driver class tables (`autofit_module_class`, `tt_driver_class`,
`sfnt_module_class`, `ft_smooth_renderer_class`, and the internal service
tables behind them) are structures containing absolute pointers. No amount of
careful C removes them; the compiler emits `R_ARM_ABS32` for each.

So the contract was generalised rather than abandoned (`toolchain/tools/nblpack.py`):

| format | header | relocations |
|---|---|---|
| `NBL1` (legacy, still produced by `nbl/mini/libmath.mk`) | 40 B, 4 entries | **refused**, with the offending list printed |
| `NBL2` (nb-freetype, nbui) | 28 B + entry table + reloc table, then the image | declared, applied once at load |

```text
+0   u32 magic 'NBL2'      +16  u32 bss_size
+4   u32 api_version       +20  u32 reloc_count
+8   u32 code_size         +24  u32 n_funcs
+12  u32 bss_off           +28  u32 func[n_funcs], u32 reloc[reloc_count], code[]
```

`nb-freetype.nbl` currently: **171 136 B of image + 2 864 B of header and tables =
174 000 B on the card, 3 700 B of .bss, 701 rebased relocations.** In the arena
it occupies 174 840 B (image + .bss, 8-byte aligned).

### What is applied, ignored, and refused

* **applied** — `R_ARM_ABS32`, `R_ARM_RELATIVE`, `R_ARM_TARGET1`: "add the load
  address to this word". The loader rewrites the word in the copied image, once.
* **ignored, and counted** — the PC-relative family (`R_ARM_JUMP24`,
  `R_ARM_CALL`, `R_ARM_PREL31`, `R_ARM_V4BX`, …). These carry no absolute
  address: the linker already resolved them and the result stays true wherever
  the image lands. They are reported in the packer's summary so "ignored" never
  means "unnoticed". (1 410 of them in nb-freetype.)
* **refused, by name and count** — everything else (GOT/GLOB_DAT/TLS/…). A
  loader without a dynamic linker must say no rather than pretend.

Two traps worth remembering, both hit during this work:

* `.rel.debug_line` and friends have the same shape as `.rel.text` and 1-byte
  alignment. Parsing them as image relocations asks the loader to patch offset
  `0x6`. Only `.rel.{text,rodata,data,dyn}` are considered.
* In NBL2 the relocation table sits **behind** the image, so the loader seeks to
  the code and then back; a cursor-sequential read takes the first data word as
  a relocation offset.

## 2. FreeType build decisions

Sources: the vendored trim in `nb-markdown/third_party/freetype` (2.14.3),
compiled from `nb-freetype/Makefile` with the calculator config. Three
deliberate deviations, each for a measured reason:

1. **Four modules only** — `nb-freetype/calc/nbfreetype_ftmodule.h` lists autofit,
   TrueType, sfnt and the smooth rasteriser. CFF/Type1 (`cff`, `psaux`,
   `pshinter`, `psnames`) are not compiled: the three Prime Sans faces are
   glyf-based, and those subsystems are ~100 KB of code that would be linked
   into a module loaded out of a 640 KB arena and never executed. FreeType's own
   `FT_CONFIG_MODULES_H` seam is used, so this is one file, not a fork.
2. **`FT_CONFIG_OPTION_DISABLE_STREAM_SUPPORT`** — otherwise FreeType compiles
   `ftsystem.c` and with it `fopen/fseek/ftell/fclose`. A face always arrives as
   a block of memory the caller already read.
3. **`-Os`, `-ffreestanding`, `-fno-builtin`, `-ffunction-sections`,
   `--gc-sections`.** Note the build sets `CFLAGS` with `:=`, not `?=`: an
   inherited `$CFLAGS` silently replaces the arch/freestanding set, and the
   symptom is a module 2× too big that still links.

Module-local libc: `nbshim.c` (memcpy/memmove/memset/memcmp/strlen/strcmp/
strncmp/strcpy/strstr/qsort) and `nbsetjmp.S` (setjmp/longjmp, ARM EABI
callee-saved set). The second is not optional: FreeType abandons a malformed
`cmap` sub-table with `ft_validator_error()` → `longjmp`. A stub there would
turn "this font is subtly broken" into "jump into nowhere".

`FT_New_Memory`/`FT_Done_Memory` are defined as refusals: the default *system*
memory manager would want a heap that is not the application's.

## 3. Memory: it is the caller's, and it is bounded

A module cannot call `nb_alloc()` — that symbol is in the application and the
module was not linked against it. So the caller hands over a two-function
allocator vtable (`nbfreetype_bind(&mem, budget)`), and FreeType's `FT_Memory` is
built from it. Three consequences:

* every byte the module holds — FreeType's and the glyph cache's — passes one
  accounting function with a header word per block, so `used` is exact and
  `nbfreetype_close()` on the last handle brings it back to **0**;
* a hard budget is enforced *per allocation* and *before* calling out, so a face
  that does not fit is refused with `NBTEXT_E_MEM`/`E_BUDGET` instead of half
  built;
* `nbfreetype_stats()` reports `used`/`peak` for exactly that accounting.

Glyph cache: key (face id, glyph index, pixel size) → 8-bit coverage + metrics,
128 entries **and** a 96 KB byte cap, evicted LRU on both counts. Failed loads
are cached as blanks, so a missing glyph never becomes a hot path. Peak measured
in situ: **25.9 KB used, 26.9 KB peak** for a 320×240 screen at 18 px.

Arena arithmetic for an application (also written at the top of each app's
`Makefile`):

```
~171 KB  the nb-freetype image, copied into the arena by nb_lib_open()
~100 KB  Prime Sans Bold, read out of armfir.dat by the app
 ~30 KB  the module's working set (FreeType objects + glyph cache)
--------
 ARENA := 458752   (448 KB) — used in practice: 360 392 B (nbhello)
```

## 4. API

Entry indexes are the ABI (`nb-freetype/include/nbfreetype.h`); append only. `api_version` is
`major<<16 | minor` and the runtime refuses an unknown major.

```
0 nbfreetype_version()                    4 nbfreetype_draw(h,x,baseline,utf8,colour,fb)
1 nbfreetype_bind(mem*, budget)           5 nbfreetype_stats(h,&used,&peak)
2 nbfreetype_open(face,len,px,&err)       6 nbfreetype_close(h)
3 nbfreetype_measure(h,utf8)              7 nbfreetype_metrics(h,&asc,&desc,&line)
```

`nbfreetype_draw` blends 8-bit coverage into a 32bpp `0x00RRGGBB` buffer described
by `{px,w,h,stride}` — normally `nb_fb()` + `nb_present()`, i.e. the same pixels
the rest of the SDK uses. Clipping is per row. Kerning is **not** applied
(documentedly): measure and draw agree, which matters more than pair kerning at
UI sizes.

Errors are numbers, never a plausible zero: `E_STATE`, `E_ARG`, `E_MEM`,
`E_BUDGET`, `E_FACE`, `E_PX`, `E_HANDLE`. A `NULL` handle makes `measure` 0 and
`draw` a no-op, so a caller that ignores the error still does not crash.

## 5. Loading, in the SDK

`toolchain/sdk/include/nbapp.h` + `src/nbapp/nbapp_lib.c`:

```c
nb_lib lib;
if (nb_lib_open(&lib, "nb-freetype.nbl") != NB_LIB_OK) { /* lib.why says why */ }
void *entry = nb_lib_entry(&lib, NBTEXT_FN_DRAW);
nb_lib_close(&lib);
```

`nb_lib_open` does the four things a module needs: copy, zero `.bss`, apply the
declared relocations (range- and alignment-checked again — the file comes off a
card), flush the caches. Entries are validated against the image size before
they are handed out. `nbapp.mk` gained two small knobs: `MODULES` (files copied
into the app folder, where `nb_open` finds them) and `EXTRA_CFLAGS` (include
paths, without clobbering `CFLAGS`).

## 6. Dependents

| what | modules it loads | what it renders |
|---|---|---|
| `nb-package-index/library-demos/nbhello` | nb-freetype | specimens at 11/18 px, mono 14 px, Latin-1 + Greek, live byte counts |
| `nb-package-index/library-demos/nbdash` | nb-freetype + **nbui** | a dashboard: header panel, four label/value rows, three buttons (up/down/focus), footer — nbui paints, nb-freetype supplies the text |
| `nb-package-index/tests/nbstress` | nb-freetype | the stability suite below |

`nbl/nbui` is the library dependent: 3 176 B, no FreeType, drawing its own
rounded panels/buttons and obtaining text through a **host table** the
application fills with nb-freetype's offsets. That is what a module-to-module
dependency has to look like here, and it has a good side effect: point the same
table at `nb_text()` and the widgets survive a missing nb-freetype — which is exactly
what the fallback test exercises.

## 7. Stability evidence (nbstress, emulator, printed into `<app>/log.txt`)

```
ok   nb-freetype.nbl loads
ok   bind to the app arena
ok   Prime Sans read from armfir.dat
ok   open(bold, 16px)
ok   empty string: measure 0, draw refuses a null surface
one 16px line leaves 1285 ink pixels
ok   drawing a line actually writes pixels
ok   empty string draws nothing
ok   3000-char line measures > 3000 px
3000-char draw: used 24490 B peak 24606 B
ok   3000-char line stays inside the budget
ok   non-ASCII, CJK and malformed UTF-8 drew without crashing
ok   garbage bytes refused as E_FACE
ok   no face at all refused as E_ARG
ok   absurd pixel size refused as E_PX
ok   double close is refused, not fatal
ok   reopen after the refusal cases
10 s loop: 667 frames, 119393 glyph draws, 10005 ms wall
10 s loop: module heap used 25942 B peak 26865 B
ok   at least 100 full redraws in 10 s of drawing
ok   heap after 10 s still inside the budget
ok   rebind with a 256 B budget
ok   256 B budget refuses the face cleanly (E_MEM/E_BUDGET)
ok   rebind with the real budget
ok   two live handles are distinct
ok   same text measures the same on both
20 open/close cycles: start 277040 B, end 277040 B
ok   20 open/close cycles leak nothing
ok   missing font file: nb_open returns null
ok   truncated face refused as E_FACE, no crash
ok   missing font: refused, no crash
ok   fallback text drawn through the SDK font
ok   close(null) refused
after unloading the module: arena 0 B (started at 0 B)
ok   arena returns to its starting value after unload
3 module load/use/unload cycles: arena 0 B -> 0 B
ok   3 module load/use/unload cycles leak nothing
RESULT pass 30 fail 0  (heap high-water 25942 B)
```

Every test app ends by returning from `nb_main()`; the loader prints
`[loader] <app> returned 0` on the screen, which is what "self-terminating"
means here. Reproduce with:

```bash
make -C nb-freetype && make -C nbl/nbui
make -C nb-package-index/examples/nbstress
cp -r nb-package-index/examples/nbstress/build/nbstress.hpappdir \
      primeshim/runtime/prime_data/C/DATA/
cd primeshim && python3 nbrun.py --app nbstress --out out/stress --watch 40
cat runtime/prime_data/C/DATA/nbstress.hpappdir/log.txt
```

Note on the harness verdict: `nbrun.py` reports `STUCK(after exit)` for **every**
application in this emulator snapshot, including the untouched `draw` and
`fwfont` examples. The screen after an app returns is the loader's terminal
view, which does not repaint on a key press. The loader's `returned 0` line and
the app's own `log.txt` are the reliable evidence.

## 8. Limits, honestly

* **`PrimeSansFull.ttf` cannot be loaded on the device.** It is 4.6 MB and the
  arena ceiling is 1 MB (`NB_ARENA_MAX`), so a CJK face is out of reach without
  a file-backed mapping the SDK does not have. The library has no opinion about
  which face it is given — the host test in `nb-freetype/hosttest.c` opens the
  full face at 24 px on a PC and renders 你好世界 — but on the calculator only
  Bold (102 196 B) and Mono (44 220 B) fit. CJK text drawn with a Latin face
  produces `.notdef` boxes, which is the honest rendering, and is one of the
  stress cases.
* No kerning, no complex-script shaping (no HarfBuzz). Correct for UI strings,
  wrong for Arabic/Devanagari.
* The cache is bounded by count *and* bytes; a single glyph larger than the byte
  cap is simply not cached.
* Every draw call re-decodes UTF-8 and re-looks-up the cmap; that is ~1 µs per
  character in the emulator and dominated by rasterisation on the first pass.

## 9. Regression

All eleven pre-existing examples still build after these changes
(`toolchain/examples/{draw,text,keys,files,heap,frame}`,
`nb-package-index/examples/{life,graph,keymon,cube3d,fwfont}`) — the only shared
edits are additive: one SDK source in `SDK_SRCS`, two optional variables in
`nbapp.mk`, and new prototypes in `nbapp.h`. `nbl/mini` still builds both its
NBL1 library (88 B container, unchanged shape) and its application.

## 上机验证步骤（交付要求）

1. `build/<app>.hpappdir/` 内必须有 `nb-freetype.nbl`（由 `MODULES :=` 拷入）。缺失时应用
   显示 `module MISSING` 并回落到内置 5×8 字体 —— 不崩。
2. `A:\programs\misc\armfir.dat` 必须存在（固件自带资源包）。缺失或截断时显示
   `font MISSING`，同样不崩。
3. 屏幕上应出现抗锯齿标题与 `æøå αβγ ©` 一行；底部两行给出
   `module <bytes> B  glyphs <used> B (peak <peak> B)` 和 `arena <used> of <total> B`。
   峰值不随运行时间增长即为正常。
4. 稳定性自查：运行 `nbstress`，最后一行必须是 `RESULT pass 30 fail 0`，
   同时 `<应用目录>/log.txt` 逐条留档。

## 依赖方（验收要求：>= 2）

| 依赖方 | 类型 | 用 nb-freetype 做什么 |
|---|---|---|
| `nbl/nbui` | 库 | 面板/按钮/分隔线；文字经宿主注入的 nb-freetype 偏移表 |
| `nb-package-index/examples/nbhello` | 应用 | 18/11 px 粗体 + 14 px 等宽，拉丁/希腊 |
| `nb-package-index/library-demos/nbdash` | 应用 | 与 nbui 合用（两个模块一个屏幕） |
| `nb-package-index/tests/nbstress` | 应用 | 稳定性套件，30 项用例 |
