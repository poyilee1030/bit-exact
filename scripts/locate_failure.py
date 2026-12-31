#!/usr/bin/env python3
"""scripts/locate_failure.py — 回歸的某一項失敗時，指出最小的出錯位置（Step 19）。

scripts/regress.sh 在一項失敗之後呼叫它；也可以自己跑。印出的第一行以「定位：」開頭（總表用它），
下面幾行是細節。每一種項目有自己的定位方法：

  build-*                 編譯器的第一個 error（檔案:行）
  unit-*                  失敗的 gtest 測試名與第一個失敗的檢查（檔案:行）
  rtl-lint                Verilator 的第一條警告或錯誤（檔案:行、警告的名字）
  rtl-unit                RTL 的測試：第幾個週期、第幾列、早了或晚了幾個週期；或第一組不同的輸入與錯在哪一段
  riscv-tests             哪一個官方測試沒過，再拿它和 Spike 逐指令比（scripts/diff_spike.sh），指出第一條分歧的指令
  spike-diff              log 裡第一個和 Spike 不同的 ELF 與指令
  random-isa              第一個和 Spike 不同的種子與指令（怎麼重現寫在 log 裡）
  e2e-cnn、npu-run-tests  C++ 功能模型 vs NumPy：第一個不同的影像、層、座標；累加器相同 → 錯在再量化，不同 → 錯在乘加；
                          附上 bitexact npu-run --explain 的逐步計算與 NumPy 的再量化
  cycle-vs-functional、e2e-cycle
                          架構模型 vs 功能模型（預設與縮小的緩衝區）：第一個不同的地方，附上逐步計算
  rtl-e2e                 RTL vs 功能模型：第一個不同的影像、層、座標；累加器相同 → 錯在再量化，不同 → 錯在乘加或搬運
  qemu-build、qemu-host-build、linux-build、linux-host-build  編譯的第一個 error（核心另外看設定有沒有被拿掉）
  qemu-board、qemu-fw、linux-boot、linux-probe、linux-selftest、linux-uapi、linux-cnn、linux-stress  第一個沒過的情境與它的細節
  qemu-unit、qemu-npu-*   QEMU 裝置的測試：第一個沒過的測試與原因（隨機層也看題目與答案那兩步）
  npu-fw、rtl-fw          韌體收到的 NPU 錯誤碼與第幾張、第幾層；或第一個和功能模型不同的層；或中斷版逾時

用法：scripts/locate_failure.py <項目> --root <repo> --bitexact <路徑> [--fw-dir <目錄>] [--log <檔案>]
結束碼：0 = 找到位置；1 = 沒有更細的位置可指（看 log）；2 = 用法錯誤。
"""
import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "scripts" / "golden"))

ERR_NAMES = ["NONE", "BUSY", "LAYER_TYPE", "LAYER_SIZE", "SHAPE", "ADDR", "OVERFLOW", "TOO_LARGE"]
# 錯誤碼 → 該先看哪些暫存器（docs/npu-spec.md 7.2、7.3）
ERR_HINTS = {
    2: "LAYER_ADDR 指到的不是層紀錄（種類不認得）",
    3: "層紀錄的長度 B 和內容對不上",
    4: "IN_H、IN_W、IN_C 或層的參數不合（規格 7.2 第 4 步）：先查驅動寫的暫存器與位址",
    5: "LAYER_ADDR、IN_ADDR、OUT_ADDR 沒對齊或不在 RAM 裡",
    6: "累加器超出 int32",
    7: "切到最小的塊仍放不進緩衝區",
}


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def read_log(path):
    try:
        return Path(path).read_text(encoding="utf-8", errors="replace") if path else ""
    except OSError:
        return ""


# ---------- 建置、單元測試 ----------

def locate_build(log, **_):
    m = re.search(r"^(\S+:\d+(?::\d+)?): (?:fatal )?error: (.*)$", log, re.M)
    if not m:
        return None
    return [f"定位：{m.group(1)}：{m.group(2)[:100]}"]


