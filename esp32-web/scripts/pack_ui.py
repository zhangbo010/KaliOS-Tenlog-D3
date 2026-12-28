#!/usr/bin/env python3
"""Compress slicer.js and mainsail_ui.html into PROGMEM gzip headers for ESP32."""
import gzip
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def pack(src_name: str, dst_rel: str, symbol: str) -> None:
    raw = (ROOT / src_name).read_bytes()
    gz = gzip.compress(raw, compresslevel=9, mtime=0)
    lines = [
        "#pragma once",
        "#include <pgmspace.h>",
        f"static const size_t {symbol}_LEN = {len(gz)};",
        f"static const uint8_t {symbol}[] PROGMEM = {{",
    ]
    for i in range(0, len(gz), 20):
        lines.append("  " + ",".join(f"0x{b:02x}" for b in gz[i : i + 20]) + ",")
    lines.append("};")
    out = ROOT / dst_rel
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"{src_name}: {len(raw)} B -> {dst_rel}: {len(gz)} B gz")


if __name__ == "__main__":
    pack("slicer.js", "include/slicer_js_gz.h", "SLICER_JS_GZ")
    pack("mainsail_ui.html", "include/mainsail_html_gz.h", "MAINSAIL_HTML_GZ")
