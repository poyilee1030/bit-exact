#!/usr/bin/env bash
# 重錄第十四章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step14/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step14

save() {
    local name="$1" want="$2" got="$3"
    if [[ "$got" != "$want" ]]; then
        echo "錄 $name 失敗：結束碼 $got，預期 $want（輸出留在 $OUT/$name.tmp）" >&2
        exit 1
    fi
    mv "$OUT/$name.tmp" "$OUT/$name"
}

{
python3 scripts/gen_regs.py spec/npu_regs.toml include/bitexact/npu/regs.h --check &&
sed -n '/^\/\/ STATUS/,/^$/p' include/bitexact/npu/regs.h
} > $OUT/run_gen.txt.tmp 2>&1
save run_gen.txt 0 $?

{
mkdir -p build/step14
sed 's/name = "ERROR", lsb = 2/name = "ERROR", lsb = 1/' spec/npu_regs.toml > build/step14/bad.toml
python3 scripts/gen_regs.py build/step14/bad.toml build/step14/bad.h
} > $OUT/bad_spec.txt.tmp 2>&1
save bad_spec.txt 1 $?

{
python3 -c '
import math
def G(N, P, K, M):
    tk, tm = math.ceil(K / N), math.ceil(M / N)
    return tm * (tk * (3 * N + P - 2) + P)
print("例子 A  N=2 P=3 K=2 M=2：", G(2, 3, 2, 2))
print("例子 B  N=2 P=2 K=3 M=3：", G(2, 2, 3, 3))
print("第 0 層 conv 3×3：      ", G(8, 64, 9, 8))
print("第 2 層 depthwise × 8： ", 8 * G(8, 16, 9, 1))
print("第 6 層 全連接：        ", G(8, 1, 64, 10))'
} > $OUT/formula.txt.tmp 2>&1
save formula.txt 0 $?

{
cmake -S . -B build/dev -G Ninja > /dev/null &&
cmake --build build/dev > /dev/null &&
./build/dev/test/bitexact_tests --gtest_filter='NpuRegs*' --gtest_brief=1 &&
python3 tests/test_gen_regs.py 2>&1 | tail -3
} > $OUT/tests_step14.txt.tmp 2>&1
save tests_step14.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
