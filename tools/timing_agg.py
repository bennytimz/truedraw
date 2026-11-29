#!/usr/bin/env python3
"""Aggregate F9 window lines (test_ai output) into per-mode totals: tools/timing_agg.py before1.txt,before2.txt after.txt"""
import re,sys
def load(files):
    rows=[]
    for f in files:
        for l in open(f):
            m=re.match(r"F9 window=(\w+) .*order_ms=(\d+) ticks=(\d+) overruns=(\d+) late_hist\[[^\]]*\]=([\d,]+) ilk_trips=(\d+)",l)
            if m: rows.append((m[1],int(m[2]),int(m[3]),int(m[4]),list(map(int,m[5].split(','))),int(m[6])))
    return rows
for name,files in [("before",sys.argv[1].split(',')),("after",sys.argv[2].split(','))]:
    r=load(files)
    for w in ("baseline","rr","sporadic"):
        x=[a for a in r if a[0]==w]
        n=len(x); ticks=sum(a[2] for a in x); ov=sum(a[3] for a in x); ge2=sum(a[4][6]+a[4][7] for a in x); ge5=sum(a[4][7] for a in x)
        ms=[a[1] for a in x]; trips=sum(a[5] for a in x)
        print(f"{name:7} {w:9} windows={n} ticks={ticks} overruns={ov} per_window={[a[3] for a in x]} late>=2ms={ge2} ({100*ge2/ticks:.2f}%) late>=5ms={ge5} order_s={min(ms)/1000:.2f}-{max(ms)/1000:.2f} trips={trips}")
