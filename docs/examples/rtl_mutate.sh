# docs/examples/rtl_mutate.sh — 各章的 RTL 突變示範共用的函式（Step 22 起），用 source 載入，不單獨執行。
#
#   mut_setup stepNN                  在 /tmp/stepNN/mut 複製一份原始碼並設定好建置（Release，跑得快）；repo 本身不動
#   mutate 說明 檔案 原文 改成 測試篩選 [grep 樣式]
#       從 repo 重新複製那個檔案、把「原文」（要剛好出現一次）換掉，建置、跑測試，印出符合樣式的行。
#       沒有任何一行符合（突變沒被抓到、測試跑不起來）就停下來：示範的輸出一定是真的有抓到。
mut_setup() {
    M="/tmp/$1/mut"
    rm -rf "$M"
    mkdir -p "$M"
    cp -r CMakeLists.txt include src test fw models rtl "$M"
    cmake -S "$M" -B "$M/build" -G Ninja -DCMAKE_BUILD_TYPE=Release > /dev/null
}

mutate() {
    local what="$1" file="$2" old="$3" new="$4" filter="$5" show="${6:-^週期|^第一個不同}"
    echo "== $what"
    python3 - "$file" "$M/$file" "$old" "$new" <<'PY'
import sys
src, dst, old, new = sys.argv[1:]
s = open(src, encoding="utf-8").read()
if s.count(old) != 1:
    sys.exit(f"突變沒發生：{src} 裡「{old}」出現 {s.count(old)} 次（要剛好 1 次）")
open(dst, "w", encoding="utf-8").write(s.replace(old, new))
PY
    cmake --build "$M/build" --target bitexact_rtl_tests > /dev/null
    { "$M/build/test/rtl/bitexact_rtl_tests" --gtest_filter="$filter" 2>&1 || true; } | grep -E "$show"
    cp "$file" "$M/$file"  # 改回來，下一個突變從乾淨的開始
}
