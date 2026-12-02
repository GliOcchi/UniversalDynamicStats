"""Compile the authored AVM1 wrapper and identify its insertion point in the installed movie."""

import hashlib
from pathlib import Path
import struct
import subprocess
import sys


def tags(data):
    """Read the root timeline through the first End tag."""
    offset = 8 + (5 + 4 * (data[8] >> 3) + 7) // 8 + 4
    while offset + 2 <= len(data):
        start = offset
        header, = struct.unpack_from("<H", data, offset)
        offset += 2
        size = header & 63
        if size == 63:
            size, = struct.unpack_from("<I", data, offset)
            offset += 4
        kind = header >> 6
        offset += size
        if offset > len(data):
            raise ValueError("truncated SWF tag")
        yield kind, start, offset
        if kind == 0:
            return


def fingerprint(data):
    result = 14695981039346656037
    for byte in data:
        result = ((result ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return result


def audited_movie(export):
    # This audited export has the RawData ArrayProperty first. The property size
    # includes the four-byte element count. Subsequent serialized fields are not GFX.
    property_size, array_index, count = struct.unpack_from("<III", export, 20)
    if array_index != 0 or property_size != count + 4 or 32 + count > len(export):
        raise ValueError("the Enhanced Inventory RawData property has an unexpected layout")
    movie = export[32 : 32 + count]
    if movie[:3] != b"GFX" or struct.unpack_from("<I", movie, 4)[0] != count:
        raise ValueError("expected an uncompressed Enhanced Inventory GFX movie")
    if hashlib.sha256(movie).hexdigest() != "a86f30f8119cc19502ac052393f252acd6116a3e5b709515455807b3c1fad4cb":
        raise ValueError("the installed Enhanced Inventory movie differs from the audited 0.4.4 movie")
    return movie


def main():
    ffdec, source, reference, output, *trace = (Path(arg).resolve() for arg in sys.argv[1:])
    if len(trace) > 1:
        raise ValueError("expected at most one diagnostic script")
    work = output.parent / "Preview"
    script = work / "scripts" / "frame_1" / "DoAction.as"
    script.parent.mkdir(parents=True, exist_ok=True)
    source_bytes = source.read_bytes()
    if trace:
        source_bytes += b"\n" + trace[0].read_bytes()
    script.write_bytes(source_bytes)

    # One empty DoAction followed by ShowFrame and End.
    body = bytes.fromhex("08 00 00 0c 01 00 01 03 00 40 00 00 00")
    fixture = work / "empty.swf"
    fixture.write_bytes(b"FWS\x08" + struct.pack("<I", len(body) + 8) + body)
    compiled = work / "compiled.swf"
    subprocess.run(
        ["java", "-jar", str(ffdec), "-importScript", str(fixture), str(compiled), str(work / "scripts")],
        check=True,
    )
    wrapper = compiled.read_bytes()
    action, = [wrapper[start:end] for kind, start, end in tags(wrapper) if kind == 12]
    if len(action) <= 3 or b"udsp" not in action or b"udsOriginalRows" not in action:
        raise ValueError("compiled attachment preview is missing")
    if trace and b"udsPreviewTrace" not in action:
        raise ValueError("compiled preview trace is missing")

    movie = audited_movie(reference.read_bytes())
    digest = fingerprint(movie)
    insertion = next(start for kind, start, _ in tags(movie) if kind == 1)
    output.write_text(
        "#pragma once\n#include <cstdint>\n\nnamespace uds::le1 {\n"
        f"inline constexpr unsigned movieSize = {len(movie)};\n"
        f"inline constexpr unsigned previewInsertion = {insertion};\n"
        f"inline constexpr std::uint64_t movieFingerprint = 0x{digest:016x}ULL;\n"
        "inline constexpr unsigned char previewAction[] = {\n"
        + "".join(
            "    " + ", ".join(f"0x{byte:02x}" for byte in action[i:i + 16]) + ",\n"
            for i in range(0, len(action), 16)
        )
        + "};\n}\n",
        encoding="ascii",
    )
    patched = bytearray(movie[:insertion] + action + movie[insertion:])
    struct.pack_into("<I", patched, 4, len(patched))
    (work / "preview-fixture.gfx").write_bytes(patched)


if __name__ == "__main__":
    main()
