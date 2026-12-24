#!/usr/bin/env python3
"""scripts/shrink.py — 把和 Spike 不同的隨機程式縮成最短、而且還是同一種錯的程式（Step 30）。

用法：scripts/shrink.py <程式.S> --bitexact <路徑> [-o 縮短後.S] [--check 命令]
  程式.S 是 scripts/gen_random_rv32.py 產生的（run_random.sh 失敗時留在 build/random-fail/）。
  預設寫到 <程式>.small.S。--check 換掉「還錯不錯」的判斷：執行「命令 某程式.S」，
  結束碼 0 = 沒有錯、1 = 有錯（印出是哪一種錯）、2 = 沒辦法判斷。

方法叫 delta debugging（ddmin）：先試著一次刪一半，不行就四分之一、八分之一…直到一條一條刪；每刪一次就重跑。
  - 暫存器先全部清成 0（RANDOM_ZERO）：設初值的 li 被刪掉時，不會改成在比兩邊開機後的殘值
  - 標籤不刪，分支才有地方跳；最後沒有人用的標籤一起拿掉
  - 刪完要還是「同一種錯」（第一條不同的是同一種指令、同一種不同）才算數，不然會縮到另一個不相干的錯

結束碼：0 = 縮好了、2 = 這支程式本來就沒有錯、或沒辦法比對。
"""
import argparse
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))
import isa_coverage  # noqa: E402

LABEL = re.compile(r"^(\w+):\s*$")


class Unusable(Exception):
    pass


