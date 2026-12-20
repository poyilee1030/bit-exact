#!/usr/bin/env bash
# tests/test_npu_run.sh — bitexact npu-run 與 scripts/e2e_compare.py，用 test_golden_model.py 裡的小模型。
#
# 用法：tests/test_npu_run.sh <bitexact 執行檔>
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法測試。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -eq 1 ]] || { echo "用法：tests/test_npu_run.sh <bitexact>" >&2; exit 2; }
BITEXACT="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
[[ -x "$BITEXACT" ]] || { echo "無法測試：找不到 $BITEXACT" >&2; exit 2; }
COMPARE="$ROOT/scripts/e2e_compare.py"

PASSED=0
FAILED=0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

check() {
    local desc="$1" want="$2" patterns="$3"
    shift 3
    local out rc=0 ok=1 p
    out="$("$@" 2>&1)" || rc=$?
    [[ "$rc" == "$want" ]] || ok=0
    IFS='|' read -ra pats <<<"$patterns"
    for p in "${pats[@]}"; do
        [[ -z "$p" ]] && continue
        grep -qE -- "$p" <<<"$out" || { ok=0; echo "  輸出缺少：$p"; }
    done
    if [[ "$ok" == 1 ]]; then
        echo "PASS  $desc"; PASSED=$((PASSED + 1))
    else
        echo "FAIL  $desc（結束碼 $rc，期待 $want）"; sed 's/^/    | /' <<<"$out"; FAILED=$((FAILED + 1))
    fi
}

# 小模型：輸出只有一類，預測永遠是 0；三張圖的答案是 0、0、1，所以答對 2 張。
python3 -c "
import sys; sys.path.insert(0, '$ROOT/tests'); sys.path.insert(0, '$ROOT/scripts/golden')
import numpy as np, model, test_golden_model as t
open('$WORK/tiny.bin', 'wb').write(model.pack_model(t.tiny()))
imgs = np.array([[3, -7, 10, 2], [1, 2, 3, 4], [-100, 50, 127, -128]]).reshape(3, 2, 2, 1)
open('$WORK/in.bin', 'wb').write(model.pack_images(imgs, [0, 0, 1]))
open('$WORK/in_wrong_shape.bin', 'wb').write(model.pack_images(np.zeros((1, 3, 3, 1)), [0]))
# 讀檔時（全 0 的輸入）累加器只有 bias，放得下；第二張影像讓累加器超出 int32。
fc = {'type': 'fully_connected', 'weights': np.full((1, 4), 127), 'bias': [2**31 - 1 - 100], 'm': [1 << 30],
      's': [1], 'act': (-128, 127), 'out_zp': 0, 'out_scale': 1.0}
m = {'input_shape': (2, 2, 1), 'input_scale': 1.0, 'input_zp': 0, 'layers': [fc]}
open('$WORK/overflow.bin', 'wb').write(model.pack_model(m))
open('$WORK/in_overflow.bin', 'wb').write(model.pack_images(np.array([0, 0, 0, 0, 1, 1, 1, 1]).reshape(2, 2, 2, 1), [0, 0]))
open('$WORK/in_empty.bin', 'wb').write(model.pack_images(np.zeros((0, 2, 2, 1), dtype=int), []))
# 功能模型跑得動、NPU 放不下：全連接的輸入整個要進 IBUF，96 × 96 = 9216 位元組 > 8 KiB（切塊也沒用）。
big = {'type': 'fully_connected', 'weights': np.ones((1, 96 * 96), dtype=int), 'bias': [0], 'm': [1 << 30],
       's': [1], 'act': (-128, 127), 'out_zp': 0, 'out_scale': 1.0}
m = {'input_shape': (96, 96, 1), 'input_scale': 1.0, 'input_zp': 0, 'layers': [big]}
open('$WORK/big.bin', 'wb').write(model.pack_model(m))
open('$WORK/in_big.bin', 'wb').write(model.pack_images(np.zeros((1, 96, 96, 1), dtype=int), [0]))
"
printf 'XXXX' >"$WORK/junk.bin"

