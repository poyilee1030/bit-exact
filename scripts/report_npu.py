#!/usr/bin/env python3
"""scripts/report_npu.py — NPU 架構模型每一層的週期與流量，照 docs/npu-spec.md 第 8、9 節的公式算，和 C++ 比。

用法：scripts/report_npu.py <模型.bin> [--buffers I,W,O ...] [--n N] [--acc-rows R]
                              [--bitexact BIN --images 影像.bin]

- 只給模型：照公式印出每一種緩衝區大小（預設 8192、256、128 三種）的每層表格與總表。
- 加上 --bitexact 與 --images：對每一種大小跑一次 `bitexact npu-run --npu-model=cycle --csv`（第一張影像），
  每一層的塊數、計算、搬運、等待、總週期、流量都要和公式相同，不同就標出來。

公式在這裡照規格的文字另外寫一次，不參考 C++（src/npu/tiling.cpp、mac_array.cpp）。
結束碼：0 = 全部相同（或只印公式）；1 = 有不同；2 = 檔案讀不了、用法錯誤或 bitexact 失敗。
"""
import argparse
import csv
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "golden"))
import conv  # noqa: E402
import model as golden  # noqa: E402

C_START = 4
RD_STAGES = 2   # 緩衝區與累加器是 SRAM：給了位址幾個週期之後才用得到值（規格第 2 節）
RQ_STAGES = 4   # 再量化管線的正反器有幾排（規格 4.2）
DIV_CYCLES = 8  # 平均池化的每個窗口多幾個週期做除法（規格第 5 節）
HEADER = {"conv2d": 44, "depthwise_conv2d": 44, "fully_connected": 24, "max_pool": 28, "avg_pool": 28, "relu": 0}
COLUMNS = ("tiles", "compute", "transfer", "wait", "total", "bytes")


