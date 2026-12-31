#!/usr/bin/env bash
# tests/test_build_qemu.sh — scripts/build_qemu.sh 的行為測試。
#
# 不連網路、不編真的 QEMU：用一個假的 QEMU repo（只有 patch 會動到的兩個檔案，和一支假的 configure），
# 幾秒就跑完整個流程。真的那一份由回歸的 qemu-build 建。
#
# 結束碼：0 = 全過、1 = 有情境沒過。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
PASSED=0
FAILED=0

# --- 假的 QEMU：要改的檔案從入庫的 patch 倒推出來（把 patch 的上下文還原），所以 patch 一定套得上 ---------
FAKE="$WORK/fake-qemu"
mkdir -p "$FAKE/hw" "$FAKE/pc-bios"
python3 - "$FAKE" "$ROOT"/qemu/patches/*.patch <<'PY'
import re, sys
from pathlib import Path
out = Path(sys.argv[1])
for patch in sys.argv[2:]:
    for part in re.split(r"^diff --git .*\n", Path(patch).read_text(encoding="utf-8"), flags=re.M)[1:]:
        name = re.search(r"^--- a/(.*)$", part, re.M).group(1)
        lines = []
        for hunk in re.split(r"^(?=@@ )", part, flags=re.M)[1:]:
            start = int(re.match(r"@@ -(\d+)", hunk).group(1))
            lines += [f"/* {n} */" for n in range(len(lines) + 1, start)]  # patch 沒說的行，隨便填，行號對就好
            lines += [l[1:] for l in hunk.splitlines()[1:] if l.startswith((" ", "-"))]
        (out / name).parent.mkdir(parents=True, exist_ok=True)
        (out / name).write_text("\n".join(lines) + "\n")
PY
touch "$FAKE"/pc-bios/opensbi-riscv{32,64}-generic-fw_dynamic.bin
# 假的 configure：寫一份 build.ninja，兩個「執行檔」是 /bin/echo 的副本（install -s 要真的 ELF）。
cat > "$FAKE/configure" <<'SH'
#!/bin/sh
echo "$@" > configure.args
cat > build.ninja <<'N'
rule cp
  command = echo built $out >> built.txt && cp /bin/echo $out
build qemu-system-riscv32: cp
build qemu-system-riscv64: cp
N
SH
chmod +x "$FAKE/configure"
G=(git -C "$FAKE" -c user.name=t -c user.email=t@example.invalid)
git init -q "$FAKE"; "${G[@]}" add -A; "${G[@]}" commit -qm fake
git -C "$FAKE" config uploadpack.allowAnySHA1InWant true

