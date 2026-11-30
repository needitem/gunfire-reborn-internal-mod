"""Compact view of functions in logic.dis.  fn.py <dump dir> <file-substr> <name-regex> [max]
   fn.py <dump dir> --refs <regex>   functions that mention a name/const (one line each)"""
import sys, re
D = sys.argv[1]
ABB = {'LOAD_FAST': '', 'LOAD_GLOBAL': 'g:', 'LOAD_ATTR': '.', 'LOAD_CONST': '#', 'STORE_FAST': '=>', 'STORE_ATTR': '=>.', 'CALL_FUNCTION': 'CALL',
       'POP_JUMP_IF_FALSE': 'IFNOT', 'POP_JUMP_IF_TRUE': 'IF', 'RETURN_VALUE': 'RET', 'COMPARE_OP': 'CMP', 'BINARY_SUBSCR': '[]', 'POP_TOP': 'POP',
       'JUMP_FORWARD': 'JMP', 'JUMP_ABSOLUTE': 'JMP', 'BINARY_ADD': '+', 'BINARY_SUBTRACT': '-', 'BINARY_MULTIPLY': '*', 'STORE_SUBSCR': '[]=',
       'INPLACE_ADD': '+=', 'INPLACE_SUBTRACT': '-=', 'CALL_FUNCTION_KW': 'CALLKW', 'LOAD_DEREF': 'd:', 'STORE_DEREF': '=>d:'}
def blocks():
    head, body = None, []
    for l in open(D + '/logic.dis', encoding='utf-8'):
        if l.startswith('### '):
            if head: yield head, body
            head, body = l.strip(), []
        elif l.strip(): body.append(l.rstrip('\n'))
    if head: yield head, body
def compact(body):
    out, row = [], []
    targets = set(int(m.group(1)) for l in body for m in [re.search(r'-> (\d+)', l)] if m)
    for l in body:
        p = l.split(None, 2)
        if len(p) < 2 or not p[0].isdigit(): out.append(l); continue
        i, op, note = int(p[0]), p[1], (p[2] if len(p) > 2 else '')
        if op in ABB and op.startswith(('LOAD', 'STORE')): tok = ABB[op] + note
        elif op in ABB: tok = (ABB[op] + ' ' + note).strip()
        else: tok = (op + ' ' + note).strip()
        if i in targets:
            if row: out.append(' '.join(row)); row = []
            tok = '[%d] %s' % (i, tok)
        row.append(tok)
        if op in ('STORE_FAST', 'STORE_ATTR', 'POP_TOP', 'RETURN_VALUE', 'POP_JUMP_IF_FALSE', 'POP_JUMP_IF_TRUE', 'JUMP_FORWARD', 'JUMP_ABSOLUTE', 'STORE_SUBSCR', 'STORE_DEREF', 'FOR_ITER'):
            out.append(' '.join(row)); row = []
    if row: out.append(' '.join(row))
    return out
if sys.argv[2] == '--refs':
    rx = re.compile(sys.argv[3])
    for h, b in blocks():
        hits = sorted(set(m.group(0) for l in b for m in [rx.search(l)] if m))
        if hits or rx.search(h): print(h[4:].split('  @')[0], '|', ','.join(hits)[:120])
else:
    rx = re.compile(sys.argv[3]); n = 0; mx = int(sys.argv[4]) if len(sys.argv) > 4 else 6
    for h, b in blocks():
        f, name = h[4:].split(' :: ')[0], h.split(' :: ')[1].split('  line')[0]
        if sys.argv[2] in f and rx.fullmatch(name):
            print(h.split('  @')[0]); print('\n'.join('  ' + x for x in compact(b))); n += 1
            if n >= mx: break