def locate_linux_build(log, **_):
    """核心的設定被拿掉不是編譯錯誤：說出是哪幾項（scripts/build_linux.sh 印在那句話的下面）。"""
    m = re.search(r"被核心的設定工具拿掉了.*\n((?:  CONFIG_\S+\n?)+)", log)
    return [f"定位：核心的設定被拿掉了：{'、'.join(m.group(1).split())}"] if m else locate_build(log)


def locate_unit(log, **_):
    names = list(dict.fromkeys(re.findall(r"^\[  FAILED  \] (\S+)", log, re.M)))
    names = [n for n in names if "." in n]  # 去掉「N tests, listed below」那種行
    if not names:
        return None
    lines = [f"定位：{len(names)} 個單元測試沒過，第一個是 {names[0]}"]
    m = re.search(r"^(\S+\.cpp):(\d+): Failure", log, re.M)
    if m:
        lines.append(f"  第一個沒過的檢查：{Path(m.group(1)).name}:{m.group(2)}")
    if len(names) > 1:
        lines.append("  全部：" + "、".join(names[:8]) + ("…" if len(names) > 8 else ""))
    return lines


def locate_unittest(log, **_):
    """Python unittest 的輸出：每個沒過的測試一段，開頭是「FAIL: 名稱 (」；段裡最後一個例外是原因。"""
    parts = []
    for section in re.split(r"^(?=(?:FAIL|ERROR): \w+ \()", log, flags=re.M)[1:]:
        name = re.match(r"\w+: (\w+)", section).group(1)
        reasons = re.findall(r"^[\w.]*(?:Error|Expired|Gone)\b.*", section, re.M)
        parts.append((name, reasons[-1] if reasons else "看 log"))
    if not parts:
        return None
    lines = [f"定位：{len(parts)} 個測試沒過，第一個是 {parts[0][0]}：{parts[0][1]}"]
    if len(parts) > 1:
        lines.append("  全部：" + "、".join(n for n, _ in parts[:8]) + ("…" if len(parts) > 8 else ""))
    return lines


def locate_random_layers(log, **_):
    """先產生題目、算答案，才輪到測試：前兩步的錯誤是一行，說出種子與那一層。"""
    m = re.search(r"^(?:dump_)?random_layers：.*$", log, re.M)
    return [f"定位：{m.group(0)}"] if m else locate_unittest(log)


def locate_scenarios(log, **_):
    """tests/test_qemu_*.sh 的輸出：「PASS／FAIL  情境」，沒過的情境前面或後面緊跟著「    | 細節」。"""
    lines = log.splitlines()
    failed = [i for i, s in enumerate(lines) if s.startswith("FAIL  ")]
    if not failed:
        return None
    out = [f"定位：{len(failed)} 個情境沒過，第一個是「{lines[failed[0]][6:]}」"]
    first = failed[0]
    start = first
    while start > 0 and lines[start - 1].startswith("    | "):
        start -= 1
    detail = lines[start:first] or [s for s in lines[first + 1:first + 2] if s.startswith("    | ")]
    if detail:
        out.append("  " + detail[0][6:])
    return out


# ---------- RTL（Step 20） ----------

# RTL 的模組由小到大（後面的把前面的包在裡面）。小模組壞了，包著它的測試全部跟著紅：先指最小的那一個。
RTL_SMALL_FIRST = ["SatClamp", "SkewDelay", "Requant", "AddrGen", "MacArrayRtl", "GemmRtl", "Ppu", "LayerCompute", "NpuCore"]


ASSERTION = re.compile(r"^\[(\d+)\] %Error: (\S+): Assertion failed in \S*?([^.\s]+): (.*)$", re.M)


