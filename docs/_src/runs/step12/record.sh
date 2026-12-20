#!/usr/bin/env bash
# 重錄第十二章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step12/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step12

save() {
    local name="$1" want="$2" got="$3"
    if [[ "$got" != "$want" ]]; then
        echo "錄 $name 失敗：結束碼 $got，預期 $want（輸出留在 $OUT/$name.tmp）" >&2
        exit 1
    fi
    mv "$OUT/$name.tmp" "$OUT/$name"
}

{
cmake -S . -B build/dev -G Ninja > /dev/null &&
cmake --build build/dev > /dev/null &&
./build/dev/test/bitexact_tests --gtest_filter='ConvVectors*' --gtest_brief=1 &&
python3 scripts/gen_conv_vectors.py --check test/vectors
} > $OUT/run_vectors.txt.tmp 2>&1
save run_vectors.txt 0 $?

{
python3 -c '
import sys; sys.path.insert(0, "scripts/golden"); import conv, numpy as np
x = np.full((1, 3, 3, 1), 10); w = np.ones((1, 3, 3, 1)); zp = 5
_, good = conv.conv2d(x, w, None, 1, 1, "same", zp, 0, [2**30], [0])
x0 = np.pad(x, ((0, 0), (1, 1), (1, 1), (0, 0)), constant_values=0)  # 錯的：四周填 0
_, bad = conv.conv2d(x0, w, None, 1, 1, "valid", zp, 0, [2**30], [0])
print("填 zero point（對）：", good[0, :, :, 0].tolist())
print("填 0（錯）：        ", bad[0, :, :, 0].tolist())'
} > $OUT/padding_acc.txt.tmp 2>&1
save padding_acc.txt 0 $?

{
python3 -c '
import sys; sys.path.insert(0, "scripts/golden"); import conv
for n, f, s in ((7, 3, 1), (7, 3, 2), (6, 3, 2), (4, 5, 1)):
    v = conv.output_size(n, f, s, "valid")
    o, p = conv.output_size(n, f, s, "same"), conv.padding_before(n, f, s, "same")
    print(f"輸入 {n}、濾波器 {f}、stride {s}：VALID 輸出 {v}；SAME 輸出 {o}、前面補 {p}")'
} > $OUT/sizes.txt.tmp 2>&1
save sizes.txt 0 $?

{
bash docs/examples/step12/pad_zero.sh
} > $OUT/pad_zero.txt.tmp 2>&1
save pad_zero.txt 0 $?

{
./build/dev/test/bitexact_tests --gtest_filter='Conv2d*:Depthwise*:ConvVectors*' --gtest_brief=1 &&
python3 tests/test_golden_conv.py 2>&1 | tail -3 &&
python3 tests/test_compare_tensors.py 2>&1 | tail -3
} > $OUT/tests_step12.txt.tmp 2>&1
save tests_step12.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
