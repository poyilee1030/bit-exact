#!/usr/bin/env bash
# 第 47 章第 5 節：第一支程式的名字打錯，核心沒有東西可以跑。
cd "$(dirname "$0")/../../.." || exit 2
echo '$ scripts/run_linux.sh --append rdinit=/typo'
scripts/run_linux.sh --append rdinit=/typo 2>&1 | head -n 5 | cut -c 1-100
echo "結束碼 ${PIPESTATUS[0]}"
