#!/usr/bin/env bash
# tests/test_line_endings.sh — repo 裡入庫的文字檔都不能有 CR（Windows 的 CRLF 換行）。
#
# 用法：tests/test_line_endings.sh [REPO_DIR]    （預設：這支腳本所在的 repo）
# 只看 git 追蹤的檔案；.gitattributes 標成 binary 的檔案（-text）跳過。
# 結束碼：0 = 沒有 CR、1 = 有檔案含 CR（列出檔名）、2 = 不是 git repo。
set -euo pipefail

REPO="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
if ! git -C "$REPO" rev-parse --git-dir >/dev/null 2>&1; then
    echo "不是 git repo：$REPO" >&2
    exit 2
fi

bad=()
# -z 與 read -d '' 讓含空白的檔名也正確。
while IFS= read -r -d '' f; do
    # git check-attr：text 屬性被設成 unset（-text 或 binary）的不檢查。
    # -z 輸出「路徑\0屬性\0值\0」：檔名裡有 ": " 也不會切錯欄位。
    attr="$(git -C "$REPO" check-attr -z text -- "$f" | tr '\0' '\n' | sed -n 3p)"
    [[ "$attr" == "unset" ]] && continue
    [[ -f "$REPO/$f" ]] || continue
    # grep -I 把二進位檔當成不符合；$'\r' 是 CR 字元。
    if grep -Iq $'\r' "$REPO/$f"; then bad+=("$f"); fi
done < <(git -C "$REPO" ls-files -z)

if [[ ${#bad[@]} -ne 0 ]]; then
    echo "以下檔案含 CR（CRLF 換行），請轉成 LF（git add --renormalize .）："
    printf '  %s\n' "${bad[@]}"
    exit 1
fi
echo "PASS  沒有檔案含 CR（$(git -C "$REPO" ls-files | wc -l) 個入庫檔案）"
exit 0