def locate_rtl_unit(log, **_):
    """RTL 的測試失敗時會印一行「週期 t、…」或「第一個不同：…」：把它放到第一行，比測試名有用。沒有的話照一般單元測試。
    好幾個模組的測試都紅時，取最小的那個模組的。"""
    lines = locate_unit(log)
    if not lines:
        # 沒有 FAILED 那一行：可能是模擬器裡的 RTL 遇到斷言，整個程式停掉。
        for part in re.split(r"^\[ RUN      \] ", log, flags=re.M)[1:]:
            m = ASSERTION.search(part)
            if m and "$stop" in part[m.end():]:
                return [f"定位：{part.split()[0]}：斷言在週期 {int(m[1]) // 10} 叫了：{Path(m[2]).name} {m[3]}：{m[4]}"]
        return None

    def size(test):
        suite = test.split(".")[0]
        return RTL_SMALL_FIRST.index(suite) if suite in RTL_SMALL_FIRST else len(RTL_SMALL_FIRST)
    # 每個沒過的測試印的那一段：上一個 FAILED 之後，到它自己的 FAILED 為止。
    parts = re.findall(r"([\s\S]*?)^\[  FAILED  \] (\S+\.\S+) \(", log, re.M) or re.findall(r"([\s\S]*?)^\[  FAILED  \] (\S+\.\S+)", log, re.M)
    smallest = min(size(test) for _, test in parts)
    same = [(text, test) for text, test in parts if size(test) == smallest]
    # 一樣小的裡面，取第一個說得出哪個週期的；都沒說就取第一個。
    says = r"^(週期 \d+、.*|第一個不同：.*)$"
    text, test = next(((t, n) for t, n in same if re.search(says, t, re.M)), same[0])
    m = re.search(says, text, re.M)
    if m:
        lines[0] = f"定位：{test}：{m.group(1)}"
    elif len(parts) > 1:
        lines[0] = re.sub(r"第一個是 .*", f"最小的模組是 {test}", lines[0])
    check = re.findall(r"(\S+):(\d+): Failure", text[:m.start()] if m else text)
    if check:  # 沒過的檢查也換成同一個測試的
        lines[1] = f"  第一個沒過的檢查：{Path(check[-1][0]).name}:{check[-1][1]}"
    # 斷言（rtl/sva/）在違規的那個週期就叫。只看這個測試自己的輸出：Sva 那幾個測試故意違規，也會印。
    own = text.rsplit("[ RUN ", 1)[-1]
    m = ASSERTION.search(own)
    if m:
        lines.insert(1, f"  更早叫的斷言：週期 {int(m[1]) // 10}，{Path(m[2]).name} {m[3]}：{m[4]}")
    return lines


def locate_rtl_lint(log, **_):
    m = re.search(r"^%(?:Warning|Error)(?:-(\w+))?: (\S+?):(\d+):\d+: (.*)$", log, re.M)
    if not m:
        return None
    kind = f"{m.group(1)}：" if m.group(1) else ""
    return [f"定位：{Path(m.group(2)).name}:{m.group(3)}：{kind}{m.group(4)[:100]}"]


# ---------- 指令：官方測試與 Spike ----------

def spike_lines(out):
    """diff_spike.sh 的輸出 → 第一個分歧的摘要（第幾條、pc、指令）與細節。"""
    m = re.search(r"不同：第 (\d+) 條", out)
    if not m:
        return None, []
    rest = out[m.end():].splitlines()
    detail = [l.strip() for l in rest[1:6] if l.strip()]
    pc = re.search(r"pc=(0x[0-9a-f]{8})（(0x[0-9a-f]{8})）", out[m.end():])
    head = f"第 {m.group(1)} 條" + (f" pc={pc.group(1)}（指令 {pc.group(2)}）" if pc else "")
    return head, detail


def locate_riscv(log, bitexact, root, **_):
    m = re.search(r"^FAIL +(\S+?)：(.*)$", log, re.M)
    if not m:
        return None
    name = m.group(1)
    lines = [f"定位：{name} 沒過（{m.group(2)[:60]}）"]
    lst = Path(root) / "build" / "riscv-tests" / "tests.list"
    elf = next((p for p in (lst.read_text().split() if lst.exists() else []) if Path(p).name == name), None)
    if not elf:
        return lines
    r = run(["bash", str(Path(root) / "scripts" / "diff_spike.sh"), "--bitexact", bitexact, "--max-insns", "100000", elf])
    head, detail = spike_lines(r.stdout + r.stderr)
    if head:
        lines[0] += f"；和 Spike 逐指令比：{head}"
        lines += ["  " + d for d in detail]
    return lines


