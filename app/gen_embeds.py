#!/usr/bin/env python3
# generates files.c: the three original .lua files as byte arrays + the cp1251 table
import os

here = os.path.dirname(os.path.abspath(__file__))


def emit(name, data):
    print("const unsigned int %s_len = %d;" % (name, len(data)))
    print("const unsigned char %s[] = {" % name)
    for i in range(0, len(data), 20):
        chunk = data[i:i + 20]
        print("  " + ",".join("0x%02x" % b for b in chunk) + ",")
    print("};")


print("#include <stdint.h>")
for name, fname in (("emb_121", "121.lua"), ("emb_buba", "buba.lua"), ("emb_viewer", "viewer.lua")):
    emit(name, open(os.path.join(here, "..", fname), "rb").read())

chars = []
for i in range(128, 256):
    try:
        chars.append(bytes([i]).decode("cp1251"))
    except UnicodeDecodeError:
        chars.append("\u02dc")
print("const uint16_t cp1251_uni[128] = {")
print("  " + ",".join("0x%04x" % ord(c) for c in chars))
print("};")