def ddmin(items, fails):
    """回傳 items 的子序列：fails 還成立，而且再少任何一個都不成立。fails(items) 已知成立，不再問。"""
    asked = {}

    def ask(sub):
        key = tuple(sub)
        if key not in asked:
            asked[key] = fails(sub)
        return asked[key]
    items = list(items)
    n = 2
    while items:
        size = -(-len(items) // n)
        # 從後面刪起：前面的多半是準備動作，後面的才靠它。
        for start in reversed(range(0, len(items), size)):
            rest = items[:start] + items[start + size:]
            if ask(rest):
                items, n = rest, max(n - 1, 2)
                break
        else:
            if size == 1:
                break
            n = min(n * 2, len(items))
    return items


def split_program(text):
    """程式 → (開頭到 RANDOM_BEGIN 再加 RANDOM_ZERO, 中間的每一行, RANDOM_END 到最後)。"""
    lines = text.splitlines()
    try:
        a = next(i for i, l in enumerate(lines) if l.strip() == "RANDOM_BEGIN")
        b = next(i for i, l in enumerate(lines) if l.strip() == "RANDOM_END")
    except StopIteration:
        raise Unusable("看不出是 gen_random_rv32.py 產生的程式（沒有 RANDOM_BEGIN、RANDOM_END）") from None
    start = a + 1
    if start < b and lines[start].strip() == "RANDOM_ZERO":  # 已經縮過一次的
        start += 1
    return [*lines[:a + 1], "    RANDOM_ZERO"], lines[start:b], lines[b:]


def join_program(head, body, tail):
    """接回去；沒有人跳過去的標籤拿掉。"""
    used = set(re.findall(r"\w+", "\n".join(l for l in body if not LABEL.match(l))))
    return "\n".join([*head, *(l for l in body if not LABEL.match(l) or LABEL.match(l)[1] in used), *tail]) + "\n"


def instructions(body):
    return sum(1 for l in body if l.strip() and not LABEL.match(l) and not l.strip().startswith("#"))


def spike_check(bitexact, length):
    """回傳函式：程式檔 → (結束碼, 哪一種錯或原因)。和 Spike 逐條比，第一條不同的是哪種指令。"""
    # 迴圈的計數被刪掉時程式可能不會結束：上限抓緊，當成「沒有錯」丟掉。Spike 每個例外少算 5000 步。
    # Spike 的上限和 run_random.sh 同一個算法：一項可能在 6 圈的迴圈裡，每圈一次例外。
    limit = length * 100 + 10000

    def check(path):
        with tempfile.TemporaryDirectory() as d:
            elf = f"{d}/p.elf"
            r = subprocess.run(["riscv64-unknown-elf-gcc", "-march=rv32im_zicsr_zifencei", "-mabi=ilp32", "-nostdlib", "-nostartfiles",
                                f"-I{ROOT}/test/asm", "-T", f"{ROOT}/test/asm/elf_sample.ld", str(path), "-o", elf], capture_output=True, text=True)
            if r.returncode:
                return 2, "組譯失敗：" + r.stderr.strip()[:200]
            r = subprocess.run(["bash", str(ROOT / "scripts" / "diff_spike.sh"), "--bitexact", bitexact, "--max-insns", str(limit),
                                "--spike-insns", str(limit + length * 30000), "--keep", d, elf], capture_output=True, text=True)
            if r.returncode != 1:
                return r.returncode, (r.stdout + r.stderr).strip()[-300:]
            return 1, kind_of(r.stdout, Path(d, "p.elf.ours.log").read_text())
    return check


def kind_of(out, log):
    """diff_spike.sh 的輸出 → 哪一種錯：同一個 PC 寫出不同的值，或走到不同的地方。

    走到不同的地方有兩種。有一邊照順序走到上一條的 PC + 4：那一條在另一邊進了 trap（trap 的指令不在紀錄裡），錯的是它。
    否則是上一條自己跳錯了。
    """
    def op(insn):
        return isa_coverage.decode(int(insn, 16))[0] or "認不得的指令"
    same_pc = re.search(r"不同：第 \d+ 條.*\n\s+pc=0x[0-9a-f]+（0x([0-9a-f]+)）", out)
    if same_pc:
        return f"{op(same_pc[1])} 的結果不同"
    prev = re.search(r"上一條 pc=0x([0-9a-f]+)）", out)
    insn = prev and re.search(rf"0x{prev[1]} \(0x([0-9a-f]+)\)", log)
    if insn and int(insn[1], 16) & 0x7F not in (0x63, 0x67, 0x6F, 0x73):  # 分支、jalr、jal、mret：下一條本來就不一定是 PC + 4
        for pc, word in re.findall(r"0x([0-9a-f]{8})（0x([0-9a-f]+)）", out):
            if int(pc, 16) == int(prev[1], 16) + 4:
                return f"{op(word)} 只有一邊進了 trap"
    return f"{op(insn[1])} 之後走到不同的地方" if insn else "一邊提早結束"


def command_check(command):
    def check(path):
        r = subprocess.run([command, str(path)], capture_output=True, text=True)
        return r.returncode, (r.stdout + r.stderr).strip()
    return check


def shrink(text, check, workdir, seconds=float("inf")):
    """回傳 (縮短後的程式, 哪一種錯, 縮之前幾條, 縮之後幾條, 試了幾次, 有沒有縮到底)。時間到就停，拿目前最短的。"""
    head, body, tail = split_program(text)
    path = Path(workdir) / "try.S"
    runs, done, end = 0, True, time.monotonic() + seconds

    def run(lines):  # 用現在的 tail（下面會換）
        nonlocal runs, done
        if runs and time.monotonic() > end:
            done = False
            return 0, "時間到"
        runs += 1
        path.write_text(join_program(head, lines, tail), encoding="utf-8")
        return check(path)
    rc, kind = run(body)
    if rc == 0:
        raise Unusable("這支程式沒有失敗：兩邊相同，沒有東西可以縮")
    if rc != 1:
        raise Unusable(f"沒辦法比對：{kind}")
    # 標籤不在可以刪的清單裡：留在原位，刪掉的是它們之間的指令。
    movable = [i for i, l in enumerate(body) if not LABEL.match(l)]
    fixed = set(range(len(body))) - set(movable)

    def build(keep):
        keep = set(keep) | fixed
        return [l for i, l in enumerate(body) if i in keep]
    left = build(ddmin(movable, lambda keep: run(build(keep)) == (1, kind)))
    # 資料區的 64 個初值：全部換成 0 還會錯，就換掉。
    words = [i for i, l in enumerate(tail) if re.fullmatch(r"\s*\.word 0x[0-9a-f]+", l)]
    if words:
        full = tail
        tail = [l for i, l in enumerate(full) if i not in words[1:]]
        tail[words[0]] = f"    .zero {4 * len(words)}"
        if run(left) != (1, kind):
            tail = full
    return join_program(head, left, tail), kind, instructions(body), instructions(left), runs, done


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("program", type=Path)
    ap.add_argument("--bitexact", required=True)
    ap.add_argument("--check")
    ap.add_argument("-o", "--output", type=Path)
    ap.add_argument("--seconds", type=float, default=float("inf"))
    args = ap.parse_args(argv)
    try:
        text = args.program.read_text(encoding="utf-8")
        check = command_check(args.check) if args.check else spike_check(args.bitexact, text.count("\n"))
        with tempfile.TemporaryDirectory() as d:
            small, kind, before, after, runs, done = shrink(text, check, d, args.seconds)
        out = args.output or args.program.with_suffix(".small.S")
        first, _, rest = small.partition("\n")
        out.write_text(f"{first}\n# 縮短：scripts/shrink.py，{before} 條 → {after} 條；原本的錯：{kind}\n{rest}", encoding="utf-8")
    except (OSError, Unusable) as e:
        print(f"無法縮短：{e}", file=sys.stderr)
        return 2
    print(f"{before} 條 → {after} 條（試了 {runs} 次），還是同一種錯：{kind}" + ("" if done else "（時間到，還可以再短）"))
    print(f"寫到 {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
