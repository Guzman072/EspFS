#!/usr/bin/env python3
"""EspFS Phase 1 i-BUS 終端機監看。

輸入格式（Phase 1 韌體，每 100 ms 一行）：
    ms,ibus_status,valid_frames,CH1,...,CH10

用法：
    python3 ibus_view.py /dev/ttyUSB0     # 讀序列埠（需要 pyserial）
    python3 ibus_view.py -                # 從 stdin 讀（測試用）
Ctrl-C 結束時印出每個通道的摘要。
"""
import sys

NCH = 10
BAR_W = 40


def lines_from_serial(port):
    import serial  # PlatformIO 的 Python 環境內建 pyserial
    ser = serial.Serial(port, 115200, timeout=0.5)
    buf = b""
    while True:
        data = ser.read(256)
        if not data:
            yield None
            continue
        buf += data
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            yield line.decode("ascii", "replace").strip()


def lines_from_stdin():
    for line in sys.stdin:
        yield line.strip()


def parse(line):
    if not line:
        return None
    parts = line.split(",")
    if len(parts) < 3 + NCH:
        return None
    try:
        ms = int(parts[0])
        status = parts[1].strip()
        frames = int(parts[2])
        chs = [int(p) for p in parts[3:3 + NCH]]
    except ValueError:
        return None
    return ms, status, frames, chs


def guess_kind(vals_rounded, lo, hi):
    span = hi - lo
    if span < 150:
        return "未動"
    n = len(vals_rounded)
    if n <= 3:
        return "開關(%d 段)" % n
    return "連續(搖桿/旋鈕)"


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        sys.exit(1)
    src = sys.argv[1]
    gen = lines_from_stdin() if src == "-" else lines_from_serial(src)

    lo = [None] * NCH
    hi = [None] * NCH
    seen = [set() for _ in range(NCH)]
    last = None
    last_status = None
    status_log = []

    try:
        for line in gen:
            if line is None:
                continue
            rec = parse(line)
            if rec is None:
                continue
            ms, status, frames, chs = rec
            last = rec
            if status != last_status:
                status_log.append((ms, status))
                last_status = status
            for i, v in enumerate(chs):
                lo[i] = v if lo[i] is None else min(lo[i], v)
                hi[i] = v if hi[i] is None else max(hi[i], v)
                seen[i].add(int(round(v / 25.0)) * 25)

            out = ["\033[H\033[2J"]
            out.append("i-BUS  status=%-9s frames=%-8d t=%d ms\n" % (status, frames, ms))
            out.append("    值    |%s| 最小 最大 判斷\n" % ("-" * BAR_W))
            for i, v in enumerate(chs):
                n = int((v - 1000) / 1000.0 * BAR_W)
                n = max(0, min(BAR_W, n))
                bar = "#" * n
                kind = guess_kind(seen[i], lo[i], hi[i])
                moved = "*" if hi[i] - lo[i] >= 150 else " "
                out.append("CH%-2d %4d %s|%-*s| %4d %4d %s\n" %
                           (i + 1, v, moved, BAR_W, bar, lo[i], hi[i], kind))
            out.append("\n(* = 已動過；Ctrl-C 結束並印摘要)\n")
            sys.stdout.write("".join(out))
            sys.stdout.flush()
    except KeyboardInterrupt:
        pass

    print("\n=== 摘要 ===")
    if last is None:
        print("沒有收到可解析的資料（確認燒的是 Phase 1、序列埠沒被別的程式佔用）")
        return
    for i in range(NCH):
        kind = guess_kind(seen[i], lo[i], hi[i])
        print("CH%-2d  範圍 %4d–%4d  %s" % (i + 1, lo[i], hi[i], kind))
    print("狀態變化：" + " → ".join("%s@%dms" % (s, t) for t, s in status_log))


if __name__ == "__main__":
    main()
