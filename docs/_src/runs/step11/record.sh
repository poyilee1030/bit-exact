#!/usr/bin/env bash
# 重錄第十一章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step11/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step11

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
./build/dev/test/bitexact_tests --gtest_filter='QuantVectors*' --gtest_brief=1 &&
python3 scripts/gen_quant_vectors.py --check test/vectors
} > $OUT/run_vectors.txt.tmp 2>&1
save run_vectors.txt 0 $?

{
python3 -c '
import sys; sys.path.insert(0, "scripts/golden"); import quant
print("SRDHM(a, 2^30)：", dict(zip([3, -3, 1, -1], quant.srdhm([3, -3, 1, -1], 2**30).tolist())))
print("RDBPOT(x, 1)：  ", dict(zip([5, -5, 3, -3], quant.rdbpot([5, -5, 3, -3], 1).tolist())))
print("MBQM(5, 2^30, -1) =", int(quant.mbqm(5, 2**30, -1)), "（5 × 0.25 = 1.25）")
print("QuantizeMultiplier(0.0123) =", quant.quantize_multiplier(0.0123))'
} > $OUT/golden_examples.txt.tmp 2>&1
save golden_examples.txt 0 $?

{
python3 -c 'print("Python：-7 // 2 =", -7 // 2, "  round(2.5) =", round(2.5), "  round(3.5) =", round(3.5))' &&
printf '#include <cmath>\n#include <cstdio>\nint main() { std::printf("C++：   -7 / 2 = %%d   std::round(2.5) = %%g   std::round(3.5) = %%g\\n", -7 / 2, std::round(2.5), std::round(3.5)); }\n' > /tmp/div.cpp &&
g++ -o /tmp/div /tmp/div.cpp && /tmp/div
} > $OUT/c_vs_python.txt.tmp 2>&1
save c_vs_python.txt 0 $?

{
bash docs/examples/step11/truncate.sh
} > $OUT/truncate.txt.tmp 2>&1
save truncate.txt 0 $?

{
./build/dev/test/bitexact_tests --gtest_filter='Srdhm*:Rdbpot*:Mbqm*:Requantize*:QuantizeMultiplier*:QuantParams*:Tensor*:QuantVectors*' --gtest_brief=1 &&
python3 tests/test_golden_quant.py 2>&1 | tail -3
} > $OUT/tests_step11.txt.tmp 2>&1
save tests_step11.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
