#!/usr/bin/env python3
"""nmpack -- 读/裁剪 nmarkdown 的字体包（NMFONT1）。

为什么需要它：引擎的 `core_font_pack.cpp` 里嵌着 761 KB 的 DejaVu 字体，而
Prime 自己有字体（ROM 里的 Prime Sans）。模块要装进固件堆，761 KB 是最大的一块
死重量。这个工具把包按需裁剪，重新生成 `core_font_pack.cpp`——**只动数据，
不动引擎代码**。

    nmpack.py info  <pack.bin>
    nmpack.py keep  <in.bin> <out.bin> --ids 2,3
    nmpack.py emit-cpp <pack.bin> <out.cpp>

格式（与 src/text/font_pack.cpp 一致）：
    header 52 B: magic[8] "NMFONT1\\0", version u16, header_size u16,
                 file_size u32, face_count u32, face_table u32, range_table u32,
                 range_count u32, string_table u32, string_size u32,
                 payload_offset u32, checksum u32 (offset 44)
    face   40 B: id, role, font_offset, font_size, name_off, name_len,
                 license_off, license_len, first_range, range_count
    range   8 B: first, last
    checksum: FNV-1a over the whole file, with bytes 44..47 treated as zero
"""
import struct
import sys

MAGIC = b"NMFONT1\x00"
HEADER = 52
FACE = 40
RANGE = 8
CHECKSUM_OFF = 44


def fnv1a(data: bytearray) -> int:
    h = 2166136261
    for i, b in enumerate(data):
        if CHECKSUM_OFF <= i < CHECKSUM_OFF + 4:
            b = 0
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


class Pack:
    def __init__(self, raw: bytes):
        self.raw = raw
        (self.version, self.header_size, self.file_size, self.face_count,
         self.face_table, self.range_table, self.range_count,
         self.string_table, self.string_size, self.payload_offset,
         self.checksum) = struct.unpack_from("<HH9I", raw, 8)
        # 44..47 是 checksum，48..51 是保留字（现为 0），头总长 52。
        self.reserved = raw[48:52]
        self.faces = []
        for i in range(self.face_count):
            off = self.face_table + i * FACE
            (fid, role, foff, fsize, noff, nlen, loff, llen,
             first_range, nranges) = struct.unpack_from("<10I", raw, off)
            name = raw[self.string_table + noff:self.string_table + noff + nlen]
            license_ = raw[self.string_table + loff:self.string_table + loff + llen]
            ranges = []
            for r in range(nranges):
                ranges.append(struct.unpack_from(
                    "<II", raw, self.range_table + (first_range + r) * RANGE))
            self.faces.append(dict(id=fid, role=role, data=raw[foff:foff + fsize],
                                   name=name, license=license_, ranges=ranges))

    def info(self):
        for f in self.faces:
            print("face id=%d role=%d size=%d name=%r ranges=%d" % (
                f["id"], f["role"], len(f["data"]), f["name"].decode("latin-1"),
                len(f["ranges"])))


def build(faces, version: int) -> bytes:
    strings = bytearray()
    ranges = []
    for f in faces:
        f["_noff"] = len(strings)
        strings += f["name"]
        f["_loff"] = len(strings)
        strings += f["license"]
        f["_first"] = len(ranges)
        ranges.extend(f["ranges"])

    face_table = HEADER
    range_table = face_table + len(faces) * FACE
    string_table = range_table + len(ranges) * RANGE
    payload_offset = string_table + len(strings)
    if payload_offset & 3:
        payload_offset += 4 - (payload_offset & 3)

    payload = bytearray()
    records = bytearray()
    for f in faces:
        data = f["data"]
        font_offset = payload_offset + len(payload)
        payload += data
        records += struct.pack("<10I", f["id"], f["role"], font_offset, len(data),
                               f["_noff"], len(f["name"]),
                               f["_loff"], len(f["license"]),
                               f["_first"], len(f["ranges"]))

    out = bytearray()
    out += MAGIC
    out += struct.pack("<HH", version, HEADER)
    out += struct.pack("<IIIIIIII", 0, len(faces), face_table, range_table,
                       len(ranges), string_table, len(strings), payload_offset)
    out += struct.pack("<I", 0)          # checksum placeholder
    out += b"\x00\x00\x00\x00"          # reserved
    assert len(out) == HEADER, len(out)
    out += records
    for first, last in ranges:
        out += struct.pack("<II", first, last)
    out += strings
    while len(out) < payload_offset:
        out += b"\x00"
    out += payload
    struct.pack_into("<I", out, 12, len(out))
    struct.pack_into("<I", out, CHECKSUM_OFF, fnv1a(out))
    return bytes(out)


def emit_cpp(pack: bytes, path: str):
    with open(path, "w", encoding="utf-8") as f:
        f.write("/* 由 toolchain/tools/nmpack.py 生成：裁剪过的字体包。\n"
                " * 重新生成： nmpack.py emit-cpp <pack.bin> <本文件>\n"
                " * 不要手改。 */\n")
        f.write('#include "nmarkdown/generated/core_font_pack.h"\n\n')
        f.write("namespace nmarkdown {\n\n")
        f.write("alignas(4) const std::uint8_t kCoreFontPack[] = {\n")
        for i in range(0, len(pack), 16):
            chunk = pack[i:i + 16]
            f.write("    " + ", ".join("0x%02X" % b for b in chunk) + ",\n")
        f.write("};\n\n")
        f.write("const std::size_t kCoreFontPackSize = sizeof(kCoreFontPack);\n\n")
        f.write("}  // namespace nmarkdown\n")


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    cmd = argv[1]
    if cmd == "info":
        Pack(open(argv[2], "rb").read()).info()
        return 0
    if cmd == "keep":
        src, dst = argv[2], argv[3]
        ids = None
        for i, a in enumerate(argv):
            if a == "--ids":
                ids = {int(x) for x in argv[i + 1].split(",")}
        pack = Pack(open(src, "rb").read())
        faces = [f for f in pack.faces if ids is None or f["id"] in ids]
        if not faces:
            print("nmpack: no faces left")
            return 1
        open(dst, "wb").write(build(faces, pack.version))
        print("nmpack: kept %d of %d faces, %d bytes" %
              (len(faces), pack.face_count, len(open(dst, "rb").read())))
        return 0
    if cmd == "emit-cpp":
        emit_cpp(open(argv[2], "rb").read(), argv[3])
        return 0
    print("nmpack: unknown command", cmd)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
