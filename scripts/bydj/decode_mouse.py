data = open(r'D:\op13-woa\Op13SynaTouch\build-arm64\NxSynaTouch.sys', 'rb').read()
m = 53065
raw = data[m:m + 58]
print('raw:', raw.hex())
names = {
    0x04: 'UsagePage', 0x08: 'Usage', 0x14: 'LogicalMin', 0x24: 'LogicalMax',
    0x34: 'PhysicalMin', 0x44: 'PhysicalMax', 0x54: 'UnitExp', 0x64: 'Unit',
    0x74: 'ReportSize', 0x84: 'ReportID', 0x94: 'ReportCount',
    0xB4: 'Feature', 0xA4: 'Collection', 0xC0: 'EndCollection',
    0x80: 'Input', 0x90: 'Output', 0xB0: 'Feature',
}
j = 0
while j < len(raw):
    pre = raw[j]
    size = [0, 1, 2, 4][pre & 3]
    tag = pre & 0xFC
    body = raw[j + 1:j + 1 + size]
    val = int.from_bytes(body, 'little') if body else None
    label = names.get(tag, hex(tag))
    print('%02x %-8s %-14s %s' % (pre, body.hex(), label, val if val is not None else ''))
    j += 1 + size
