"""Append named data to a single ARM64 SACX v2 container without changing its slice."""
import argparse
from pathlib import Path
import re
import struct
import zlib

FAT = struct.Struct("<4sHH6I")
SLICE = struct.Struct("<6I")
ENTRY = struct.Struct("<64sIII")
HEADER = struct.Struct("<4sIII")
MAX_PACKAGE = 32 << 20
MAX_DATA = 8 << 20


def bundle(base, directory):
    if len(base) < FAT.size or len(base) > MAX_PACKAGE:
        raise ValueError("invalid SACX size")
    magic, version, size, flags, crc, table, count, off, length = FAT.unpack_from(base)
    if (magic, version, size, flags, count, off, length) != (b"SACX", 2, 32, 0, 1, 0, 0):
        raise ValueError("expected a plain single-slice SACX v2 file")
    if table < size or table + SLICE.size > len(base):
        raise ValueError("bad slice directory")
    arch, kind, start, n, _, _ = SLICE.unpack_from(base, table)
    if arch != 0xAA64 or kind != 1 or start < table + SLICE.size or n < 64 or start + n > len(base):
        raise ValueError("expected a native ARM64 slice")
    output = bytearray(base)
    struct.pack_into("<I", output, 12, 0)
    if zlib.crc32(output) != crc:
        raise ValueError("base container checksum mismatch")
    if not directory.is_dir():
        raise ValueError("missing resource directory")
    entries, data, seen = bytearray(), bytearray(), set()
    for path in sorted(directory.rglob("*")):
        if path.is_symlink() or not path.resolve().is_relative_to(directory.resolve()):
            raise ValueError(f"resource links unsupported: {path}")
        if path.is_dir():
            continue
        name = path.relative_to(directory).as_posix()
        if len(name) > 63 or not re.fullmatch(r"[A-Za-z0-9_. /+-]+", name) or name.lower() in seen:
            raise ValueError(f"invalid or duplicate resource: {name}")
        seen.add(name.lower())
        if len(seen) > 32 or not path.is_file() or not 0 < path.stat().st_size <= MAX_DATA - len(data):
            raise ValueError(f"resource count or size limit: {name}")
        content = path.read_bytes()
        if not content or len(content) + len(data) > MAX_DATA:
            raise ValueError("invalid resource size")
        if name.lower() == "app.ini" and (len(content) > 512 or b"\0" in content):
            raise ValueError("app.ini must be text of at most 512 bytes")
        entries += ENTRY.pack(name.encode("ascii"), len(data), len(content), zlib.crc32(content))
        data += content
    if not seen:
        raise ValueError("empty resource directory")
    section = HEADER.pack(b"RES1",len(seen),len(data),zlib.crc32(entries)) + entries + data
    if len(output) + len(section) > MAX_PACKAGE:
        raise ValueError("package exceeds the 32 MiB runtime limit")
    struct.pack_into("<I", output, 8, 1)
    struct.pack_into("<II", output, 24, len(output), len(section))
    output += section
    struct.pack_into("<I", output, 12, zlib.crc32(output))
    return output


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.output.resolve() == args.base.resolve() or args.output.resolve().is_relative_to(args.directory.resolve()):
        parser.error("use a separate output outside the resource directory")
    try:
        result = bundle(args.base.read_bytes(), args.directory)
        args.output.write_bytes(result)
    except (ValueError, OSError) as error:
        parser.error(str(error))
