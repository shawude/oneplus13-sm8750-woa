import pathlib, struct, re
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

raw = nodes['/soc/pcie@1c00000']['qcom,phy-sequence']
u = struct.unpack(f'>{len(raw)//4}I', raw)
op13_seq = [(u[i], u[i+1]) for i in range(0, len(u), 3)]
hdr = pathlib.Path(r'D:\op13-woa\WOA-Driver-Piano\PianoWcn7860\PaganiWifiTables.h').read_text()
m = re.search(r'kSequence\[\] = \{(.*?)\};', hdr, re.S)
pag_seq = [(int(a,16), int(b,16)) for a,b in re.findall(r'\{(0x[0x0-9a-fA-F]+),\s*(0x[0-9a-fA-F]+)\}', m.group(1))]
print(f'op13_seq={len(op13_seq)}, pag_seq={len(pag_seq)}')
diffs = [(i, (hex(op13_seq[i][0]), hex(op13_seq[i][1])), (hex(pag_seq[i][0]), hex(pag_seq[i][1]))) for i in range(min(len(op13_seq), len(pag_seq))) if op13_seq[i] != pag_seq[i]]
print('diffs:', diffs[:20])
