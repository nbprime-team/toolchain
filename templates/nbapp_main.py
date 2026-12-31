# main.py -- the loader stub.  Every nbapp application ships this identical
# file; the build copies it in so nobody has to write loader code.
#
# It does exactly four things: take one block from the firmware, copy the
# image into it, rebase the words the build marked, and jump to the entry
# point with no arguments.  Then it restores what it took.
#
# There is no logic here that belongs to an application, and there must never
# be: anything an app needs is in the SDK.
import uio
import ustruct as struct

APP     = "@APP@"
IMAGE   = "@IMAGE@"
ARENA   = @ARENA@

# Firmware layout comes from sdk/include/hp_fwtable.h at build time -- the
# numbers are not typed here, so there is one source of truth for the SDK, the
# loader and the tools.
FW_BASE    = @FW_BASE@
FW_TABLE   = @FW_TABLE_OFF@
FW_STRIDE  = @FW_STRIDE@
FW_ID_MIN  = @FW_ID_MIN@

def stub(ident):
    return FW_BASE + FW_TABLE + FW_STRIDE * (ident - FW_ID_MIN)

MALLOC = stub(0x10037)
CALLOC = stub(0x10038)
FREE   = stub(0x1003A)
FOPEN  = stub(0x1026F)
FREAD  = stub(0x100D4)
FSEEK  = stub(0x100CF)
FCLOSE = stub(0x100CA)

BOOT_MAGIC = 0x4E424150   # 'NBAP'
MAGIC      = 0x314C424E   # 'NBL1'

dbg = uio.FileIO("debug")


def wr(addr, val):
    dbg.write(struct.pack("<III", 1, addr, val & 0xFFFFFFFF))


def rd(addr, n):
    dbg.write(struct.pack("<III", 0, addr, 0))
    return dbg.read(n)


def word(addr):
    return struct.unpack("<I", rd(addr, 4))[0]


def call(fn, *args):
    buf = bytearray(12 + 4 * len(args))
    struct.pack_into("<III", buf, 0, 2, fn, len(args))
    for i, v in enumerate(args):
        struct.pack_into("<I", buf, 12 + 4 * i, v & 0xFFFFFFFF)
    dbg.write(buf)
    return struct.unpack_from("<I", buf, 0)[0]


def wrb(addr, data):
    buf = bytearray(data)
    while len(buf) % 4:
        buf.append(0)
    for i in range(0, len(buf), 4):
        wr(addr + i, struct.unpack("<I", buf[i:i + 4])[0])


def read_file(path):
    f = uio.FileIO(path, "rb")
    out = bytearray()
    while True:
        chunk = f.read(512)
        if not chunk:
            break
        out.extend(chunk)
    f.close()
    return out


CLEAN_LINE   = @FW_ROM_CLEAN_LINE@
DRAIN        = @FW_ROM_DRAIN@
INVALIDATE_I = @FW_ROM_INVALIDATE_I@


def word_at(addr):
    return struct.unpack("<I", rd(addr, 4))[0]


def cache_api_ok():
    """Verify the cache functions before calling them.

    They live in the OS ROM half of the firmware and are reached by absolute
    address.  If the bytes are not what we expect, we skip the flush instead of
    calling into whatever is there -- on a different build that could be an
    infinite loop, and in an emulator it is unmapped zeros.
    """
    try:
        if word_at(CLEAN_LINE) != 0xEE070F3A:          # mcr p15,0,r0,c7,c10,1  (MVA 形式：按地址清一行)
            return False
        if word_at(DRAIN + 4) != 0xEE070F9A:           # ... c7,c10,4
            return False
        if word_at(INVALIDATE_I + 4) != 0xEE070F15:    # ... c7,c5,0
            return False
    except Exception:
        return False
    return True


def flush_code(addr, size):
    if not cache_api_ok():
        print("[loader] cache functions not recognised; skipping flush")
        return
    # c7,c10,4（DRAIN）只是 drain write buffer，不清脏行；必须按地址逐
    # 32 字节 clean（c7,c10,1），否则刚写进去的代码到不了内存。
    for a in range(addr, addr + size, 32):
        call(CLEAN_LINE, a)
    call(DRAIN)
    call(INVALIDATE_I)


# The clean loop as ARM machine code (assembled with arm-none-eabi-as):
#   mcr p15,0,r0,c7,c10,1 ; clean a line by MVA (same opcode as CLEAN_LINE)
#   add r0,r0,#32 ; cmp r0,r1 ; blo
#   mov r0,#0 ; mcr c7,c10,4 (drain) ; mcr c7,c5,0 (invalidate I) ; bx lr
# ONE call() for the whole range instead of one per 32 bytes: the loop below
# is 17 700 round trips for nbCode's 566 KB image, and a round trip is the
# expensive thing on this machine.
CLEAN_LOOP = (0xee070f3a, 0xe2800020, 0xe1500001, 0x3afffffb,
              0xe3a00000, 0xee070f9a, 0xee070f15, 0xe12fff1e)


def flush_code_blob(addr, size):
    if not cache_api_ok():
        return False
    cb = call(MALLOC, 64)
    if not cb:
        return False
    for i in range(len(CLEAN_LOOP)):
        wr(cb + 4 * i, CLEAN_LOOP[i])
    call(CLEAN_LINE, cb)                # the blob's own line: clean, then I
    call(DRAIN)
    call(INVALIDATE_I)
    call(cb, addr, addr + size)
    call(FREE, cb)
    return True


def fail(msg):
    print("[loader] " + msg)


