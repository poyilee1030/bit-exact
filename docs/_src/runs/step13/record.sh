#!/usr/bin/env bash
# 重錄第十三章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step13/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step13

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
./build/dev/bitexact npu-run models/tiny_cnn.bin models/test_inputs.bin --dump /tmp/step13.dump &&
python3 scripts/e2e_compare.py models/tiny_cnn.bin models/test_inputs.bin /tmp/step13.dump
} > $OUT/run_e2e.txt.tmp 2>&1
save run_e2e.txt 0 $?

{
python3 -c '
import sys; sys.path.insert(0, "scripts/golden"); import model
m = model.parse_model(open("models/tiny_cnn.bin", "rb").read())
outs = model.run_model(m, [[[[0]] * 8] * 8])
zp = m["input_zp"]
print(f"輸入        形狀 8×8×1   zp {zp:4d}")
for i, (L, (out, _)) in enumerate(zip(m["layers"], outs)):
    zp = L.get("out_zp", zp)
    shape = "×".join(str(d) for d in out.shape[1:])
    w = L.get("weights")
    n = "" if w is None else f"  權重 {w.size} 個"
    name = L["type"]
    print(f"第 {i} 層 {name:<17} 形狀 {shape:<7} zp {zp:4d}{n}")'
} > $OUT/layers.txt.tmp 2>&1
save layers.txt 0 $?

{
python3 -c '
import sys; sys.path.insert(0, "scripts/golden"); import layers, numpy as np
for v in ([1, 2, 1, 2], [-1, -2, -1, -2], [1, 1, 1, 2], [-120, -121, -121, -121]):
    q = np.array(v).reshape(1, 2, 2, 1)
    s, a = sum(v), layers.avg_pool(q, 2, 2, 2, 2, "valid")[0, 0, 0, 0]
    print(f"{str(v):<22} 和 {s:5d}  ÷ 4 = {s / 4:8.2f}  avg_pool → {a:5d}  截斷 → {int(s / 4):5d}")'
} > $OUT/avg_round.txt.tmp 2>&1
save avg_round.txt 0 $?

{
python3 scripts/export_model.py --check
} > $OUT/export.txt.tmp 2>&1
save export.txt 0 $?

{
python3 -c '
import struct
b = bytearray(open("models/tiny_cnn.bin", "rb").read())
open("/tmp/step13_trailing.bin", "wb").write(bytes(b) + b"\0")
b[36] += 1                       # 第 0 層的位元組數
open("/tmp/step13_size.bin", "wb").write(bytes(b))'
for f in trailing size; do ./build/dev/bitexact npu-run /tmp/step13_$f.bin models/test_inputs.bin; done
} > $OUT/bad_model.txt.tmp 2>&1
save bad_model.txt 2 $?

{
bash docs/examples/step13/avg_truncate.sh
} > $OUT/avg_truncate.txt.tmp 2>&1
save avg_truncate.txt 0 $?

{
./build/dev/test/bitexact_tests --gtest_filter='MaxPool*:AvgPool*:Pool*:Relu*:FullyConnected*:ModelFormat*:TestImages*' --gtest_brief=1 &&
python3 tests/test_golden_layers.py 2>&1 | tail -3 &&
python3 tests/test_golden_model.py 2>&1 | tail -3 &&
python3 tests/test_export_model.py 2>&1 | tail -3 &&
bash tests/test_npu_run.sh build/dev/bitexact | tail -1 &&
bash tests/test_e2e_cnn.sh build/dev/bitexact | tail -1
} > $OUT/tests_step13.txt.tmp 2>&1
save tests_step13.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
