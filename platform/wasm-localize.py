#!/usr/bin/env python3
"""Make symbols of a WebAssembly object file local, as objcopy's
--localize-symbols does for ELF; Emscripten's llvm-objcopy does not offer it
for WebAssembly. Used by the web build to merge a second game into the
nnbuild program (GNUmakefile, MERGE_RULE): the second game's objects are
linked into one relocatable object (wasm-ld -r), and every name it defines
that the first game also defines is made local, so the two copies no longer
collide.

    wasm-localize.py <names file> <input.o> <output.o>

<names file> has one symbol name a line. Besides localizing, the object's
COMDAT groups are dropped (as ld -r --force-group-allocation does for ELF):
otherwise the final link keeps one copy of an inline function or table per
group name, and a localized copy could lose its body to the other game's.
"""
import sys

WASM_SEC_CUSTOM = 0
SUB_COMDAT_INFO = 7
SUB_SYMBOL_TABLE = 8
SYM_FUNCTION, SYM_DATA, SYM_GLOBAL, SYM_SECTION, SYM_TAG, SYM_TABLE = range(6)
F_WEAK, F_LOCAL, F_UNDEFINED, F_EXPLICIT_NAME = 0x1, 0x2, 0x10, 0x40


def uleb(buf, pos):
    result = shift = 0
    while True:
        b = buf[pos]
        pos += 1
        result |= (b & 0x7f) << shift
        shift += 7
        if not b & 0x80:
            return result, pos


def enc(value):
    out = bytearray()
    while True:
        b = value & 0x7f
        value >>= 7
        if value:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def name_at(buf, pos):
    n, pos = uleb(buf, pos)
    return buf[pos:pos + n].decode('utf-8', 'replace'), pos + n


def rewrite_symbols(payload, hide):
    count, pos = uleb(payload, 0)
    out = bytearray(enc(count))
    localized = 0
    for _ in range(count):
        kind = payload[pos]
        pos += 1
        flags, pos = uleb(payload, pos)
        start = pos
        name = None
        if kind in (SYM_FUNCTION, SYM_GLOBAL, SYM_TAG, SYM_TABLE):
            _, pos = uleb(payload, pos)
            if not flags & F_UNDEFINED or flags & F_EXPLICIT_NAME:
                name, pos = name_at(payload, pos)
        elif kind == SYM_DATA:
            name, pos = name_at(payload, pos)
            if not flags & F_UNDEFINED:
                for _ in range(3):  # segment, offset, size
                    _, pos = uleb(payload, pos)
        elif kind == SYM_SECTION:
            _, pos = uleb(payload, pos)
        else:
            sys.exit('wasm-localize: unknown symbol kind %d' % kind)
        if name is not None and name in hide and not flags & F_UNDEFINED:
            flags = (flags & ~(F_WEAK | F_LOCAL)) | F_LOCAL
            localized += 1
        out.append(kind)
        out += enc(flags)
        out += payload[start:pos]
    return bytes(out), localized


def rewrite_linking(body, hide):
    version, pos = uleb(body, 0)
    out = bytearray(enc(version))
    localized = dropped = 0
    while pos < len(body):
        sub = body[pos]
        size, pos = uleb(body, pos + 1)
        payload = body[pos:pos + size]
        pos += size
        if sub == SUB_COMDAT_INFO:
            dropped += 1
            continue
        if sub == SUB_SYMBOL_TABLE:
            payload, localized = rewrite_symbols(payload, hide)
        out.append(sub)
        out += enc(len(payload))
        out += payload
    return bytes(out), localized, dropped


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    with open(sys.argv[1]) as f:
        hide = {line.strip() for line in f if line.strip()}
    data = open(sys.argv[2], 'rb').read()
    if data[:4] != b'\0asm':
        sys.exit('wasm-localize: %s is not a WebAssembly object' % sys.argv[2])
    out = bytearray(data[:8])
    pos = 8
    found = False
    while pos < len(data):
        sec = data[pos]
        size, body_start = uleb(data, pos + 1)
        end = body_start + size
        if sec == WASM_SEC_CUSTOM:
            name, name_end = name_at(data, body_start)
            if name == 'linking':
                body, localized, dropped = rewrite_linking(data[name_end:end], hide)
                content = data[body_start:name_end] + body
                out.append(sec)
                out += enc(len(content))
                out += content
                pos = end
                found = True
                continue
        out += data[pos:end]
        pos = end
    if not found:
        sys.exit('wasm-localize: %s has no linking section (not a relocatable object?)' % sys.argv[2])
    open(sys.argv[3], 'wb').write(out)
    print('wasm-localize: %d symbol(s) made local, %d COMDAT group list(s) dropped' % (localized, dropped))


if __name__ == '__main__':
    main()
