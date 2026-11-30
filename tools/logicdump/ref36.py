import sys, json, dis, os
lib = sys.argv[1]
mods = sys.argv[2:]
out = []
def walk(co, f):
    code = co.co_code
    out.append(dict(file=f, name=co.co_name, line=co.co_firstlineno, ops=list(code[0::2]), args=list(code[1::2]),
                    nconsts=len(co.co_consts), nnames=len(co.co_names)))
    for c in co.co_consts:
        if hasattr(c, 'co_code'): walk(c, f)
for m in mods:
    p = os.path.join(lib, m)
    walk(compile(open(p, encoding='utf-8').read(), p, 'exec'), m)
json.dump(dict(opname=dis.opname, recs=out), sys.stdout)
