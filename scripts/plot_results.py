#!/usr/bin/env python3
"""Plot hit ratio vs frame count from results/*.csv (contract CSV format).
One PNG per distinct num_clients. Run: python3 scripts/plot_results.py"""
import csv, glob, os
from collections import defaultdict
import matplotlib
matplotlib.use("Agg")            # no display needed (works in WSL / headless)
import matplotlib.pyplot as plt

HEADER = ["algorithm", "num_frames", "num_clients", "total_requests", "total_faults", "hit_ratio"]
data = defaultdict(lambda: defaultdict(dict))   # clients -> algo -> frames -> ratio

for path in sorted(glob.glob("results/*.csv")):
    with open(path, newline="") as f:
        reader = csv.DictReader(f)
        if reader.fieldnames != HEADER:
            print(f"skip {path}: header does not match contract")
            continue
        for row in reader:
            data[int(row["num_clients"])][row["algorithm"]][int(row["num_frames"])] = float(row["hit_ratio"])

if not data:
    raise SystemExit("no valid CSV rows found in results/")

for clients, algos in sorted(data.items()):
    plt.figure(figsize=(7, 4))
    for algo, pts in sorted(algos.items()):
        xs = sorted(pts)
        plt.plot(xs, [pts[x] for x in xs], marker="o", label=algo)
    plt.title(f"Hit ratio vs frames ({clients} client(s))")
    plt.xlabel("frames"); plt.ylabel("hit ratio"); plt.ylim(0, 1); plt.grid(alpha=.3); plt.legend()
    out = f"results/hit_ratio_clients_{clients}.png"
    plt.tight_layout(); plt.savefig(out, dpi=150); plt.close()
    print("wrote", out)