check "沒給檔案是用法錯誤" 2 "用法" "$BITEXACT" npu-run
check "模型檔壞掉時說出原因" 2 "魔術字" "$BITEXACT" npu-run "$WORK/junk.bin" "$WORK/in.bin"
check "影像的形狀和模型不同" 2 "形狀" "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in_wrong_shape.bin"
check "跑三張、印出答對幾張" 0 "3 張|答對 2 張" "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin"
check "--count 只跑前幾張" 0 "2 張|答對 2 張" "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --count 2
check "--count 比張數多是用法錯誤" 2 "用法|張數" "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --count 4
check "--count 0 是用法錯誤" 2 "用法" "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --count 0
check "跑到一半累加器溢位：說出第幾張，不留下半個傾印檔" 2 "影像 1|累加器超出 int32" \
    "$BITEXACT" npu-run "$WORK/overflow.bin" "$WORK/in_overflow.bin" --dump "$WORK/partial.bin"
check "（上一項）傾印檔不在" 0 "" test ! -e "$WORK/partial.bin"
check "--npu-model 只收 functional 或 cycle" 2 "用法" "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --npu-model=fast
check "--npu-model=cycle：同樣的答對張數，多印週期" 0 "3 張|答對 2 張|架構模型（N = 8）|每張 [0-9]+ 週期" \
    "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --npu-model=cycle
check "--npu-model=cycle：池化那一列的「—」和利用率的 % 對齊" 0 "max_pool .*[0-9] {11}—\$" \
    "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --npu-model=cycle
check "--npu-buffers 只配 --npu-model=cycle" 2 "用法" "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --npu-buffers=256,256,256
check "--npu-buffers 要剛好 3 個正整數" 2 "用法" \
    "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --npu-model=cycle --npu-buffers=256,256
check "--csv 只配 --npu-model=cycle" 2 "用法" "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --csv "$WORK/x.csv"
check "--npu-buffers 與 --csv：印出緩衝區、寫出每一層的 CSV" 0 "IBUF 64、WBUF 64、OBUF 32" \
    "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --npu-model=cycle --npu-buffers=64,64,32 --csv "$WORK/l.csv"
check "（上一項）CSV 有標頭與 3 層" 0 "^layer,type,tiles,compute,transfer,wait,total,bytes,useful_macs$|^2,fully_connected," \
    cat "$WORK/l.csv"
check "沒有影像時 --csv 照樣寫出標頭" 0 "^layer,type,tiles," \
    bash -c '"$0" npu-run "$1" "$2" --npu-model=cycle --csv "$3" > /dev/null && cat "$3"' \
    "$BITEXACT" "$WORK/tiny.bin" "$WORK/in_empty.bin" "$WORK/empty.csv"
# run 也能選 NPU 的模型（規格第 10 節）：組語程式讀到的 CYCLES 是 16（功能模型）或 59（架構模型）。
RELU_ELF="$(dirname "$BITEXACT")/test/asm/npu_relu.elf"
if [[ -f "$RELU_ELF" ]]; then
    check "run --npu-model=functional：NPU 固定 16 個週期" 0 "x13 0x00000010" \
        bash -c '"$0" run "$1" --npu-model=functional --trace "$2" > /dev/null 2>&1 && grep "mem 0x1001001c" "$2"' \
        "$BITEXACT" "$RELU_ELF" "$WORK/relu_f.log"
    check "run 預設是架構模型：59 個週期" 0 "x13 0x0000003b" \
        bash -c '"$0" run "$1" --trace "$2" > /dev/null 2>&1 && grep "mem 0x1001001c" "$2"' \
        "$BITEXACT" "$RELU_ELF" "$WORK/relu_c.log"
    check "run --npu-model 只收 functional 或 cycle" 2 "用法" "$BITEXACT" run "$RELU_ELF" --npu-model=fast
else
    echo "FAIL  找不到 $RELU_ELF（要先建置單元測試）"; FAILED=$((FAILED + 1))
fi
check "功能模型跑得動的大模型" 0 "1 張" "$BITEXACT" npu-run "$WORK/big.bin" "$WORK/in_big.bin"
check "--npu-model=cycle：放不進 NPU 時說出影像、層與錯誤碼" 2 "影像 0|第 0 層|放不進|NPU 錯誤碼 7" \
    "$BITEXACT" npu-run "$WORK/big.bin" "$WORK/in_big.bin" --npu-model=cycle
check "--npu-model=cycle 的傾印也和 NumPy 每一層相同" 0 "" \
    "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --npu-model=cycle --dump "$WORK/dump_cycle.bin"
check "（上一項）比對" 0 "3 張 × 3 層全部相同" python3 "$COMPARE" "$WORK/tiny.bin" "$WORK/in.bin" "$WORK/dump_cycle.bin"
check "--dump 寫出逐層傾印" 0 "" "$BITEXACT" npu-run "$WORK/tiny.bin" "$WORK/in.bin" --dump "$WORK/dump.bin"
check "C++ 和 NumPy 每一層都相同" 0 "3 張 × 3 層|全部相同" \
    python3 "$COMPARE" "$WORK/tiny.bin" "$WORK/in.bin" "$WORK/dump.bin"