def locate_spike_diff(log, **_):
    m = re.search(r"^DIFF +(種子 \d+|\S+)", log, re.M)  # 種子：隨機程式（scripts/run_random.sh）
    if not m:
        return None
    head, detail = spike_lines(log[m.end():])
    return [f"定位：{m.group(1)} 和 Spike 逐指令比：{head or '不同'}"] + ["  " + d for d in detail]


# ---------- NPU：功能模型、架構模型 ----------

def npu_dump(bitexact, model, images, path, extra=()):
    r = run([bitexact, "npu-run", str(model), str(images), "--dump", str(path), *extra])
    return r.returncode == 0


def explain(bitexact, model, images, where, extra=()):
    i, k, (y, x, c) = where[0], where[1], where[2][1:]
    cmd = [bitexact, "npu-run", str(model), str(images), "--explain", f"{i},{k},{y},{x},{c}", *extra]
    r = run(cmd)
    shown = " ".join(["bitexact", "npu-run", "…", "--explain", f"{i},{k},{y},{x},{c}", *extra])
    if r.returncode != 0:
        return [f"  逐步計算（{shown}）沒有跑成：{(r.stderr or r.stdout).strip()[:120]}"]
    # 乘積項（與它的表頭）太多，留下總結的幾行
    body = [l for l in r.stdout.splitlines()[2:] if not re.match(r"^ +(\d+ +\(|項 )", l)]
    return [f"  逐步計算（{shown}）："] + ["    " + l.strip() for l in body[-6:]]


def classify(c_acc, r_acc, where, layer_type):
    if c_acc is None:
        return f"  這一層（{layer_type}）沒有累加器：錯在池化或 ReLU 本身，或這一層的輸入就不同"
    if int(c_acc[where]) == int(r_acc[where]):
        return "  累加器相同、輸出不同：錯在再量化（累加器變成 int8 的那一步）"
    return "  累加器就不同：錯在乘加或資料搬運（再量化之前）"


def requant_numpy(L, acc, c):
    import quant  # scripts/golden/quant.py
    v = quant.mbqm(int(acc), L["m"][c], L["s"][c])
    lo, hi = L["act"]
    z = v + L["out_zp"]
    return (f"  NumPy 的再量化：× m（{L['m'][c]}）、移 s（{L['s'][c]}）位 → {v}；+ 輸出 zero point {L['out_zp']} → {z}；"
            f"夾在 [{lo}, {hi}] → {min(max(z, lo), hi)}")


def locate_npu_functional(bitexact, root, **_):
    import e2e_compare
    import model as golden
    mp, ip = Path(root) / "models" / "tiny_cnn.bin", Path(root) / "models" / "test_inputs.bin"
    with tempfile.TemporaryDirectory() as tmp:
        if not npu_dump(bitexact, mp, ip, Path(tmp) / "d.bin"):
            return None
        m = golden.parse_model(mp.read_bytes())
        labels, images = golden.parse_images(ip.read_bytes())
        dump = golden.parse_dump((Path(tmp) / "d.bin").read_bytes())
    first, differ, _, _ = e2e_compare.compare(m, labels, images, dump, len(dump))
    if first is None or first[3] is None:
        return None
    i, k, kind, where, c_out, c_acc, r_out, r_acc = first
    L = m["layers"][k]
    lines = [f"定位：影像 {i} 第 {k} 層 {L['type']} 座標 {where}：C++ 輸出 {int(c_out[where])}"
             + (f"、累加器 {int(c_acc[where])}" if c_acc is not None else "")
             + f"；NumPy 輸出 {int(r_out[where])}" + (f"、累加器 {int(r_acc[where])}" if r_acc is not None else "")]
    lines.append(classify(c_acc, r_acc, where, L["type"]))
    if r_acc is not None:
        lines.append(requant_numpy(L, r_acc[where], where[3]))
    lines += explain(bitexact, mp, ip, (i, k, where))
    lines.append("  每一層有幾張不同：" + "、".join(f"第 {j} 層 {d}" for j, d in enumerate(differ)))
    return lines


