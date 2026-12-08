import sys

def load(path):
    d = {}
    order = []
    for line in open(path, encoding='utf-16', errors='ignore'):
        if not line.startswith('E '):
            continue
        f = line.split()
        pc = int(f[1], 16)
        vals = [int(x, 16) for x in f[2:12]] + [int(f[12], 2)]
        d.setdefault(pc, vals)
        order.append((pc, vals))
    return d, order

emu, eorder = load('build/emu_trace.txt')
py, porder = load('build/py_trace.txt')

names = ['d0', 'd1', 'd2', 'd3', 'd4', 'd5', 'd6', 'a0', 'a1', 'a7', 'ccr']
checked = 0
for pc, ev in eorder:
    if pc not in py or pc == 0x3FE2:
        continue
    pv = py[pc]
    checked += 1
    ev = list(ev)
    pv = list(pv)
    ev[6] &= 0x1F
    pv[6] &= 0x1F
    diffs = [(names[i], ev[i], pv[i]) for i in (0, 1, 2, 3, 4, 5, 6, 7, 10) if ev[i] != pv[i]]
    if diffs:
        print('pc=%06X emu=%08X py=%08X' % (pc, ev[0], pv[0]))
        for n, a, b in diffs:
            print('   %s emu=%X py=%X' % (n, a, b))
        break
else:
    print('no divergence at %d common pcs' % checked)
