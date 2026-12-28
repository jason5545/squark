#!/usr/bin/env python3
"""檢查每輪是否實際合併，並比較 Windows 到 Unix 的配對計時。"""
from pathlib import Path
from statistics import median
import math
import sys

if len(sys.argv) < 2:
    raise SystemExit("用法：compare.py <開關對照的 stdout.txt> …")
groups = {key: [] for key in ("pair", "route", "clean")}
for filename in sys.argv[1:]:
    lines = Path(filename).read_text().splitlines()
    for tag in ("protocol=1 expected=1", "PASS order, arguments", "PASS vkd3d indexed draw merged=4096 "):
        if not any(line.startswith(tag) for line in lines):
            raise SystemExit(f"{filename} 沒有通過驗證或未命中")
    for key, rows in groups.items():
        data = [line.split() for line in lines if line.startswith(key + " ")]
        if [int(row[1]) for row in data] != list(range(20)):
            raise SystemExit(f"{filename} 的 {key} 資料不完整")
        for _, _, off, a, on, b in data:
            if off != "off" or on != "on" or not all(math.isfinite(float(x)) and float(x) > 0 for x in (a, b)):
                raise SystemExit(f"{filename} 的 {key} 數值異常")
            rows.append((float(a), float(b)))
for key, rows in groups.items():
    a, b = map(median, zip(*rows))
    wins = sum(y < x for x, y in rows)
    print(f"{key} ns: off={a:.4f} on={b:.4f} saved={(1-b/a)*100:.2f}% wins={wins}/{len(rows)}")
    if key != "clean" and (a <= b or wins <= len(rows) // 2):
        raise SystemExit(f"{key} 開啟後沒有穩定快過關閉")
