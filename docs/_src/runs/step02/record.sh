#!/usr/bin/env bash
# 重錄第二章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step02/record.sh
# 每一段指令和章裡的「貼上執行」塊逐字相同。
set -uo pipefail
OUT=docs/_src/runs/step02
mkdir -p /tmp/step02
rm -rf build/dev   # 章裡的起點：build/dev 還不存在（第一次 configure）

{
cmake -S . -B build/dev -G Ninja
cmake --build build/dev --target bitexact
./build/dev/bitexact --version
} > $OUT/build_exe.txt 2>&1

{
cmake --build build/dev --target bitexact_tests
ctest --test-dir build/dev
} > $OUT/ctest.txt 2>&1

{
mkdir -p /tmp/step02
g++ -std=c++20 -O2 -o /tmp/step02/ub_plain docs/examples/step02/ub_demo.cpp
/tmp/step02/ub_plain
} > $OUT/ub_plain.txt 2>&1

{
g++ -std=c++20 -O2 -fsanitize=undefined \
    -o /tmp/step02/ub_san docs/examples/step02/ub_demo.cpp
/tmp/step02/ub_san; echo "結束碼：$?"
} > $OUT/ub_san.txt 2>&1

{
printf '#!/usr/bin/env bash\r\nset -euo pipefail\r\necho hello\r\n' > /tmp/step02/crlf.sh
bash /tmp/step02/crlf.sh 2>&1 | cat -v
od -c /tmp/step02/crlf.sh | head -n 2
} > $OUT/crlf.txt 2>&1

# 先寫到暫存檔再搬：regress.sh 的 book 項目會讀 $OUT/regress.txt，直接重導向會先把它清空。
{
scripts/regress.sh; echo "結束碼：$?"
} > /tmp/step02/regress.txt 2>&1
mv /tmp/step02/regress.txt $OUT/regress.txt

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
