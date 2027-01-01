#!/usr/bin/env bash
# tests/test_linux_cnn.sh — Step 52：一般的 Linux 程式用 NPU 跑完小 CNN，300 張影像的每一層都和 NumPy、功能模型逐位元相同。
#
# 用法：tests/test_linux_cnn.sh <libbitexact_npu.so>
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail
NEED_DEBUG=1 OUTER_LIMIT=180
source "$(dirname "${BASH_SOURCE[0]}")/linux_lib.sh"
LIB="${1:-}"
[[ -f "$LIB" ]] || cannot "用法：tests/test_linux_cnn.sh <libbitexact_npu.so>"

guest tool "$ROOT/linux/tests/module_tool.c"
APP="$("$ROOT/scripts/build_linux_apps.sh" "$WORK/apps")" || { [[ $? == 2 ]] && cannot "編不了 linux/apps（原因在上一行）"; exit 1; }
python3 "$ROOT/scripts/npu_fw_reference.py" --numpy --count 300 > "$WORK/want" || cannot "scripts/npu_fw_reference.py --numpy 失敗（要 NumPy：apt 的 python3-numpy）"
KO="$("$ROOT/scripts/build_driver.sh" "$WORK/normal")" || exit 1
DATA=(--file "/m=$ROOT/models/tiny_cnn.bin" --file "/i=$ROOT/models/test_inputs.bin")
GUEST=(--npu "$LIB" --module "$KO" "${DATA[@]}")
# 每層的檢查碼、300 個預測、答對幾張：和 NumPy 的逐行相同
same() { if diff <(grep -E '^(layer|pred|correct) ' "$WORK/out") "$WORK/want" > "$WORK/err"; then pass "…每層的檢查碼、預測、答對幾張，和 NumPy 逐行相同"; else fail "…每層的檢查碼、預測、答對幾張，和 NumPy 逐行相同"; fi; }

echo "--- 300 張"
expect "跑完 300 張，答對 287 張" 0 '^correct 287/300$' "${GUEST[@]}" "$APP" /m /i
same
has "NPU 週期合計 782700（100 張是 260900，和韌體跑的相同）" '^stats npu_cycles 782700$'
expect "--check：2100 層都和功能模型相同" 0 '^check 2100 layers same as the functional model$' "${GUEST[@]}" "$APP" --check /m /i
same
KO_DEBUG="$("$ROOT/scripts/build_driver.sh" --debug "$WORK/debug")" || exit 1
expect "會抓錯的核心：核心沒有抱怨，用完可以卸載，沒有漏掉記憶體" 0 '^leaks: none' --debug --timeout 150 --append kmemleak=on --npu "$LIB" \
    --file "/bitexact_npu.ko=$KO_DEBUG" --file "/app=$APP" "${DATA[@]}" "$WORK/tool" load exec=/app,--check,/m,/i unload dmaleft leaks
same

# 小 CNN 的層紀錄剛好都是 4 的倍數。另外做一個不是的：卷積只有 9 個權重，後面的 ReLU 在檔案裡就沒有對齊。
python3 - "$WORK/odd.bin" <<'PY'
import struct, sys
conv = struct.pack("<10i", 3, 3, 1, 1, 3, 3, 0, -128, 127, 5) + struct.pack("<f3i", 0.5, 1 << 30, -3, 100) + bytes([3, 250, 7, 1, 255, 9, 2, 4, 251])
open(sys.argv[1], "wb").write(b"BXNN" + struct.pack("<IIiiifi", 1, 2, 8, 8, 1, 0.5, -128) + struct.pack("<II", 1, len(conv)) + conv + struct.pack("<II", 5, 0))
PY
python3 "$ROOT/scripts/npu_fw_reference.py" --numpy --count 5 --model "$WORK/odd.bin" > "$WORK/want" || cannot "scripts/npu_fw_reference.py --numpy 失敗"
expect "層紀錄在檔案裡沒有對齊的模型，照樣對" 0 '^check 10 layers same' "${GUEST[@]}" --file "/odd=$WORK/odd.bin" "$APP" --check --count 5 /odd /i
same

