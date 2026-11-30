"""Disassembles every code object of code.jsonl (from heapcode.py index) into <dump dir>/logic.dis.
Game bytecode layout: N opcodes, 0x6A, then one argument byte per opcode (two for jump opcodes:
low byte = target/delta in instructions, high byte = the same position in the argument area)."""
import sys, json
D = sys.argv[1]
om = {int(k): v for k, v in json.load(open(D + '/opmap.json')).items()}
JREL = {'JUMP_FORWARD', 'FOR_ITER', 'SETUP_LOOP', 'SETUP_EXCEPT', 'SETUP_FINALLY', 'SETUP_WITH', 'SETUP_ASYNC_WITH'}
JABS = {'JUMP_ABSOLUTE', 'POP_JUMP_IF_FALSE', 'POP_JUMP_IF_TRUE', 'JUMP_IF_FALSE_OR_POP', 'JUMP_IF_TRUE_OR_POP', 'CONTINUE_LOOP'}
WIDE = {195, 217, 197, 140, 236, 110, 208, 240, 118, 151, 185, 220}
CMP = ['<', '<=', '==', '!=', '>', '>=', 'in', 'not in', 'is', 'is not', 'exc match', 'BAD']
def short(v):
    s = json.dumps(v, ensure_ascii=False)
    return s if len(s) < 160 else s[:157] + '...'
def dis(c):
    raw = bytes.fromhex(c['code'])
    try: n = raw.index(0x6A)
    except ValueError: return ['  <no separator>']
    # the separator value can also be an opcode; pick the split where the argument area length fits
    cands = [i for i in range(len(raw)) if raw[i] == 0x6A and len(raw) - i - 1 == i + sum(1 for o in raw[:i] if o in WIDE)]
    if not cands: return ['  <layout mismatch> ' + raw.hex()]
    n = cands[0]; p = n + 1; out = []
    names, consts, var = c['names'] or [], c['consts'] or [], c['varnames'] or []
    cells = (c.get('cell') or []) + (c.get('free') or [])
    ext = 0
    for i in range(n):
        o = raw[i]; name = om.get(o, 'OP_%d' % o)
        if o == 118:   # EXTENDED_ARG: its low byte is the high part of the next instruction's argument
            ext = raw[p] << 8; p += 2
            out.append('  %3d EXTENDED_ARG' % i); continue
        if o in WIDE:
            a = raw[p] + ext; hi = raw[p + 1]; p += 2; ext = 0
            note = '-> %d' % (i + 1 + a if name in JREL else a) if name in JREL | JABS else 'lo=%d hi=%d' % (a, hi)
        else:
            a = raw[p] + ext; p += 1; note = ''; ext = 0
            if name in ('LOAD_ATTR', 'STORE_ATTR', 'LOAD_GLOBAL', 'IMPORT_NAME', 'IMPORT_FROM', 'LOAD_NAME', 'STORE_NAME', 'DELETE_ATTR', 'STORE_GLOBAL', 'LOAD_METHOD'):
                note = names[a] if a < len(names) and isinstance(names, list) else '?'
            elif name == 'LOAD_CONST': note = short(consts[a]) if a < len(consts) else '?'
            elif name in ('LOAD_FAST', 'STORE_FAST', 'DELETE_FAST'): note = var[a] if a < len(var) else '?'
            elif name in ('LOAD_DEREF', 'STORE_DEREF', 'LOAD_CLOSURE'): note = cells[a] if a < len(cells) else '?'
            elif name == 'COMPARE_OP': note = CMP[a] if a < len(CMP) else '?'
            elif name.startswith('OP_'): note = 'arg=%d name?=%s const?=%s' % (a, names[a] if a < len(names) else '-', short(consts[a]) if a < len(consts) else '-')
            elif a and name not in ('RETURN_VALUE', 'POP_TOP'): note = str(a)
        out.append('  %3d %-22s %s' % (i, name, note))
    return out
recs = [json.loads(l) for l in open(D + '/code.jsonl', encoding='utf-8')]
recs.sort(key=lambda c: (c['file'], c['line'], c['name']))
unknown = {}
with open(D + '/logic.dis', 'w', encoding='utf-8') as f:
    for c in recs:
        f.write('\n### %s :: %s  line %d  args(%d)=%s  @%s\n' % (c['file'], c['name'], c['line'], c['argc'], ','.join(str(v) for v in (c['varnames'] if isinstance(c['varnames'], list) else [])[:c['argc']]), c['addr']))
        lines = dis(c)
        for l in lines:
            if ' OP_' in l: unknown[l.split()[1]] = unknown.get(l.split()[1], 0) + 1
        f.write('\n'.join(lines) + '\n')
print(len(recs), 'functions; unknown opcodes:', sorted(unknown.items(), key=lambda x: -x[1]))
