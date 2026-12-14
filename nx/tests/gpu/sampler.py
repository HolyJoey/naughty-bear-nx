"""Makes a table of what tests/gpu/sampler.cpp saw: sampler.py <file> [threads]"""
import bisect, collections, subprocess, sys

lines = open(sys.argv[1]).read().split("\n")
cut = lines.index("maps")
bases, regions = {}, []
for l in lines[cut + 1:]:
    p = l.split()
    if len(p) < 6 or not p[5].startswith("/"): continue
    a, b = (int(x, 16) for x in p[0].split("-"))
    bases.setdefault(p[5], a - int(p[2], 16))
    regions.append((a, b, p[5]))
regions.sort()
tables = {}

def table(path):
    if path not in tables:
        out = subprocess.run(["nm", "-nC", "--defined-only", path], capture_output=True, text=True).stdout
        out += subprocess.run(["nm", "-nCD", "--defined-only", path], capture_output=True, text=True).stdout
        s = sorted((int(x[0], 16), x[2]) for x in (l.split(" ", 2) for l in out.split("\n")) if len(x) == 3 and x[0] and x[1] in "tTwWiu")
        tables[path] = ([a for a, _ in s], [n for _, n in s])
    return tables[path]

def name(a):
    i = bisect.bisect(regions, (a, 1 << 64, "")) - 1
    if i < 0 or a >= regions[i][1]: return hex(a)
    path = regions[i][2]
    at, names = table(path)
    j = bisect.bisect(at, a - bases[path]) - 1
    return (names[j] if j >= 0 else path)[:110]

threads = collections.defaultdict(list)
for l in lines[:cut]:
    t, *stack = l.split()
    threads[t].append([name(int(x, 16) - (i > 0)) for i, x in enumerate(stack)])
for t, s in sorted(threads.items(), key=lambda x: -len(x[1]))[:int(sys.argv[2]) if len(sys.argv) > 2 else 3]:
    print(f"\n== thread {t}: {len(s) / 50:.0f}% of a core")
    own = collections.Counter(x[0] for x in s if x)
    total = collections.Counter(n for x in s for n in set(x))
    for n, c in own.most_common(22): print(f"  own {100 * c / len(s):5.1f}%  {n}")
    via = collections.Counter(f"{x[0][:40]} < {next((f for f in x[1:] if 'GLIBC' not in f and f[:2] != '0x'), '?')}" for x in s if "GLIBC" in x[0])
    for n, c in via.most_common(8): print(f"  via {100 * c / len(s):5.1f}%  {n}")
    for n, c in total.most_common(40): print(f"  all {100 * c / len(s):5.1f}%  {n}")
