"""Offline reader for a heapdump.ps1 dump: indexes every Python 3.6 code object of the game logic.

usage: heapcode.py <dump dir> index            -> writes <dump dir>/code.jsonl (one code object per line)
       heapcode.py <dump dir> grep <regex>     -> code objects whose name/filename/names/consts match
       heapcode.py <dump dir> show <file-substr> <name> -> full record(s), bytecode split into ops/args
"""
import sys, os, re, json, struct, bisect
import numpy as np

RVA = dict(type=0xd7b750, str=0xd6b840, int=0xd72ef0, dict=0xd74890, tuple=0xd73ec0, list=0xd7bdf0,
           code=0xd81ac0, float=0xd78240)

class Mem:
    def __init__(self, d):
        self.dir = d
        base, size = [int(x, 16) for x in open(os.path.join(d, 'module.txt')).read().split()]
        self.base = base
        self.heap = np.memmap(os.path.join(d, 'heap.bin'), dtype=np.uint8, mode='r')
        self.mod = np.memmap(os.path.join(d, 'm1logic4.dll.mem'), dtype=np.uint8, mode='r')
        regs = sorted(tuple(int(x, 16) for x in l.split()) for l in open(os.path.join(d, 'regions.txt')) if l.strip())
        self.regs = regs
        self.starts = [r[0] for r in regs]
        self.T = {k: base + v for k, v in RVA.items()}
        self.modend = base + size

    def read(self, addr, n):
        if self.base <= addr and addr + n <= self.modend:
            return bytes(self.mod[addr - self.base: addr - self.base + n])
        i = bisect.bisect_right(self.starts, addr) - 1
        if i < 0: return None
        a, s, o = self.regs[i]
        if addr + n > a + s:
            # may continue in the next chunk
            if addr >= a + s: return None
            head = self.read(addr, a + s - addr)
            tail = self.read(a + s, n - (a + s - addr))
            return head + tail if head is not None and tail is not None else None
        return bytes(self.heap[o + addr - a: o + addr - a + n])

    def q(self, addr):
        b = self.read(addr, 8)
        return struct.unpack('<Q', b)[0] if b else None

    def typ(self, obj):
        return self.q(obj + 8) if obj else None

    def s(self, obj):
        if not obj or self.typ(obj) != self.T['str']: return None
        h = self.read(obj, 48)
        if not h: return None
        n = struct.unpack_from('<q', h, 16)[0]
        st = h[32]
        if n < 0 or n > 1 << 20: return None
        kind = (st >> 2) & 7; compact = (st >> 5) & 1; ascii_ = (st >> 6) & 1
        if not compact:
            return '<noncompact>'
        off = 48 if ascii_ else 72
        b = self.read(obj + off, n * kind)
        if b is None: return None
        try:
            return b.decode({1: 'latin-1', 2: 'utf-16-le', 4: 'utf-32-le'}[kind])
        except Exception:
            return '<undecodable>'

    def val(self, obj, depth=2):
        t = self.typ(obj)
        T = self.T
        if t is None: return '<unmapped>'
        if t == T['str']: return self.s(obj)
        if t == T['int']:
            h = self.read(obj, 24 + 16)
            n = struct.unpack_from('<q', h, 16)[0]
            if abs(n) > 4: return '<bigint>'
            ds = struct.unpack_from('<%dI' % max(abs(n), 1), self.read(obj + 24, 4 * max(abs(n), 1)))
            v = sum(d << (30 * i) for i, d in enumerate(ds[:abs(n)]))
            return -v if n < 0 else v
        if t == T['float']:
            return struct.unpack('<d', self.read(obj + 16, 8))[0]
        if t == T['tuple']:
            n = self.q(obj + 16)
            if n is None or n > 4096: return '<tuple?>'
            if depth <= 0: return '<tuple %d>' % n
            return [self.val(self.q(obj + 24 + 8 * i), depth - 1) for i in range(n)]
        if t == T['code']:
            return {'code': self.s(self.q(obj + 104)), 'line': struct.unpack('<i', self.read(obj + 36, 4))[0], 'addr': hex(obj)}
        name = self.read(self.q(t + 24) or 0, 32) if t else None
        if name:
            name = name.split(b'\0')[0].decode('latin-1')
            if name == 'NoneType': return None
            if name == 'bool': return bool(self.q(obj + 16) and self.q(obj + 16) != 0)
            if name == 'bytes':
                n = self.q(obj + 16); return {'bytes': (self.read(obj + 32, min(n, 64)) or b'').hex()}
            if name == 'frozenset': return '<frozenset>'
        return '<%s>' % name

    def code(self, obj):
        h = self.read(obj, 120)
        if not h: return None
        argc, kwonly, nlocals, stack, flags, first = struct.unpack_from('<6i', h, 16)
        co_code, consts, names, varnames, freevars, cellvars = struct.unpack_from('<6Q', h, 40)
        filename, name, lnotab = struct.unpack_from('<3Q', h, 96)
        cn = self.q(co_code + 16) if self.typ(co_code) else None
        if cn is None or cn > 1 << 20: return None
        raw = self.read(co_code + 32, cn)
        if raw is None: return None
        return dict(addr=hex(obj), name=self.s(name), file=self.s(filename), line=first, argc=argc, flags=flags,
                    names=self.val(names, 1), consts=self.val(consts, 2), varnames=self.val(varnames, 1),
                    free=self.val(freevars, 1), cell=self.val(cellvars, 1), code=raw.hex())

    def scan(self, type_addr):
        """Addresses of objects whose ob_type word equals type_addr (heap only, 8-byte aligned)."""
        out = []
        words = np.frombuffer(self.heap, dtype='<u8', count=len(self.heap) // 8)
        idx = np.nonzero(words == np.uint64(type_addr))[0]
        offs = idx * 8
        ro = [r[2] for r in self.regs]
        for o in offs.tolist():
            i = bisect.bisect_right(ro, o) - 1
            a, s, ro0 = self.regs[i]
            out.append(a + (o - ro0) - 8)
        return out

def main():
    d, cmd = sys.argv[1], sys.argv[2]
    path = os.path.join(d, 'code.jsonl')
    if cmd == 'index':
        m = Mem(d)
        objs = m.scan(m.T['code'])
        n = 0
        with open(path, 'w') as f:
            for o in objs:
                c = m.code(o)
                if c and c['name'] and c['file']:
                    f.write(json.dumps(c, ensure_ascii=False) + '\n'); n += 1
        print('candidates', len(objs), 'code objects', n)
        return
    if cmd == 'glob':
        # value(s) stored under a str key anywhere on the heap (dict entries are {hash, key, value})
        m = Mem(d)
        import numpy as np
        for name in sys.argv[3:]:
            pat = name.encode() + b'\0'
            hb = m.heap
            arr = np.frombuffer(hb, dtype=np.uint8)
            pos = []
            start = 0
            data = hb.tobytes() if not hasattr(m, '_bytes') else m._bytes
            m._bytes = data
            while True:
                i = data.find(pat, start)
                if i < 0: break
                pos.append(i); start = i + 1
            ro = [r[2] for r in m.regs]
            strs = []
            for o in pos:
                i = bisect.bisect_right(ro, o) - 1
                a_, s_, r0 = m.regs[i]
                obj = a_ + (o - r0) - 48
                if m.typ(obj) == m.T['str'] and m.s(obj) == name: strs.append(obj)
            words = np.frombuffer(data, dtype='<u8', count=len(data) // 8)
            seen = set()
            for sobj in strs:
                for idx in np.nonzero(words == np.uint64(sobj))[0].tolist():
                    o = idx * 8
                    i = bisect.bisect_right(ro, o) - 1
                    a_, s_, r0 = m.regs[i]
                    addr = a_ + (o - r0)
                    if m.q(addr - 8) != m.q(sobj + 24): continue   # dict entry: the key's hash sits before it
                    v = m.q(addr + 8)
                    if v is None or m.typ(v) is None: continue
                    val = m.val(v, 3)
                    key = json.dumps(val, ensure_ascii=False, default=str)
                    if key in seen or key.startswith('"<unmapped'): continue
                    seen.add(key)
                    print(name, '=', key[:int(os.environ.get('W', '300'))])
        return
    recs = [json.loads(l) for l in open(path, encoding='utf-8')]
    if cmd == 'grep':
        rx = re.compile(sys.argv[3])
        for c in recs:
            blob = json.dumps([c['name'], c['file'], c['names'], c['consts']], ensure_ascii=False)
            if rx.search(blob):
                print('%s  %s:%d  names=%d' % (c['name'], c['file'], c['line'], len(c['names'] or [])))
    elif cmd == 'show':
        for c in recs:
            if sys.argv[3] in c['file'] and c['name'] == sys.argv[4]:
                raw = bytes.fromhex(c.pop('code'))
                print(json.dumps(c, ensure_ascii=False, indent=1))
                print('raw', len(raw), raw.hex())

main()