def ceil_div(a, b):
    return -(-a // b)


def gemm_cycles(n, p, k, m):
    """規格 4.2：G(P, K, M) = T_m × (T_k × (3N + P − 2) + P + 4)。"""
    return ceil_div(m, n) * (ceil_div(k, n) * (3 * n + p - 2) + p + RD_STAGES + RQ_STAGES)


def geometry(L, shape):
    """一層的形狀與參數（規格 8.1 要的那些），以及下一層的輸入形狀。"""
    h, w, c = shape
    t = L["type"]
    g = {"type": t, "h": h, "w": w, "cin": c, "fh": 1, "fw": 1, "sh": 1, "pt": 0, "mult": 1}
    if t in ("conv2d", "depthwise_conv2d"):
        fh, fw = L["weights"].shape[1:3]
        sh, sw = L["stride"]
        g.update(fh=fh, fw=fw, sh=sh, pt=conv.padding_before(h, fh, sh, L["padding"]))
        g["oh"], g["ow"] = conv.output_size(h, fh, sh, L["padding"]), conv.output_size(w, fw, sw, L["padding"])
        if t == "conv2d":
            g["cout"] = L["weights"].shape[0]
        else:
            g["mult"] = L["depth_multiplier"]
            g["cout"] = c * g["mult"]
    elif t in ("max_pool", "avg_pool"):
        (fh, fw), (sh, sw) = L["filter"], L["stride"]
        g.update(fh=fh, fw=fw, sh=sh, pt=conv.padding_before(h, fh, sh, L["padding"]), cout=c)
        g["oh"], g["ow"] = conv.output_size(h, fh, sh, L["padding"]), conv.output_size(w, fw, sw, L["padding"])
    elif t == "relu":
        g.update(oh=h, ow=w, cout=c)
    else:  # fully_connected：輸入攤平成 1 × 1 × K
        g.update(h=1, w=1, cin=h * w * c, oh=1, ow=1, cout=L["weights"].shape[0])
    return g, (g["oh"], g["ow"], g["cout"])


def params(g, c):
    """一組 c 個輸出通道的參數：12 × c + 這組的權重（規格第 9 節）。"""
    per = {"conv2d": g["fh"] * g["fw"] * g["cin"], "depthwise_conv2d": g["fh"] * g["fw"],
           "fully_connected": g["cin"]}.get(g["type"])
    return 0 if per is None else c * (per + 12)


def in_channels(g, c):
    if g["type"] in ("conv2d", "fully_connected"):
        return g["cin"]
    return c // g["mult"] if g["type"] == "depthwise_conv2d" else c


def fits(g, c, r, buf):
    """規格 8.1 的表。"""
    ibuf, wbuf, obuf, acc_rows = buf
    r_in = min(g["h"], (r - 1) * g["sh"] + g["fh"])
    mac = g["type"] in ("conv2d", "depthwise_conv2d", "fully_connected")
    return (params(g, c) <= wbuf and r_in * g["w"] * in_channels(g, c) <= ibuf
            and r * g["ow"] * c <= obuf and (not mac or r * g["ow"] <= acc_rows))


def tile_compute(g, c, rows, n):
    """規格 8.4，不含一開始等 SRAM 的 RD_STAGES。"""
    p = rows * g["ow"]
    t = g["type"]
    if t == "conv2d":
        return gemm_cycles(n, p, g["fh"] * g["fw"] * g["cin"], c)
    if t == "depthwise_conv2d":
        return c // g["mult"] * gemm_cycles(n, p, g["fh"] * g["fw"], g["mult"])
    if t == "fully_connected":
        return gemm_cycles(n, 1, g["cin"], c)
    if t in ("max_pool", "avg_pool"):
        return p * (g["fh"] * g["fw"] + (DIV_CYCLES if t == "avg_pool" else 0)) * ceil_div(c, n)
    return rows * g["w"] * ceil_div(c, n)  # relu


def layer_cost(g, buf, n):
    """規格 8.2 選 c、r，8.3 的順序加總第 9 節的總週期。放不下時回傳 None。"""
    step = g["mult"] if g["type"] == "depthwise_conv2d" else 1
    c = next((c for c in range(g["cout"], step - 1, -step) if fits(g, c, 1, buf)), None)
    if c is None:
        return None
    r = 1
    while r < g["oh"] and fits(g, c, r + 1, buf):
        r += 1
    bands = ceil_div(g["oh"], r)
    out = dict.fromkeys(COLUMNS, 0)
    moves = []
    shared = g["type"] in ("conv2d", "fully_connected") and bands == 1  # 輸入只搬一次
    for c0 in range(0, g["cout"], c):
        cg = min(c, g["cout"] - c0)
        moves.append((8 + HEADER[g["type"]] if c0 == 0 else 0) + params(g, cg))
        for y0 in range(0, g["oh"], r):
            y1 = min(g["oh"], y0 + r)
            iy0 = max(0, y0 * g["sh"] - g["pt"])
            iy1 = max(iy0, min(g["h"], (y1 - 1) * g["sh"] - g["pt"] + g["fh"]))
            if not shared or c0 == 0:
                moves.append((iy1 - iy0) * g["w"] * in_channels(g, cg))
            out["compute"] += RD_STAGES + tile_compute(g, cg, y1 - y0, n)
            moves.append((y1 - y0) * g["ow"] * cg)
            out["tiles"] += 1
    out["transfer"] = sum(ceil_div(m, 8) for m in moves)
    out["wait"] = C_START + 16 * len(moves)
    out["bytes"] = sum(moves)
    out["total"] = out["compute"] + out["transfer"] + out["wait"]
    return out


def model_costs(m, buf, n):
    shape, rows = m["input_shape"], []
    for L in m["layers"]:
        g, shape = geometry(L, shape)
        rows.append((g["type"], layer_cost(g, buf, n)))
    return rows


def run_bitexact(binary, model_path, images, buf):
    with tempfile.TemporaryDirectory() as d:
        out = Path(d) / "npu.csv"
        cmd = [binary, "npu-run", model_path, images, "--count", "1", "--npu-model=cycle",
               f"--npu-buffers={buf[0]},{buf[1]},{buf[2]}", "--csv", str(out)]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode == 2 and "NPU 錯誤碼 7" in r.stderr:
            return "TOO_LARGE"
        if r.returncode != 0:
            raise RuntimeError(f"bitexact 失敗（結束碼 {r.returncode}）：{r.stderr.strip()}")
        with open(out, newline="") as f:
            return [{k: int(v) for k, v in row.items() if k in COLUMNS} for row in csv.DictReader(f)]


def main():
    ap = argparse.ArgumentParser(description="NPU 每一層的週期與流量：規格的公式 vs C++")
    ap.add_argument("model")
    ap.add_argument("--buffers", action="append", help="I,W,O 位元組（可以給多次；預設 8192、256、128 三種）")
    ap.add_argument("--n", type=int, default=8)
    ap.add_argument("--acc-rows", type=int, default=256)
    ap.add_argument("--bitexact")
    ap.add_argument("--images")
    a = ap.parse_args()
    if bool(a.bitexact) != bool(a.images):
        ap.error("--bitexact 與 --images 要一起給")
    if a.bitexact and (a.n, a.acc_rows) != (8, 256):
        # bitexact 的 N 與累加器列數固定是 8、256（規格第 2 節）：用別的值去比只會報出假的不同。
        ap.error("配 --bitexact 時，--n 與 --acc-rows 只能用預設的 8、256")
    try:
        m = golden.parse_model(Path(a.model).read_bytes())
        sizes = []
        for s in a.buffers or ["8192,8192,8192", "256,256,256", "128,128,128"]:
            v = [int(x) for x in s.split(",")]
            if len(v) != 3 or min(v) < 1:
                raise ValueError(f"--buffers {s}：要 3 個正整數")
            sizes.append(v)
    except (OSError, ValueError) as e:
        print(f"report_npu：{e}", file=sys.stderr)
        return 2

    bad = 0
    summary = []
    for ibuf, wbuf, obuf in sizes:
        buf = (ibuf, wbuf, obuf, a.acc_rows)
        rows = model_costs(m, buf, a.n)
        got = None
        if a.bitexact:
            try:
                got = run_bitexact(a.bitexact, a.model, a.images, buf)
            except (OSError, RuntimeError) as e:
                print(f"report_npu：{e}", file=sys.stderr)
                return 2
        print(f"\n### 緩衝區 IBUF {ibuf}、WBUF {wbuf}、OBUF {obuf} 位元組（N = {a.n}）\n")
        too_large = [i for i, (_, cost) in enumerate(rows) if cost is None]
        if too_large:
            ok = got is None or got == "TOO_LARGE"
            bad += not ok
            mark = "" if got is None else ("（C++ 也拒收）" if ok else "（C++ 沒有拒收：不同）")
            print(f"第 {too_large[0]} 層切到最小的塊仍放不進：ERR_TOO_LARGE{mark}")
            summary.append((buf, None))
            continue
        if got == "TOO_LARGE" or (got is not None and len(got) != len(rows)):
            print("C++ 的層數或結果和公式不同")
            bad += 1
            continue
        print("| 層 | 種類 | 塊數 | 計算 | 搬運 | 等待 | 總週期 | 流量（位元組） |")
        print("|---|---|---|---|---|---|---|---|")
        tot = dict.fromkeys(COLUMNS, 0)
        for i, (t, cost) in enumerate(rows):
            cells = []
            for col in COLUMNS:
                tot[col] += cost[col]
                cell = str(cost[col])
                if got is not None and got[i][col] != cost[col]:
                    cell += f"（C++ {got[i][col]}）"
                    bad += 1
                cells.append(cell)
            print(f"| {i} | {t} | " + " | ".join(cells) + " |")
        print("| 合計 | | " + " | ".join(str(tot[c]) for c in COLUMNS) + " |")
        summary.append((buf, tot))

    print("\n### 總表\n")
    print("| IBUF／WBUF／OBUF | 塊數 | 計算 | 搬運 | 等待 | 總週期 | 流量（位元組） |")
    print("|---|---|---|---|---|---|---|")
    for buf, tot in summary:
        name = f"{buf[0]}／{buf[1]}／{buf[2]}"
        print(f"| {name} | " + (" | ".join(str(tot[c]) for c in COLUMNS) if tot else "放不進 | | | | | ") + " |")
    if a.bitexact:
        print("\n" + ("C++ 每一層都和公式相同" if not bad else f"有 {bad} 個數字和公式不同"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