def first_between(a, b):
    """兩份傾印（架構模型、功能模型）第一個不同的 (影像, 層, 座標, a 的輸出/累加器, b 的)。"""
    import numpy as np
    for i, (pa, pb) in enumerate(zip(a, b)):
        for k, ((ao, aa), (bo, ba)) in enumerate(zip(pa, pb)):
            if ao.shape != bo.shape or (aa is None) != (ba is None):
                return i, k, None, ao, aa, bo, ba  # 形狀或有沒有累加器就不同：座標沒有意義
            for x, y in ((ao, bo), (aa, ba)):
                if x is None:
                    continue
                idx = np.argwhere(x != y)
                if len(idx):
                    return i, k, tuple(int(v) for v in idx[0]), ao, aa, bo, ba
    return None


def locate_npu_cycle(bitexact, root, name="架構模型", model="cycle", buffers=(None, "8192,256,256", "8192,128,128"), **_):
    """架構模型（或 RTL：不切塊，只比預設的緩衝區）和功能模型比。"""
    label = name + (" " if name.isascii() else "")  # 英文和中文之間空一格
    import model as golden
    mp, ip = Path(root) / "models" / "tiny_cnn.bin", Path(root) / "models" / "test_inputs.bin"
    m = golden.parse_model(mp.read_bytes())
    with tempfile.TemporaryDirectory() as tmp:
        if not npu_dump(bitexact, mp, ip, Path(tmp) / "f.bin", ["--count", "100"]):
            return None
        func = golden.parse_dump((Path(tmp) / "f.bin").read_bytes())
        for buf in buffers:  # 預設，以及 tests/test_e2e_cycle.sh 用的縮小緩衝區
            extra = [f"--npu-model={model}"] + ([f"--npu-buffers={buf}"] if buf else [])
            r = run([bitexact, "npu-run", str(mp), str(ip), "--dump", str(Path(tmp) / "c.bin"), "--count", "100",
                     *extra])
            if r.returncode != 0:  # 模型本身跑不完（例外、錯誤碼）：這就是位置
                cfg = f"緩衝區 {buf}" if buf else "預設緩衝區"
                return [f"定位：{name}（{cfg}）跑不完：{(r.stderr or r.stdout).strip()[:160]}"]
            hit = first_between(golden.parse_dump((Path(tmp) / "c.bin").read_bytes()), func)
            if hit:
                break
        else:
            return None
    i, k, where, ao, aa, bo, ba = hit
    L = m["layers"][k]
    where_cfg = f"（緩衝區 {buf}）" if buf else ""
    if where is None:
        return [f"定位：{label}和功能模型第一個不同{where_cfg}：影像 {i} 第 {k} 層 {L['type']} 的形狀或累加器："
                f"{name} {ao.shape}、功能模型 {bo.shape}"]
    lines = [f"定位：{label}和功能模型第一個不同{where_cfg}：影像 {i} 第 {k} 層 {L['type']} 座標 {where}："
             f"{label}輸出 {int(ao[where])}" + (f"、累加器 {int(aa[where])}" if aa is not None else "")
             + f"；功能模型輸出 {int(bo[where])}" + (f"、累加器 {int(ba[where])}" if ba is not None else "")]
    lines.append(classify(aa, ba, where, L["type"]))
    lines += explain(bitexact, mp, ip, (i, k, where), extra)
    return lines


def locate_rtl_e2e(bitexact, root, **_):
    return locate_npu_cycle(bitexact, root, name="RTL", model="rtl", buffers=(None,))


# ---------- 韌體 ----------

