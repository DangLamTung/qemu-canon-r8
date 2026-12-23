"""Decodes raw 80-byte entries of Canon's DebugMsg RAM ring (EOS R8 1.5.0) including the argument values.

Entry: +0 u32 seq, +4 u32 time in us, +8 0xFF, +9 class, +10 level, +11 69-byte text area.
ROM E011FEB4 copies the format text to the start of the text area and stores the arguments from its end
backwards: 4 bytes each, 8 bytes for %ll. %s is already expanded in the text.

  python3 crm_ring_decode.py RING.BIN            decode a raw dump (a multiple of 80 bytes)
  python3 crm_ring_decode.py --selftest ROM1.BIN compare with Canon's own packer, run in Unicorn
"""
import re, struct, sys

AREA = 69
SPEC = re.compile(r'%#?\+?[0 ]?(?:[1-9][0-9]?)?(ll|l)?([a-zA-Z])?')


def decode_text(area):
    text = area.split(b'\0')[0].decode('latin1')
    end, out, pos = AREA, [], 0
    for m in SPEC.finditer(text):
        out.append(text[pos:m.start()])
        pos = m.end()
        size = 8 if m.group(1) == 'll' else 4
        # Same limits as the ROM: no value is stored once it would touch the text.
        written = len(text[:m.end(1) if m.group(1) else (m.start(2) if m.group(2) else m.end())])
        if written >= end - size - 1 or not m.group(2):
            out.append(m.group(0) + '<?>')
            break
        end -= size
        v = int.from_bytes(area[end:end + size], 'little')
        c = m.group(2)
        if c in 'di' and v >> (size * 8 - 1):
            v -= 1 << (size * 8)
        out.append(('%#x' if c in 'xXp' else '%d') % v)
    else:
        return ''.join(out) + text[pos:]
    return ''.join(out) + text[pos:]


def decode_ring(data):
    rows = []
    for i in range(0, len(data) - 79, 80):
        seq, us = struct.unpack_from('<II', data, i)
        if seq and data[i + 8] == 0xFF:
            rows.append((seq, us, data[i + 9], data[i + 10], decode_text(data[i + 11:i + 80])))
    return sorted(rows)


def selftest(rom):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB
    from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP
    u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    u.mem_map(0xE0000000, 0x2000000)
    u.mem_write(0xE0000000, open(rom, 'rb').read(0x2000000))
    u.mem_map(0, 0x100000)
    cases = [
        (0xE07BB744, [('Q', 0x1393EC00), ('I', 0xB61A80)]),                      # MVR_GetInputBufferCRM
        (0xE053D984, [('I', 1), ('Q', 493), ('I', 0)]),                          # FirstExposure
        (0xE05E2E1C, [('I', x) for x in (7, 97, 1, 3760, 2116, 1, 0xCAFE, 5, 6)]),  # StartQEncode
        (0xE053D9CC, [('Q', 2 ** 33 + 5), ('I', 3)]),                            # FExp Alc
        (0xE05E2E54, []),                                                        # Wait BuffFull...
    ]
    bad = 0
    for fmt, args in cases:
        blob = b''
        for t, v in args:
            if t == 'Q':
                blob += b'\0' * (-len(blob) % 8)
            blob += struct.pack('<' + t, v)
        u.mem_write(0x1000, b'\0' * 512)
        u.mem_write(0x2000, blob + b'\0' * 16)
        for r, v in ((UC_ARM_REG_R0, 0x1003), (UC_ARM_REG_R1, AREA), (UC_ARM_REG_R2, fmt), (UC_ARM_REG_R3, 0x2000),
                     (UC_ARM_REG_SP, 0x80000), (UC_ARM_REG_LR, 0x9001)):
            u.reg_write(r, v)
        u.emu_start(0xE011FEB5, 0x9000, count=100000)
        got = decode_text(bytes(u.mem_read(0x1003, AREA)))
        text = bytes(u.mem_read(fmt, 100)).split(b'\0')[0].decode()
        want = text
        for _, v in args:
            want = SPEC.sub(lambda m: ('%#x' if m.group(2) in 'xXp' else '%d') % v, want, count=1)
        # Long messages: the ROM drops the values that no longer fit, and the decoder marks the first of them.
        head = got.split('%')[0] if got.endswith('<?>') else got
        ok = want.startswith(head) if got.endswith('<?>') else got == want
        bad += not ok
        print('ok  ' if ok else 'BAD ', got, '' if ok else '| want ' + want)
    return bad


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--selftest':
        sys.exit(selftest(sys.argv[2]))
    for row in decode_ring(open(sys.argv[1], 'rb').read()):
        print('%d: %d.%03d c=%d l=%d %s' % (row[0], row[1] // 1000, row[1] % 1000, row[2], row[3], row[4]))
