# Prime Sans: the HP Prime UI TrueType faces (extracted from the app image)

Status: **solved** — the three UI faces are plain, uncompressed TrueType files sitting
back-to-back inside `A:\programs\misc\armfir.dat` of the application image. They extract
byte-exactly and validate as real sfnt files. Nothing about the ROM font engine is needed.

## 1. What `armfir.dat` is

Host path: `primeshim/runtime/prime_data/A/programs/misc/armfir.dat` (8 897 536 bytes).

```
0x000000  header: magic 0xFFFFFFFF, then 6 words, then an 82-entry table at 0x1C
0x00001C  82 x (u32 offset, u32 size), little-endian, offsets chain exactly
          (next == offset + align4(size)); last entry -> 0 terminates the table
0x0002AC..0x0003FF  zero padding
0x000400  data area: ~82 packed resource blobs (11 PNG images, PPL/`BEGIN` source
          texts, palettes/bitmaps, and - last - the three fonts)
0x3F220C  Prime Sans Bold      (sfnt)
0x40B140  Prime Sans (regular) (sfnt)
0x8716D0  Prime Sans Mono      (sfnt)
0x87C38C  EOF of last font (+0x74 zero tail)
```

Caveat on the directory: its record starts land 28 bytes (= sizeof the `FFTM` table)
*before* each font's sfnt header, because the fonts were re-written with `FFTM` moved to
the end of the file while the table was kept. So **trust the sfnt headers, not the
directory**, for the font boundaries. The directory is still a useful cross-check: its
sizes for those three records are exactly 102196 / 4613520 / 44220 = the three sfnt
extents computed from the table directories.

## 2. The three faces (extracted to /tmp/primesans/)

| file in .dat | offset  | length  | tables | upem | glyphs | PS name |
|---|---|---|---|---|---|---|
| PrimeSansBold.ttf | 0x3F220C | 102196  | 16 | 2048 | 606   | PrimeSansBold  |
| PrimeSansFull.ttf | 0x40B140 | 4613520 | 18 | 256  | 51285 | PrimeSansFull  |
| PrimeSansMono.ttf | 0x8716D0 | 44220   | 15 | 2048 | 618   | PrimeSansMono  |

`name` table family/subfamily: "Prime Sans Bold"/Bold, "Prime Sans"/Regular,
"Prime Sans Mono"/Regular, version 1.00 build 107 / 1.00g / 1.00b.
Copyright: "Digitized data copyright Google Corporation (c) 2006" + *Apache License 2.0*
(Droid Sans derivative ⇒ redistribution OK with the Apache notice).
Coverage: Bold/Mono ≈ 591/597 codepoints (ASCII, Greek, Cyrillic, symbols);
Full ≈ 30 418 codepoints incl. 20 902 CJK + vertical (`vhea`/`vmtx`) metrics.

Note `PrimeSansFull` has **unitsPerEm = 256** — a build-time rasteriser must scale by
`px_size / 256`, not /2048.

## 3. How it was extracted (reproducible)

```python
d = open(armfir.dat,'rb').read()
open('PrimeSansBold.ttf','wb').write(d[0x3F220C:0x3F220C+102196])
open('PrimeSansFull.ttf','wb').write(d[0x40B140:0x40B140+4613520])
open('PrimeSansMono.ttf','wb').write(d[0x8716D0:0x8716D0+44220])
```
Raw slice, no decompression, no relocation — the sfnt table offsets are already relative
to the sfnt header, so a straight copy is a complete valid font.

## 4. Validation actually run (all on the host, stdlib only)

* Header `0x00010000`; table directory parses; required tags present
  (`cmap glyf head hhea hmtx loca maxp name post`), plus `OS/2 cvt fpgm gasp kern prep
  FFTM` (`vhea/vmtx` on Full).
* **Per-table checksums match the values stored in the directory** for every table
  (`head` matches once `checkSumAdjustment` is zeroed, as the spec requires).
* **Whole-file checksum == 0xB1B0AFBA** for all three (the canonical sfnt magic sum) —
  this proves the byte ranges and table offsets are exactly the original files.
* Internal consistency: `loca` entry count == numGlyphs+1 (606/51285/618), `hmtx` length
  == numberOfHMetrics*4 + (numGlyphs-numberOfHMetrics)*2, `loca` max == `glyf` length.
* Real outlines: parsed `cmap`(fmt 4/12) → `loca` → `glyf` (flag/repeat/x/y decoding) and
  scanline-filled `A` and `g` as ASCII art for all three faces (see
  `/tmp/primesans/glyph-proof.txt`). Shapes are correct Prime Sans letterforms.

## 5. Corroboration from the loader (image side)

Per-index face loader at `0x309191E0` (ELFW vaddr == file offset + 0x30600000 - 0x34)
dispatches on `r0`:

