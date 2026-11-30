import sys, json, collections
ref = json.load(open(sys.argv[1])); D = sys.argv[2]
opname = ref['opname']
refs = collections.defaultdict(list)
for r in ref['recs']: refs[(r['file'].replace('/', '\\'), r['name'], r['line'])].append(r)
votes = collections.defaultdict(collections.Counter)
matched = same = 0
lens = collections.Counter()
for l in open(D + '/code.jsonl', encoding='utf-8'):
    c = json.loads(l)
    f = c['file'][2:].replace('.pyc', '.py') if c['file'].startswith('./') else None
    k = (f, c['name'], c['line'])
    if k not in refs or len(refs[k]) != 1: continue
    r = refs[k][0]; raw = bytes.fromhex(c['code']); matched += 1
    n = len(r['ops'])
    if len(raw) > n and raw[n] == 0x6A and 144 not in r['ops']:   # no EXTENDED_ARG in the reference
        same += 1
        lens[len(raw) - 2 * n - 1] += 1
        for g, o in zip(raw[:n], r['ops']): votes[g][o] += 1
print('matched', matched, 'aligned', same, 'extra-bytes histogram', lens.most_common(8))
m = {}
conf = []
for g, v in sorted(votes.items()):
    (o, cnt), tot = v.most_common(1)[0], sum(v.values())
    m[g] = opname[o]
    if cnt != tot: conf.append((g, [(opname[a], b) for a, b in v.most_common(3)]))
print(len(m), 'game opcodes mapped;', len(set(m.values())), 'distinct real ops; conflicts:', conf[:10])
json.dump(m, open(D + '/opmap.json', 'w'), indent=0)
print(m)