# 建置腳本會檢查 glib 與 libfdt 有沒有裝。假的 QEMU 用不到它們，所以這裡也用假的檢查工具：
# 只裝了模擬器那些套件的機器（CI 的另一個 job）一樣跑得起來。NO_GLIB=1、NO_FDT=1 時假裝沒裝。
mkdir "$WORK/tools"
printf '#!/bin/sh\n[ -z "$NO_GLIB" ]\n' > "$WORK/tools/pkg-config"
printf '#!/bin/sh\n[ -z "$NO_FDT" ]\n' > "$WORK/tools/cc"
chmod +x "$WORK"/tools/*
export PATH="$WORK/tools:$PATH"

# copy <名稱>：這個 repo 裡建置腳本要的部分，複製一份來改。
copy() {
    mkdir -p "$WORK/$1/scripts"
    cp -r "$ROOT/qemu" "$WORK/$1/"
    mkdir -p "$WORK/$1/include/bitexact/npu"
    cp "$ROOT/include/bitexact/npu/c_api.h" "$WORK/$1/include/bitexact/npu/"
    cp "$ROOT/scripts/build_qemu.sh" "$WORK/$1/scripts/"
    echo "$WORK/$1"
}

# run <名稱> <預期結束碼> <輸出要有的字（! 開頭是不能有）> <指令...>
run() {
    local name="$1" want="$2" pat="$3" out rc=0 ok=1
    shift 3
    out="$(env BUILD_QEMU_REPO="file://$FAKE" BUILD_QEMU_COMMIT="$(git -C "$FAKE" rev-parse HEAD)" "$@" 2>&1)" || rc=$?
    [[ "$rc" == "$want" ]] || ok=0
    if [[ "$pat" == !* ]]; then ! grep -qE -- "${pat:1}" <<<"$out" || ok=0; else grep -qE -- "$pat" <<<"$out" || ok=0; fi
    check "$name" "$ok" "結束碼 $rc，期待 $want；輸出：$out"
}
check() {
    if [[ "$2" == 1 ]]; then echo "PASS  $1"; PASSED=$((PASSED + 1)); else
        echo "FAIL  $1"; sed 's/^/    | /' <<<"$3"; FAILED=$((FAILED + 1)); fi
}

d="$(copy ok)"
B="$d/scripts/build_qemu.sh"
run "從頭建到裝好" 0 "已安裝到" "$B" --work "$WORK/w" "$WORK/p"
ok=1; for f in bin/qemu-system-riscv{32,64} share/qemu/opensbi-riscv{32,64}-generic-fw_dynamic.bin .qemu-stamp; do
    [[ -e "$WORK/p/$f" ]] || ok=0; done
check "兩個執行檔、兩份 OpenSBI、版本紀錄都裝了" "$ok" "$(find "$WORK/p")"
ok=0; if diff -r -x c_api.h "$d/qemu/hw" "$WORK/w/src/hw/bitexact" >/dev/null && cmp "$d/include/bitexact/npu/c_api.h" "$WORK/w/src/hw/bitexact/c_api.h" && grep -q "subdir('bitexact')" "$WORK/w/src/hw/meson.build"; then ok=1; fi
check "自己的檔案放進去了，patch 套上了" "$ok" "$(ls -R "$WORK/w/src/hw")"

run "同一版再跑一次 → 直接結束" 0 "qemu 已建好" env BUILD_QEMU_REPO=file:///nonexistent "$B" "$WORK/p"
run "--stamp 和裝好的紀錄相同" 0 "^$(cat "$WORK/p/.qemu-stamp")$" "$B" --stamp

echo "/* 改了 */" >> "$d/qemu/hw/bitexact_tohost.c"
touch "$d/qemu/hw/new.c"
run "qemu/ 改了 → 重建，而且不用再連網路" 0 "已安裝到" env BUILD_QEMU_REPO=file:///nonexistent "$B" --work "$WORK/w" "$WORK/p"
echo "/* 介面改了 */" >> "$d/include/bitexact/npu/c_api.h"
run "NPU 模型的 C 介面改了 → 重建" 0 "已安裝到" "$B" --work "$WORK/w" "$WORK/p"
rm "$d/qemu/hw/new.c"
run "刪掉的檔案也要刪掉" 0 "已安裝到" "$B" --work "$WORK/w" "$WORK/p"
check "…工作目錄裡沒有留著" "$([[ -e "$WORK/w/src/hw/bitexact/new.c" ]] && echo 0 || echo 1)" "new.c 還在"
touch "$d/qemu/README.md"
run "只改說明文件 → 不重建" 0 "qemu 已建好" "$B" "$WORK/p"

sed -i 's/--disable-docs/--disable-docs --enable-new/' "$B"
run "設定的選項改了" 0 "已安裝到" "$B" --work "$WORK/w" "$WORK/p"
check "…留著的工作目錄要重新設定，不能沿用舊的" "$(grep -q -- --enable-new "$WORK/w/build/configure.args" && echo 1 || echo 0)" "$(cat "$WORK/w/build/configure.args")"

d="$(copy badpatch)"
sed -i 's/^ .*audio.*/ no such line/' "$d"/qemu/patches/0001-*.patch
run "patch 套不上 → 結束碼 1，說出哪一個" 1 "套不上 qemu/patches/0001-hw-bitexact.patch" "$d/scripts/build_qemu.sh" "$WORK/p2"
check "…沒有留下裝到一半的東西" "$([[ -e "$WORK/p2/.qemu-stamp" ]] && echo 0 || echo 1)" "有 .qemu-stamp"

# 只有基本工具、沒有 ninja 的 PATH
mkdir "$WORK/bin"
for t in bash env realpath dirname find sort xargs sha256sum cut cat git cc pkg-config python3 sed; do ln -s "$(type -P $t)" "$WORK/bin/$t"; done
run "缺工具 → 結束碼 2，說出缺哪一個" 2 "缺少 ninja" env PATH="$WORK/bin" "$B" "$WORK/p3"
run "沒裝 glib → 結束碼 2" 2 "libglib2.0-dev" env NO_GLIB=1 "$B" "$WORK/p3"
run "沒裝 libfdt → 結束碼 2" 2 "libfdt-dev" env NO_FDT=1 "$B" "$WORK/p3"
run "--check：缺套件 → 結束碼 2" 2 "libfdt-dev" env NO_FDT=1 "$B" --check "$WORK/p3"
run "--check：都在 → 結束碼 0，但是不建" 0 "!已安裝" "$B" --check "$WORK/p3"
check "…真的沒有建" "$([[ -e "$WORK/p3" ]] && echo 0 || echo 1)" "p3 出現了"
run "建一份放著" 0 "已安裝到" "$B" --work "$WORK/w" "$WORK/p4"
run "--check：已建好就不需要那些套件" 0 "qemu 已建好" env NO_GLIB=1 "$B" --check "$WORK/p4"
run "不認得的參數 → 結束碼 2" 2 "用法" "$B" --bogus

echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
