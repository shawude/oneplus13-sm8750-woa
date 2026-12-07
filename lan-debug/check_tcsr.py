import pathlib, struct
data = pathlib.Path(r'D:\op13-woa\op13_running.dtb').read_bytes()
magic, totalsize, off_struct, off_strings, off_mem_rsvmap, ver, last_comp, boot_cpu, sz_strings, sz_struct = struct.unpack('>10I', data[:40])
def get_str(off): return data[off_strings+off:data.index(b'\x00', off_strings+off)].decode('ascii','replace')
pos, end, stack, nodes = off_struct, off_struct+sz_struct, [], {}
while pos < end:
    tok = struct.unpack('>I', data[pos:pos+4])[0]; pos += 4
    if tok == 1:
        z = data.index(b'\x00', pos); name = data[pos:z].decode('ascii','replace'); pos = (z+4)&~3
        stack.append(name); nodes['/' + '/'.join(p for p in stack if p)] = {}
    elif tok == 2: stack.pop()
    elif tok == 3:
        plen, nameoff = struct.unpack('>II', data[pos:pos+8]); pos += 8
        pval = data[pos:pos+plen]; pos = (pos+plen+3)&~3
        nodes['/' + '/'.join(x for x in stack if x)][get_str(nameoff)] = pval
    elif tok == 9: break

for p, props in sorted(nodes.items()):
    c = props.get('compatible', b'').decode('ascii', 'ignore')
    if any(x in c for x in ('tcsr', 'rpmh-clk', 'pci-msm')):
        reg = props.get('reg', b'')
        rv = [hex(x) for x in struct.unpack(f'>{len(reg)//4}I', reg)] if len(reg) <= 32 and len(reg) % 4 == 0 else f'len={len(reg)}'
        print(p, 'compat=', c, 'reg=', rv)
