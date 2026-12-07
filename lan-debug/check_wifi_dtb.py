import pathlib, struct
data = pathlib.Path(r'D:\op13-woa\op13_running.dtb').read_bytes()
magic, totalsize, off_struct, off_strings, off_mem_rsvmap, ver, last_comp, boot_cpu, sz_strings, sz_struct = struct.unpack('>10I', data[:40])
def get_str(off): return data[off_strings+off:data.index(b'\x00', off_strings+off)].decode('ascii','replace')
pos, end, stack, nodes, ph = off_struct, off_struct+sz_struct, [], {}, {}
while pos < end:
    tok = struct.unpack('>I', data[pos:pos+4])[0]; pos += 4
    if tok == 1:
        z = data.index(b'\x00', pos); name = data[pos:z].decode('ascii','replace'); pos = (z+4)&~3
        stack.append(name); nodes['/' + '/'.join(p for p in stack if p)] = {}
    elif tok == 2: stack.pop()
    elif tok == 3:
        plen, nameoff = struct.unpack('>II', data[pos:pos+8]); pos += 8
        pval = data[pos:pos+plen]; pos = (pos+plen+3)&~3
        p = '/' + '/'.join(x for x in stack if x); pn = get_str(nameoff)
        nodes[p][pn] = pval
        if pn == 'phandle' and plen == 4: ph[struct.unpack('>I', pval)[0]] = p
    elif tok == 9: break

for target in ['/soc/qcom,cnss-peach@b0000000', '/soc/pcie@1c00000']:
    print('===', target)
    for k, v in sorted(nodes.get(target, {}).items()):
        if any(x in k for x in ('clock', 'vreg', 'supply', 'phy-seq', 'pdc', 'rfclk', 'clk', 'info', 'tcsr')):
            if k == 'qcom,phy-sequence':
                u = struct.unpack(f'>{len(v)//4}I', v)
                print(f'  {k}: {len(u)//3} entries')
            elif k.endswith('-names'):
                print(f'  {k} = {[s.decode() for s in v.split(b"\x00") if s]}')
            elif k.endswith('-supply') and len(v) == 4:
                t = ph.get(struct.unpack('>I', v)[0], '?')
                rn = nodes.get(t, {}).get('regulator-name', b'').rstrip(b'\x00').decode('ascii','ignore')
                print(f'  {k} = {t} ({rn})')
            elif len(v) <= 48 and len(v) % 4 == 0:
                print(f'  {k} = {[hex(x) for x in struct.unpack(f">{len(v)//4}I", v)]}')
            else:
                print(f'  {k} (len={len(v)}) = {v[:80]}')
