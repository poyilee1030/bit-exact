#!/usr/bin/env bash
# docs/examples/step11/truncate.sh — 把 RDBPOT 的捨入拿掉（只右移），看 10 萬組向量比對指出哪一筆先不同。
# 在 /tmp/step11/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行。
set -euo pipefail
rm -rf /tmp/step11/mut
mkdir -p /tmp/step11/mut
cp -r CMakeLists.txt include src test fw /tmp/step11/mut/
# 最後一行「加上捨入的那個 1」拿掉：x >> exponent 是向下取整（負數時往 -∞），不是四捨五入。
sed -i 's/    return (x >> exponent) + (remainder > threshold ? 1 : 0);/    return x >> exponent;  \/\/ 突變：沒有捨入/' \
    /tmp/step11/mut/src/npu/quant.cpp
if ! grep -q '突變：沒有捨入' /tmp/step11/mut/src/npu/quant.cpp; then
    echo "突變沒發生：src/npu/quant.cpp 的寫法變了，sed 的樣式要跟著改" >&2
    exit 2
fi
# 向量檔的路徑寫在測試的編譯參數裡：副本的 test/vectors，是 repo 裡那兩個檔案的複本。
# 突變後 remainder、threshold 沒人用了：關掉這一個警告（其他警告照樣是錯誤）。
cmake -S /tmp/step11/mut -B /tmp/step11/mut/build -G Ninja -DBITEXACT_RTL=OFF -DCMAKE_CXX_FLAGS=-Wno-unused-variable > /dev/null
cmake --build /tmp/step11/mut/build --target bitexact_tests > /dev/null
/tmp/step11/mut/build/test/bitexact_tests --gtest_filter='QuantVectors.Requantize*' 2>&1 |
    grep -E '第一個不同|MBQM|結果|共 [0-9]+ 筆' || true
