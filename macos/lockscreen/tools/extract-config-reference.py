#!/usr/bin/env python3
"""Extract evidence from a supplied PE; this does not execute or decompile it."""
import argparse
import hashlib
import json
import re
import struct
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("executable", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()
data = args.executable.read_bytes()
u16 = lambda o: struct.unpack_from("<H", data, o)[0]
u32 = lambda o: struct.unpack_from("<I", data, o)[0]
pe = u32(60)
assert data[:2] == b"MZ" and data[pe:pe+4] == b"PE\0\0"
optional = pe+24
assert u16(optional) == 0x20b, "expected PE32+"
base = struct.unpack_from("<Q", data, optional+24)[0]
sections = []
for i in range(u16(pe+6)):
    o = optional+u16(pe+20)+40*i
    virtual_size, rva, size, raw = struct.unpack_from("<IIII", data, o+8)
    sections.append(dict(name=data[o:o+8].rstrip(b"\0").decode(), rva=rva,
                         size=size, offset=raw, virtual_size=virtual_size))
chunks = []
for section in sections:
    if section["name"] != ".rdata":
        continue
    start = pos = section["offset"]
    for part in data[start:start+section["size"]].split(b"\0"):
        try:
            text = part.decode("utf-8")
        except UnicodeDecodeError:
            text = ""
        if len(text)>3 and all(c.isprintable() or c in "\r\n\t" for c in text):
            if "\n" in text or re.fullmatch("[a-z][a-z_0-9]+", text) or re.search("[\u4e00-\u9fff]", text):
                chunks.append(dict(offset=hex(pos), va=hex(base+section["rva"]+pos-start), text=text))
        pos += len(part)+1
blocks = [c for c in chunks if "\n" in c["text"] and
          ("#" in c["text"] or re.search(r"^\w+=", c["text"]))]
defaults = [dict(key=key, value=value, fragment_va=c["va"])
            for c in blocks for key, value in
            re.findall(r"^([a-z][a-z_0-9]*)=([^\r\n]*)", c["text"], re.M)]
args.output.mkdir(parents=True, exist_ok=True)
def save(name, value):
    (args.output/name).write_text(json.dumps(value, ensure_ascii=False, indent=2)+"\n")
save("strings-utf8.json", chunks)
save("embedded-defaults.json", defaults)
save("metadata.json", dict(sha256=hashlib.sha256(data).hexdigest(),
     machine=hex(u16(pe+4)), image_base=hex(base), sections=sections,
     clr_directory_rva=hex(u32(optional+112+14*8)),
     fragment_count=len(blocks), literal_assignment_count=len(defaults)))
(args.output/"embedded-config-fragments.txt").write_text("\n\n".join(
    "=== "+c["va"]+" ===\n"+c["text"] for c in blocks)+"\n")
print(f"Extracted {len(blocks)} fragments and {len(defaults)} literal assignments")