* `r0==1` → `"PrimeSansFull.ttf"` @0x30919290
* `r0==2` → `"PrimeSansBold.ttf"` @0x309192A4
* `r0==3` → `"PrimeSansMono.ttf"` @0x309192B8
* `r0==4` → not a file: `r1 = 0x30C0A3F4`, `r2 = 0x59DC` (buffer + length) — i.e. the
  built-in bitmap font already integrated as `nb_fwfont_*`.

The file-name strings match the PostScript names in the extracted `name` tables, which
confirms these three faces are the ones the UI asks for.

## 6. Open / unproven

* Whether the firmware reads these resources from inside `armfir.dat` through a virtual
  FS or expects three separate `*.ttf` files is not established (no `*.ttf` exists in
  `primeshim/runtime/prime_data/`).
* The `.dat` directory semantics for the non-font records (why record starts sit mid-way
  through another resource's payload) were not pursued — irrelevant for the fonts.

## 7. Firmware font service: reachable from a native app (measured)

The UI's font stack can be **called by address** from an app: it is a small, self-contained C++
singleton, not interpreter machinery. All of the following was called from a nbapp in the
emulator and logged from inside the guest (probe app writes `p.txt` next to its image).

Global context: `CTX = 0x30D5EC58`, initialised by a static ctor at `0x30BC3E0C`
(`ctor -> 0x309C9114(ctx)`). It is **non-null and live while an app runs**:
`[0x30D5EC58] = 0x00077628 ... 0x00077990 ...` (heap pointers, dumped at runtime).

| off | contents (runtime) |
|---|---|
| +0x00 | 0x00077628 |
| +0x04 | 0x000778d8  font manager handle |
| +0x08 | 0x00077a20  text-run object cache |
| +0x0C | 0x000d45x0  "last object" out slot |
| +0x10 | 0x00077990  charmap cache (char -> glyph index) |
| +0x14 | 0x00098e80  face slot, style 1 = Prime Sans (regular) |
| +0x18 | 0x0009f798  face slot, style 4 = BDF HP_mini |
| +0x1C | 0 (style 2 = Bold, filled on first use) |
| +0x20 | 0 (style 3 = Mono, filled on first use) |
| +0x24 | face-record table, 24 slots (word-indexed) |

Style table `0x30C0FDD0` (24 bytes): `idx 0 -> 4`, `idx 1..7 -> 1`, `idx 8..15 -> 2`,
`idx 16..23 -> 3`. So a record is picked by `(idx 0..7, kind)`: kind 0 = regular sizes
(0 = HP_mini 8px, 1..7 = Prime Sans 10..26 px), kind 1 = Bold, kind 2 = Mono.

Entry points (conventions from the disassembly, then confirmed by running them):

```
0x3069B244(unsigned idx, unsigned kindA, unsigned kindB) -> record*     ; lazy load
     rec[0]=style id  rec[4]=1 (loaded)  rec[8]=ascent-ish  rec[12]=line height
0x30690FAC(unsigned idx) -> line height
0x306A510C(CTX[0x10], unsigned style, 0, unsigned charcode) -> glyph index
0x306AFA18(record*, glyphIndex, flag) -> appends one glyph to the run object
0x30690FC4(charcode, idx, b18, b19, b20, out*, out*, 0) ; one glyph of a text run
0x306A2FF0(graphic*, u16* str, x, y, textobj*, out*, out*) ; the UI's DrawText
0x3069C978(textobj*, idx, o0, b8, o12, b9, o16, ...) ; pure field packer, no calls
```

Measured (probe app, 2 runs): `0x30690FAC(0..7)` = **8, 10, 12, 16, 20, 22, 24, 26**
(line heights), and `0x306A510C(cache,1,0,'A') = 0x26` (glyph 38), `'W' -> 0x3c`,
`'g' -> 0x4c`, `'Y' -> 0x3e`. Records after the call: `{1,1,10,10,8,13,13,0xc855}` at
idx 1, `{1,1,20,20,16,21,21,0xc855}` at idx 4, `{4,1,8,8,7,6,8,0xe5}` at idx 0 (BDF).
So the firmware **did load Prime Sans through its own loader** (`0x309191E0`) — the record's
"loaded" flag is 1 and the metrics are real. No crash, no PPL stack, no interpreter.

## 8. Where the pixels stop

`0x306A2FF0` (DrawText) does not rasterise into a surface itself:

* the text is a **display list**: `0x306A4984 -> 0x306AFA18 -> 0x306B0358` gets the
  per-(style,size,flags) "text run" object out of a cache at `CTX[0x08]` and appends one
  16-byte glyph record per character. `0x306A4984` has **no x/y arguments at all** —
  its only outputs are width/height measurements.
* the run object is finally painted by `0x306180E0(drawable, x, y, x2, y2, obj, ctx,
  writer)`, whose *leaf* is an indirect call to a **caller-supplied span writer**
  (`blx r8` at `0x30618564`). The drawable must be a firmware "Graphic" (`+12` width,
  `+16` height, `+28` default colour, pixels reached inside the writer's caller).
* the firmware's own holder of that Graphic is the UI singleton `0x30D58564`
  (`graphic = *(u32*)(*(u32*)0x30D58564 + 12)`): measured **`[0x30D58564] == 0`** while a
  native app owns the screen. So DrawText has no target to draw into, and the span writer
  that writes into the LCD is the UI's, not ours.

What *is* available to an app: `get_lcd` (svc 0x1008d) -> `P`; `Q = *(u32*)P`
(`Q[0]>>16 = 320`, `Q[1]&0xffff = 240`), framebuffer `= Q[4]` = `0x40a0b000` at runtime,
32-bit 0x00RRGGBB. So the app can own the pixels; what it cannot get from the firmware is
"rasterise this string into the rectangle I give you".

Note for anyone reading `/tmp/app.dis`: objdump mis-decodes **LDRD/STRD** as raw
`@ <UNDEFINED>` words (e.g. `30690fdc: e1cd43d0`); re-disassemble with
`arm-linux-gnueabi-objdump -D -b binary -m arm --adjust-vma=<addr>` on a byte slice
(file offset = vaddr - 0x305FFFCC) before believing an argument mapping.

## 9. What the run object looks like (partial, unresolved)

After `0x306AFA18(rec, gid, 0)` the "last object" slot `CTX[0x0C]` points at a 16-byte
record array; element 0 for glyph 'A' at idx 2 (12 px) =
`{09000909, 0009ff02, 00000008, 0009e8c8}`, for 'g' =
`{09010905, 0005ff02, 00000006, 000d5278}` — i.e. two packed style words, a small count
(8 rows for 'A', 6 for 'g') and a pointer; the following slots read `{000000ff,0,0,0}`.
Whether that count+pointer is the rasteriser's span list (blittable by an app) or just a
layout record was **not** settled: the pointed-to memory did not decode as spans in the
time available, and it may be recycled by the cache before it can be read. That is the
one open question left in this file.

Cheap, crash-free way to get a populated run object without a Graphic: call
`0x306A2FF0(0, u16* text, x, y, textobj, 0, 0)` with `textobj[2] (flags) = fontidx|0x4000`
(bit14 = "no background") and bit 0x200 clear — that skips the only pixel-writing paths
(`0x306c1108` background fill, `0x306a2ec8` commit) and just appends glyphs to the cache.

## 10. Is there any screen Graphic an app could borrow? (no)

Scanned the whole firmware data area `0x30C00000..0x30D64000` from an app for
(a) a record with `+12 == 320 && +16 == 240` and (b) any word equal to the LCD
framebuffer `0x40a0b000`. Exactly one hit of (a): `0x30C3A48C`, which is a font/size
metrics table (`{0x1514,0,0, 320, 240, 0, ...}` after a byte table), and **zero** hits of
(b). Calling `0x306A2FF0` on that address returns `0x31` with w=h=0 and draws nothing
(no crash). So the UI's drawing surface is session state created in the heap and destroyed
before an app runs — it is not a static object an app can pick up.

Verdict: for a native app, the firmware gives you **metrics and glyph indices**, not
pixels. Getting antialiased Prime Sans on the screen of an app means rasterising it
yourself (the three sfnt faces are extracted and verified — see §2), or re-creating the
UI surface plumbing (`0x3069C978` text object + a `0x306180E0` span writer + a Graphic),
which is more firmware surface than the feature is worth.

## 11. The painter's pixel sink IS ours (measured) — but it carries no coverage

Ran the painter with an **app-owned** fake drawable (64 B: w@+12=320, h@+16=240, +24=NULL)
and an **app-supplied** writer, no UI Graphic anywhere:

```
0x306180E0(drawable, x, y, x2, y2, OBJ, PAT, WRITER)     ; WRITER is `blx r8` @0x30618564
call : (fake, 0, 0, 48, 6, obj{+1:visible,+4:2,+8:2,+12:48,+16:6,+44:2}, 0, writer)
got  : ret=2, WRITER called ONCE with  x1=0 y1=0 x2=48 y2=6  Pat=0  Drawable=0x000e3770
       (0x000e3770 == our fake drawable -> argument mapping confirmed)
```
So the destination of the UI's own painting is a callback an app can supply: **no Graphic
object is required to receive pixels**. What the callback receives is only a *rectangle*
plus a "pattern" handle — **no per-row spans, no coverage/alpha bytes**. Antialiasing must
therefore live inside the pattern/object tree the firmware builds in its run-object cache,
which is the piece still undecoded (§9).

Real text through a fake drawable: `0x306A2FF0(fake, u16"Prime!", 20, 100, obj{6,flags=4|0x200|0x4000}, &w,&h)`
runs to completion (no crash), returns **0x27 = x + measured width (20+19)** — i.e. the
layout loop really ran — and it *does* write into the app buffer (word sum of the 320x240
buffer changed from `0xFFFED400` to `0x46FED5B9`), but **no glyph shapes appear** in the
buffer (screenshot diff: the only ink is the SDK's own 5x8 text and the firmware chrome).
Drawn into the buffer was a rect/background-class fill, not the glyph run.
