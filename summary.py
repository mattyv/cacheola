import csv, sys, collections, math
groups = collections.defaultdict(list)
with open(sys.argv[1]) as f:
    for row in csv.DictReader(f):
        key = row['seed'], row['blocks'], row['layout']
        assert int(row['sample']) == len(groups[key])
        assert int(row['loads']) == int(row['blocks'])*128 and int(row['ns']) > 0
        groups[key].append(int(row['ns']))
assert len(groups) in (100,120) and len(set(map(len,groups.values()))) == 1
print("seed,blocks,layout,n,p50_ns,p99_ns,p999_ns,p9999_ns")
for key, values in sorted(groups.items()):
    values.sort()
    n = len(values)
    print(*key,n,*(values[math.ceil(q*n)-1] if n*(1-q)>=99.99 else '' for q in (.5,.99,.999,.9999)),sep=',')