def utf16le(s):
    out = bytearray()
    for ch in s:
        out.append(ord(ch) & 0xFF)
        out.append((ord(ch) >> 8) & 0xFF)
    out.append(0)
    out.append(0)
    return out


def read_code_direct(blk, code_off, code_size):
    """Copy the code section straight from the file into blk with the
    firmware's own fopen/fread.

    The Python path (read_file + wrb) is one debug write per 4 bytes, which
    is what makes a 25 KB app take seconds on the device.  The firmware can
    read the file itself; if any call fails we fall back to the Python copy.
    """
    path = utf16le("C:\\DATA\\" + APP + ".hpappdir\\" + IMAGE)
    mode = utf16le("rb")
    pa = call(MALLOC, (len(path) + 3) & ~3)
    ma = call(MALLOC, (len(mode) + 3) & ~3)
    ok = False
    if pa and ma:
        try:
            wrb(pa, path)
            wrb(ma, mode)
            fd = call(FOPEN, pa, ma)
            if fd:
                call(FSEEK, fd, code_off, 0)
                n = call(FREAD, blk, 1, code_size, fd)
                call(FCLOSE, fd)
                # fread(buf, 1, N) returns ITEMS = N (not 1): the old test
                # (n == 1) was always false, so every app fell back to the
                # Python copy -- fine for a 25 KB app, MemoryError for 545 KB.
                ok = (n == code_size)
        finally:
            if pa:
                call(FREE, pa)
            if ma:
                call(FREE, ma)
    return ok


def main():
    try:
        f = uio.FileIO(IMAGE, "rb")
    except OSError:
        fail("cannot open " + IMAGE)
        return
    hdr_bytes = f.read(32)
    if len(hdr_bytes) < 32:
        f.close()
        fail(IMAGE + " is not a container")
        return
    hdr = struct.unpack("<IHHIIIIII", bytearray(hdr_bytes))
    if hdr[0] != MAGIC:
        f.close()
        fail("bad container magic")
        return
    code_size, entry_off, nrel = hdr[4], hdr[5], hdr[6]
    bss_off, bss_size = hdr[7], hdr[8]
    base_rel = 32
    relocs = f.read(4 * nrel)
    f.close()
    if len(relocs) != 4 * nrel:
        fail("short relocation table")
        return

    # .bss is NOBITS: not in the image, but the image needs room for it.  It
    # may also start after a padding gap, so the extent is the larger of the
    # two ends -- not code_size + bss_size, which under-allocates by the gap.
    end = code_size
    if bss_size and bss_off + bss_size > end:
        end = bss_off + bss_size
    # CALLOC first: the firmware zeroes the block for us, so the .bss window
    # costs nothing.  A malloc'd block is reused memory and the zeroing was
    # one debug write per 4 bytes (110 KB for nbCode = 27 500 round trips,
    # seconds on the device -- the original launcher used calloc for this).
    zeroed = False
    blk = call(CALLOC, (end + 3) & ~3, 1)
    if blk:
        zeroed = True
    else:
        blk = call(MALLOC, (end + 3) & ~3)
    if not blk:
        fail("out of memory")
        return
    appdir_buf = call(MALLOC, 96)
    if not appdir_buf:
        call(FREE, blk)
        fail("out of memory")
        return

    if not read_code_direct(blk, base_rel + 4 * nrel, code_size):
        # fallback: Python copy (one debug write per 4 bytes)
        try:
            img = read_file(IMAGE)
        except OSError:
            call(FREE, blk)
            call(FREE, appdir_buf)
            fail("cannot open " + IMAGE)
            return
        code = img[base_rel + 4 * nrel:]
        if len(code) != code_size:
            call(FREE, blk)
            call(FREE, appdir_buf)
            fail("container says %d bytes, found %d" % (code_size, len(code)))
            return
        wrb(blk, code)

    # .bss is not in the image; zero it so uninitialised globals start at 0.
    # (calloc already did: only the malloc fallback still pays the loop)
    if not zeroed:
        for off in range(0, bss_size, 4):
            wr(blk + bss_off + off, 0)

    # rebase: the loader adds where the image actually landed
    for i in range(nrel):
        off = struct.unpack("<I", relocs[4 * i:4 * i + 4])[0]
        wr(blk + off, (word(blk + off) + blk) & 0xFFFFFFFF)

    wrb(appdir_buf, ("C:\\DATA\\" + APP + ".hpappdir").encode() + b"\x00")
    wrb(blk, struct.pack("<IIII", BOOT_MAGIC, appdir_buf, 0, ARENA))

    # Flush the caches over the freshly written image BEFORE entering it: the
    # heap reuses addresses between launches, and a stale instruction-cache line
    # means we would run the previous occupant's code.  Same ritual PrimeONS
    # performs, and the reason it never shows "works sometimes".
    # Only what fread wrote needs the clean: the code (and .data/.rodata)
    # range.  .bss was zeroed by calloc and is read through the D-cache, so
    # cleaning it was a whole extra pass of clean_line calls for nothing.
    nflush = code_size if zeroed else (end + 3) & ~3
    if not flush_code_blob(blk, nflush):
        flush_code(blk, nflush)

    print("[loader] %s: %d B at 0x%08X, %d reloc(s)" % (APP, code_size, blk, nrel))
    rc = call(blk + entry_off)
    print("[loader] %s returned %d" % (APP, rc))

    call(FREE, appdir_buf)

    # The runtime may report that the firmware could still be executing inside
    # the image (an event callback that had not returned yet).  Freeing it then
    # is a machine restart; keeping one block for this session is not.
    flags = word(blk + 16)
    if flags & 1:
        print("[loader] image kept: firmware may still be inside it")
    else:
        call(FREE, blk)


main()
