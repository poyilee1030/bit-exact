#!/usr/bin/env bash
# scripts/nightly_random.sh — 每晚換新的種子，在時間上限內能跑多少跑多少（Step 30）。
#
# 用法：scripts/nightly_random.sh [--day YYYYMMDD] [--run N] [--minutes M] [--programs P] [--layers L]
#                                 [--bitexact <路徑>] [--rtl-tests <路徑>] [--keep <目錄>]
#   --day       種子由日期決定，預設今天（UTC）。同一個日期在任何機器上跑的是同一批，所以昨晚的失敗今天能重跑
#   --run       同一天的第幾次，0–99，預設 0。CI 用工作流程的編號：排程常晚好幾個小時才開始，兩晚可能落在同一個 UTC 日期
#   --minutes   時間上限，預設 10；時間到就不再開始新的一批。0 = 只跑一批
#   --programs  一批幾支隨機指令程式（和 Spike 比），預設 200
#   --layers    一批幾個隨機層（功能模型、架構模型、RTL），預設 5000
#   --keep      指令程式不同時留在哪裡，預設 build/random-fail
#   沒有給 --bitexact 與 --rtl-tests 時，用 Release 另外建一份（build/nightly）。
#
# 紅的不一定是今天改壞的：每晚的種子不同，可能是以前就有、今天才碰到。所以失敗時印出種子、重現的指令與縮短後的案例。
# 結束碼：0 = 全部相同、1 = 有不同、2 = 無法比對。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DAY="$(date -u +%Y%m%d)"; RUN=0; MINUTES=10; PROGRAMS=200; LAYERS=5000; BITEXACT=""; RTL=""; KEEP="$ROOT/build/random-fail"
die2() { echo "無法比對：$*" >&2; exit 2; }
while [[ $# -gt 0 ]]; do
    [[ $# -ge 2 ]] || die2 "$1 後面要接一個值（用法見腳本開頭）"
    case "$1" in
        --day) DAY="$2" ;;
        --run) RUN="$2" ;;
        --minutes) MINUTES="$2" ;;
        --programs) PROGRAMS="$2" ;;
        --layers) LAYERS="$2" ;;
        --bitexact) BITEXACT="$2" ;;
        --rtl-tests) RTL="$2" ;;
        --keep) KEEP="$2" ;;
        *) die2 "不認得的參數：$1（用法見腳本開頭）" ;;
    esac
    shift 2
done
[[ "$DAY" =~ ^[1-9][0-9]{7}$ ]] || die2 "--day 要是 YYYYMMDD：$DAY"
[[ "$RUN" =~ ^(0|[1-9][0-9]?)$ ]] || die2 "--run 要是 0 到 99：$RUN"
# 不收前面的 0：bash 的算術會把 010 當成八進位。
[[ "$MINUTES" =~ ^(0|[1-9][0-9]{0,3})$ ]] || die2 "--minutes 要是整數：$MINUTES"
[[ "$PROGRAMS" =~ ^[1-9][0-9]{0,5}$ && "$LAYERS" =~ ^[1-9][0-9]{0,5}$ ]] || die2 "--programs、--layers 要是正整數：$PROGRAMS、$LAYERS"

LOG="$(mktemp)"
trap 'rm -f "$LOG"' EXIT
if [[ -z "$BITEXACT" || -z "$RTL" ]]; then
    B="$ROOT/build/nightly"
    { cmake -S "$ROOT" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release &&
      cmake --build "$B" --target bitexact bitexact_rtl_tests; } > "$LOG" 2>&1 || die2 "建置失敗：$(tail -n 5 "$LOG")"
    BITEXACT="${BITEXACT:-$B/bitexact}"; RTL="${RTL:-$B/test/rtl/bitexact_rtl_tests}"
fi
[[ -x "$BITEXACT" && -x "$RTL" ]] || die2 "找不到可執行的 $BITEXACT 或 $RTL"

# 日期、第幾次、六位數的流水號：2026122400000000 起。兩種各自從同一個數開始，互不相干。
BASE=$(((DAY * 100 + RUN) * 1000000))
echo "種子從 $BASE 開始，最多 $MINUTES 分鐘"
END=$((SECONDS + MINUTES * 60))
programs=0; insns=0; layers=0; cycles=0; rc=0
while :; do
    # 指令程式
    r=0; bash "$ROOT/scripts/run_random.sh" --bitexact "$BITEXACT" --seed $((BASE + programs)) --count "$PROGRAMS" --keep "$KEEP" > "$LOG" 2>&1 || r=$?
    if [[ "$r" != 0 ]]; then cat "$LOG"; rc="$r"; break; fi
    insns=$((insns + $(sed -nE 's/.*合計 ([0-9]+) 條指令.*/\1/p' "$LOG")))
    programs=$((programs + PROGRAMS))
    # 隨機的層
    r=0; BITEXACT_RTL_FIRST=$((BASE + layers)) BITEXACT_RTL_LAYERS="$LAYERS" "$RTL" --gtest_filter='NpuRandom.ThreeModelsAgree' > "$LOG" 2>&1 || r=$?
    if [[ "$r" != 0 ]] || ! grep -q "^隨機 $LAYERS 層" "$LOG"; then
        grep -E -A8 '第一個不同|^C\+\+ exception' "$LOG" | head -n 20 || tail -n 20 "$LOG"
        # 說得出哪裡不同才是「不同」；其他（跑不起來、沒有這個測試）是沒辦法比。
        if grep -q '第一個不同' "$LOG"; then rc=1; else rc=2; fi
        break
    fi
    cycles=$((cycles + $(sed -nE 's/^隨機 .*；([0-9]+) 個週期$/\1/p' "$LOG")))
    layers=$((layers + LAYERS))
    [[ $SECONDS -lt $END ]] || break
done
echo "相同的：$programs 支程式（$insns 條指令）、$layers 個隨機層（$cycles 個 NPU 週期）"
if [[ "$rc" != 0 ]]; then
    echo "重跑這一晚：scripts/nightly_random.sh --day $DAY --run $RUN --minutes $MINUTES --programs $PROGRAMS --layers $LAYERS"
fi
exit "$rc"