def locate_fw(bitexact, root, fw_dir, modes=(("functional", "NPU 功能模型"), ("cycle", "NPU 架構模型")), **_):
    """和 tests/test_npu_fw.sh 一樣跑輪詢版、中斷版，各配 NPU 的幾種模型。"""
    if not fw_dir:
        return None
    fw = Path(fw_dir)
    runs = {}
    for mode, mode_name in modes:
        for ver, ver_name in (("poll", "輪詢版"), ("irq", "中斷版")):
            r = run([bitexact, "run", str(fw / f"npu_demo_{ver}.elf"), f"--npu-model={mode}",
                     "--max-insns", "30000000"])
            runs[(ver, mode)] = r
            where = f"{ver_name}（{mode_name}）"
            m = re.search(r"^npu error (\d+) \((\w+)\) at image (\d+) layer (\d+)$", r.stdout, re.M)
            if m:
                code = int(m.group(1))
                return [f"定位：韌體收到 NPU 的錯誤碼 {code}（{m.group(2)}）：第 {m.group(3)} 張第 {m.group(4)} 層，{where}",
                        "  " + ERR_HINTS.get(code, "見 docs/npu-spec.md 7.3")]
            if "TIMEOUT" in r.stderr:
                hint = "查 NPU 的中斷線怎麼交給核心（mip.MEIP）、mie.MEIE、mstatus.MIE、CTRL.IRQ_EN" if ver == "irq" \
                    else "查驅動的輪詢迴圈與 STATUS.BUSY"
                return [f"定位：{where}等不到 NPU 完成（逾時）", "  " + hint]
    ref = run([sys.executable, str(Path(root) / "scripts" / "npu_fw_reference.py"), "--bitexact", bitexact])
    if ref.returncode == 0:
        want = [l for l in ref.stdout.splitlines() if l.startswith("layer ")]
        for (ver, mode), r in runs.items():
            got = [l for l in r.stdout.splitlines() if l.startswith("layer ")]
            for w, g in zip(want, got):
                if w != g:
                    return [f"定位：韌體的檢查碼從這一層開始和功能模型不同（{ver}、{mode}）：{g}"
                            f"（應為 {w.split(' crc ')[1]}）"]
    return None


def locate_rtl_fw(bitexact, root, fw_dir, **_):
    return locate_fw(bitexact, root, fw_dir, modes=(("rtl", "NPU 是 RTL"),))


HANDLERS = {
    "qemu-build": locate_build,
    "linux-build": locate_linux_build,
    "linux-host-build": locate_build,
    "linux-boot": locate_scenarios,
    "linux-probe": locate_scenarios,
    "linux-selftest": locate_scenarios,
    "linux-uapi": locate_scenarios,
    "linux-cnn": locate_scenarios,
    "linux-stress": locate_scenarios,
    "qemu-host-build": locate_build,
    "qemu-board": locate_scenarios,
    "qemu-unit": locate_unittest,
    "qemu-npu-regs": locate_unittest,
    "qemu-npu-random": locate_random_layers,
    "qemu-fw": locate_scenarios,
    "rtl-lint": locate_rtl_lint,
    "rtl-unit": locate_rtl_unit,
    "riscv-tests": locate_riscv,
    "spike-diff": locate_spike_diff,
    "random-isa": locate_spike_diff,
    "e2e-cnn": locate_npu_functional,
    "npu-run-tests": locate_npu_functional,
    "cycle-vs-functional": locate_npu_cycle,
    "e2e-cycle": locate_npu_cycle,
    "npu-fw": locate_fw,
    "rtl-e2e": locate_rtl_e2e,
    "rtl-fw": locate_rtl_fw,
}


# 只看 log 就能定位的：沒有 bitexact 可跑也沒關係。
LOG_ONLY = (locate_build, locate_unit, locate_unittest, locate_scenarios, locate_spike_diff, locate_rtl_unit, locate_rtl_lint)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("item")
    ap.add_argument("--root", default=str(ROOT))
    ap.add_argument("--bitexact", default="")
    ap.add_argument("--fw-dir", default="")
    ap.add_argument("--log", default="")
    a = ap.parse_args()
    log = read_log(a.log)
    if a.item.startswith("build-"):
        handler = locate_build
    elif a.item.startswith("unit-"):
        handler = locate_unit
    else:
        handler = HANDLERS.get(a.item)
    lines = None
    if handler and (a.bitexact and Path(a.bitexact).exists() or handler in LOG_ONLY):
        try:
            lines = handler(log=log, bitexact=a.bitexact, root=a.root, fw_dir=a.fw_dir)
        except Exception as e:  # 定位本身出錯不能蓋掉原本的失敗：說出來就好
            lines = [f"定位：（定位工具出錯：{type(e).__name__}: {e}）"]
    if not lines:
        print("定位：沒有更細的位置可指，見這一項的 log")
        return 1
    print("\n".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main())