# 改掉第三張圖的最後一層（全連接）輸出：比對要指出影像 2、第 2 層、座標，並印出兩邊的值。
python3 -c "
b = bytearray(open('$WORK/dump.bin', 'rb').read())
b[-5] ^= 1    # 最後一筆是全連接：…、1 個 int8 輸出、1 個 i32 累加器；倒數第 5 個位元組是輸出
open('$WORK/dump_bad.bin', 'wb').write(bytes(b))
"
check "比對指出第一個不同的影像、層、座標" 1 "第一個不同|影像 2|第 2 層|fully_connected|\(0, 0, 0, 0\)" \
    python3 "$COMPARE" "$WORK/tiny.bin" "$WORK/in.bin" "$WORK/dump_bad.bin"
check "傾印的張數和影像檔不同是讀取錯誤" 2 "張數" \
    python3 "$COMPARE" "$WORK/tiny.bin" "$WORK/in.bin" "$WORK/dump.bin" --count 2

# --explain（Step 19）：一個輸出元素怎麼算出來。用入庫的小 CNN；期待的累加器與輸出從功能模型的傾印取。
CNN="$ROOT/models/tiny_cnn.bin"
CNN_IN="$ROOT/models/test_inputs.bin"
"$BITEXACT" npu-run "$CNN" "$CNN_IN" --count 1 --dump "$WORK/cnn.bin" > /dev/null
pick() {  # pick <層> <y> <x> <c>：印「累加器 輸出」（沒有累加器的層印 - 輸出）
    python3 -c "
import sys; sys.path.insert(0, '$ROOT/scripts/golden'); import model
d = model.parse_dump(open('$WORK/cnn.bin', 'rb').read())[0][$1]
o, a = d
print('-' if a is None else int(a[0, $2, $3, $4]), int(o[0, $2, $3, $4]))"
}
read -r acc out <<<"$(pick 0 3 4 5)"
check "--explain 卷積：每一項乘積與累加、bias、再量化，累加器與輸出等於傾印" 0 \
    "第 0 層 conv2d，輸出座標 \(3, 4, 5\)|^ +9 +\(|\+ bias|累加器 = $acc（模型算的：$acc）|夾在 \[-128, 127\] → $out（模型算的：$out）" \
    "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 0,0,3,4,5
read -r acc out <<<"$(pick 2 1 2 3)"
check "--explain depthwise：一個輸入通道，9 項" 0 \
    "第 2 層 depthwise_conv2d|^ +9 +\(|累加器 = $acc（模型算的：$acc）|→ $out（模型算的：$out）" \
    "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 0,2,1,2,3
read -r acc out <<<"$(pick 6 0 0 7)"
check "--explain 全連接：K = 64 項" 0 "第 6 層 fully_connected|^ +64 +\(|累加器 = $acc（模型算的：$acc）|→ $out（模型算的：$out）" \
    "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 0,6,0,0,7
read -r acc out <<<"$(pick 3 0 1 2)"
check "--explain ReLU：夾在輸入的 zero point" 0 "第 3 層 relu|zero point -35|→ $out（模型算的：$out）" \
    "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 0,3,0,1,2
read -r acc out <<<"$(pick 1 2 3 4)"
check "--explain 最大池化：列出窗內的值" 0 "第 1 層 max_pool|窗內 4 個值|→ $out（模型算的：$out）" \
    "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 0,1,2,3,4
read -r acc out <<<"$(pick 4 1 1 9)"
check "--explain 配架構模型：模型算的值照樣相同" 0 "累加器 = $acc（模型算的：$acc）" \
    "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 0,4,1,1,9 --npu-model=cycle
check "--explain 座標超出輸出是用法錯誤" 2 "超出|8x8x8" "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 0,0,8,0,0
check "--explain 的層號超出" 2 "第 7 層" "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 0,7,0,0,0
check "--explain 的影像超出" 2 "影像 300" "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 300,0,0,0,0
check "--explain 不是 5 個數字是用法錯誤" 2 "用法" "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 0,0,0,0
check "--explain 不能配 --dump" 2 "用法" "$BITEXACT" npu-run "$CNN" "$CNN_IN" --explain 0,0,0,0,0 --dump "$WORK/x.bin"

echo "test_npu_run: $PASSED passed, $FAILED failed"
[[ "$FAILED" == 0 ]]