echo "--- 出錯的時候"
expect "板子上沒有 NPU：說出是哪個檔案" 1 '^bxnpu_run：/dev/bitexact-npu: No such file or directory' --module "$KO" "${DATA[@]}" "$APP" /m /i
expect "沒有模型檔" 1 '^bxnpu_run：打不開 /nothing' "${GUEST[@]}" "$APP" /nothing /i
head -c 1000 "$ROOT/models/tiny_cnn.bin" > "$WORK/cut.bin"
expect "模型檔被截斷" 1 '^bxnpu_run：.*第 [0-9]+ 層' "${GUEST[@]}" --file "/cut=$WORK/cut.bin" "$APP" /cut /i
expect "模型檔與影像檔給反了" 1 '^bxnpu_run：.*魔術字' "${GUEST[@]}" "$APP" /i /m
expect "張數超過影像檔裡的" 1 '^bxnpu_run：影像只有 300 張' "${GUEST[@]}" "$APP" --count 301 /m /i
python3 -c 'import struct, sys; open(sys.argv[1], "wb").write(b"BXIN" + struct.pack("<IIiii", 1, 0, 8, 8, 1))' "$WORK/none.bin"
expect "影像檔裡一張都沒有：不能當成全對" 1 '^bxnpu_run：影像檔裡沒有影像' "${GUEST[@]}" --file "/none=$WORK/none.bin" "$APP" --check /m /none
expect "--count 不是整數 → 2" 1 '程式的結束碼 2' "${GUEST[@]}" "$APP" --count 3O0 /m /i
expect "用法錯誤 → 2，印用法" 1 '程式的結束碼 2' "${GUEST[@]}" "$APP" --what /m /i
has "用法" '^用法：bxnpu_run'

echo "--- 故意寫錯"
# wrong <說明> <檔案> <原本的字> <換成什麼> <--check 要說的話>
wrong() {
    rm -rf "$WORK/src"; mkdir "$WORK/src"; cp -r "$ROOT"/linux/{apps,lib,uapi} "$WORK/src"
    python3 -c 'import sys; f, a, b = sys.argv[1:]; s = open(f).read(); assert s.count(a) == 1, a; open(f, "w").write(s.replace(a, b))' "$WORK/src/$2" "$3" "$4"
    expect "$1" 1 "$5" "${GUEST[@]}" --file "/odd=$WORK/odd.bin" "$("$ROOT/scripts/build_linux_apps.sh" --src "$WORK/src" "$WORK/src/out")" --check "$MODEL" /i
}
MODEL=/m
wrong "第 2 層的 zero point 差 1：指得出哪一張、哪一層、哪個座標" apps/bxnpu_run.cpp 'p.in_zp.push_back(zp);' 'p.in_zp.push_back(p.in_zp.size() == 2 ? zp + 1 : zp);' \
    '^bxnpu_run：和功能模型不同：第 0 張、第 2 層（[a-z_0-9]+）的 \[[0-9], [0-9], [0-9]\]：NPU 是 -?[0-9]+，功能模型是 -?[0-9]+'
wrong "輸入與輸出沒有輪流" apps/bxnpu_run.cpp 'const uint32_t input = plan.area[k % 2]' 'const uint32_t input = plan.area[0]' '和功能模型不同：第 0 張、第 1 層'
wrong "函式庫把輸出的高與寬說反：形狀和模型不同" lib/npu_session.cpp 'static_cast<int>(r.out_h), static_cast<int>(r.out_w), static_cast<int>(r.out_c)' 'static_cast<int>(r.out_c), static_cast<int>(r.out_w), static_cast<int>(r.out_h)' \
    '^bxnpu_run：第 0 張、第 1 層（max_pool）：NPU 說的輸出形狀和模型不同'
MODEL=/odd
wrong "層紀錄照檔案裡的位置放，沒有對齊" apps/bxnpu_run.cpp 'to = align(to + size, 4);' 'to += static_cast<uint32_t>(size);' '^bxnpu_run：第 0 張、第 1 層（relu）：NPU 錯誤碼 5：超出緩衝區，或層紀錄沒有對齊'
finish
