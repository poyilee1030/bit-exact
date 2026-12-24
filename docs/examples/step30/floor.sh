#!/usr/bin/env bash
# docs/examples/step30/floor.sh — 拿掉產生器的一條約束（直接安排除法溢位的那一對），看覆蓋率的下限會不會紅。
# 在 /tmp/step30/floor 的副本裡改，repo 本身不動。在 repo 根目錄執行（要先建置過 build/dev、裝好 Spike）。
set -euo pipefail
D=/tmp/step30/floor
rm -rf "$D"; mkdir -p "$D"
cp -r scripts spec test tests "$D"
python3 - "$D/scripts/gen_random_rv32.py" <<'PY'
import sys
s = open(sys.argv[1], encoding="utf-8").read()
old = 'if name in ("div", "rem") and self.r.range(0, 7) == 0:'
if s.count(old) != 1:
    sys.exit("找不到那條約束：產生器的寫法變了，要跟著改")
open(sys.argv[1], "w", encoding="utf-8").write(s.replace(old, "if False:"))
PY
"$D/scripts/run_random.sh" --bitexact build/dev/bitexact --count 200 --logs "$D/logs" | tail -n 1
scripts/run_isa_coverage.sh --bitexact build/dev/bitexact --random-logs "$D/logs" --floor spec/coverage_floor.toml |
    grep -E '^分組|^除法|^合計|下限'
