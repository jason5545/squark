#!/usr/bin/env python3
"""讀取 SQUARK_KK_TIMING 的 GPU 時間。預設列出全部，--ultra 取 12/28 錄檔的兩段。"""
import argparse
import collections
import math
from pathlib import Path


class Buffer:
    def __init__(self, fields):
        self.start, self.end = map(float, fields[:2])
        (self.draws, self.dispatches, self.renders, self.computes,
         self.samples, self.hz, self.ok) = map(int, fields[2:])
        self.ms = (self.end - self.start) * 1000

    def check(self):
        if not self.ok or not (0 < self.start < self.end < math.inf):
            raise ValueError("GPU 命令失敗或未取得有效時間")


def read_log(path):
    buffers = {}
    samples = collections.defaultdict(dict)
    with path.open(errors="replace") as stream:
        for line in stream:
            if line.startswith("SQERR "):
                raise ValueError(line.strip())
            if line.startswith("SQCB "):
                _, seq, *data = line.split()
                if int(seq) in buffers:
                    raise ValueError("重複的命令緩衝區序號，請分開不同程序的記錄")
                buffers[int(seq)] = Buffer(data)
            if line.startswith("SQDP "):
                _, seq, ordinal, shader, *data = line.split()
                slots = samples[int(seq)]
                if int(ordinal) in slots:
                    raise ValueError("重複的 Dispatch 序號")
                slots[int(ordinal)] = (shader, *map(int, data))
    if not buffers or samples.keys() - buffers.keys():
        raise ValueError("缺少命令緩衝區記錄")
    return buffers, samples


def measurements(buf, samples):
    buf.check()
    if not buf.hz:
        if buf.samples or samples:
            raise ValueError("缺少時間戳頻率")
        return []
    if buf.samples != buf.dispatches or sorted(samples) != list(range(1, buf.dispatches + 1)):
        raise ValueError("時間戳不足或超過每個命令緩衝區的取樣上限")
    out = []
    prev = 0
    for index, data in sorted(samples.items()):
        shader, indirect, x, y, z, lx, ly, lz, start, end = data
        elapsed = (end - start) * 1e6 / buf.hz
        if start <= 0 or start < prev or end <= start or elapsed > 1000 * buf.ms + 1:
            raise ValueError(f"Dispatch {index} 時間戳異常")
        prev = end
        grid = "indirect" if indirect else f"{x}x{y}x{z}"
        out.append((index, shader, grid, f"{lx}x{ly}x{lz}", elapsed))
    return out


def ultra_frames(buffers):
    ids = sorted(buffers)
    # 每幀首筆 28 次運算在 14 筆繪製前，不能算進前一幀。
    heads = [i for i, seq in enumerate(ids[:-1])
             if (buffers[seq].draws, buffers[seq].dispatches) == (0, 28)
             and (buffers[ids[i+1]].draws, buffers[ids[i+1]].dispatches) == (14, 0)]
    if len(heads) != 4:
        raise ValueError(f"找不到 4 個完整幀界，實得 {len(heads)}")
    for i, (start, end) in enumerate(zip(heads, heads[1:] + [len(ids)])):
        frame = ids[start:end]
        targets = [seq for seq in frame if (buffers[seq].draws, buffers[seq].dispatches) == (3, 27)]
        tails = [seq for seq in frame if buffers[seq].draws > 500 and buffers[seq].dispatches == 50]
        if len(targets) != 1 or len(tails) != 1 or targets[0] >= tails[0]:
            raise ValueError("無法唯一識別 27 次運算與末段的兩個命令緩衝區")
        yield 20874 + i, frame, targets + tails


def union_ms(rows):
    last = total = 0.0
    for b in sorted(rows, key=lambda b: b.start):
        b.check()
        total += max(0, b.end - max(last, b.start))
        last = max(last, b.end)
    return total * 1000


def report(path, ultra):
    buffers, samples = read_log(path)
    groups = ultra_frames(buffers) if ultra else [(0, sorted(buffers), sorted(buffers))]
    for frame, ids, selected in groups:
        work = union_ms(buffers[i] for i in ids)
        for seq in selected:
            b = buffers[seq]
            detail = measurements(b, samples[seq])
            print(f"CB {path.name} {frame} {seq} draws={b.draws} dispatch={b.dispatches} "
                  f"render={b.renders} compute={b.computes} cb_ms={b.ms:.4f} work_ms={work:.4f}")
            for index, shader, grid, local, us in sorted(detail, key=lambda x: -x[-1]):
                print(f"DP {path.name} {frame} {seq} #{index} {shader} {grid} {local} {us:.3f} us")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ultra", action="store_true")
    parser.add_argument("files", nargs="+", type=Path)
    args = parser.parse_args()
    for file in args.files:
        try:
            report(file, args.ultra)
        except (ValueError, OSError) as exc:
            parser.error(f"{file.name} {exc}")
