#!/usr/bin/env bash
# tests/test_build_linux.sh — scripts/build_linux.sh 的行為測試（Step 47、48）。
#
# 不連網路、不編真的核心：用一個假的核心 repo（只有一個 Makefile），一秒跑完整個流程。真的那一份由回歸的 linux-build 建。
# 結束碼：0 = 全過、1 = 有情境沒過。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
PASSED=0; FAILED=0

# 假的核心：tinyconfig 寫兩行；olddefconfig 照真的那樣，同一項後面的算數，$DROP 指定的那一項默默拿掉；Image 是設定的副本。
# 打包「編模組要的東西」的腳本，真的那一支會看 CC 和 HOSTCC 相不相同；假的把看到的記下來。
FAKE="$WORK/fake-linux"
mkdir -p "$FAKE/scripts/package"
printf '#!/bin/sh\nmkdir -p "$1" && echo "$CC $HOSTCC" > "$1/Makefile"\n' > "$FAKE/scripts/package/install-extmod-build"
chmod +x "$FAKE/scripts/package/install-extmod-build"
cat > "$FAKE/Makefile" <<'M'
tinyconfig:
	printf '# CONFIG_MMU is not set\nCONFIG_TINY=y\n' > $(O)/.config
olddefconfig:
	awk '{k=$$0; sub(/^# /,"",k); sub(/[= ].*/,"",k); if (k ~ /^CONFIG_/ && k != ENVIRON["DROP"]) {if (!(k in v)) order[n++]=k; v[k]=$$0}} END {for (i=0;i<n;i++) print v[order[i]]}' $(O)/.config > $(O)/new
	mv $(O)/new $(O)/.config
Image:
	@if [ -n "$(BREAK)" ]; then echo "init/main.c:7:1: error: broken on purpose"; exit 1; fi
	mkdir -p $(O)/arch/riscv/boot
	(echo "$(ARCH) $(CROSS_COMPILE) $(KBUILD_BUILD_TIMESTAMP) [$(LOCALVERSION)]"; cat $(O)/.config) > $(O)/arch/riscv/boot/Image
modules: Image
srctree := $(CURDIR)
run-command:
	$(KBUILD_RUN_COMMAND)
M
git init -q "$FAKE"
G=(git -C "$FAKE" -c user.name=t -c user.email=t@example.invalid)
"${G[@]}" add -A; "${G[@]}" commit -qm fake
git -C "$FAKE" config uploadpack.allowAnySHA1InWant true

# 腳本只檢查這些工具在不在；假的核心用不到它們，沒裝 RISC-V 編譯器的機器也跑得起來。
mkdir "$WORK/tools"
for t in flex bison bc riscv64-linux-gnu-gcc; do printf '#!/bin/sh\n' > "$WORK/tools/$t"; done
chmod +x "$WORK"/tools/*
export PATH="$WORK/tools:$PATH"

copy() { # <名稱>：腳本要的部分複製一份來改
    mkdir -p "$WORK/$1/scripts" "$WORK/$1/linux"
    cp -r "$ROOT/linux/configs" "$WORK/$1/linux/"
    cp "$ROOT/scripts/build_linux.sh" "$WORK/$1/scripts/"
    echo "$WORK/$1"
}
check() { # <說明> <1 = 對> <不對時印的>
    if [[ "$2" == 1 ]]; then echo "PASS  $1"; PASSED=$((PASSED + 1)); else
        echo "FAIL  $1"; sed 's/^/    | /' <<<"$3"; FAILED=$((FAILED + 1)); fi
}
run() { # <說明> <結束碼> <輸出要有的字（! 開頭是不能有）> <指令…>
    local name="$1" want="$2" pat="$3" out rc=0 ok=1; shift 3
    out="$(env BUILD_LINUX_REPO="file://$FAKE" BUILD_LINUX_COMMIT="$(git -C "$FAKE" rev-parse HEAD)" "$@" 2>&1)" || rc=$?
    [[ "$rc" == "$want" ]] || ok=0
    if [[ "$pat" == !* ]]; then ! grep -qE -- "${pat:1}" <<<"$out" || ok=0; else grep -qE -- "$pat" <<<"$out" || ok=0; fi
    check "$name" "$ok" "結束碼 $rc，期待 $want；輸出：$out"
}

d="$(copy ok)"; B="$d/scripts/build_linux.sh"
run "從頭建到裝好" 0 "已安裝到" "$B" --work "$WORK/w" "$WORK/p"
ok=1; for f in Image config linux-dev/Makefile .linux-stamp; do [[ -s "$WORK/p/$f" ]] || ok=0; done
check "映像、設定、編模組要的東西、版本紀錄都裝了" "$ok" "$(ls -la "$WORK/p")"
ok=1; grep '^CONFIG_' "$ROOT/linux/configs/virt.config" | while read -r l; do grep -qxF "$l" "$WORK/p/config" || exit 1; done || ok=0
grep -qx 'CONFIG_TINY=y' "$WORK/p/config" && ! grep -q 'MMU is not set' "$WORK/p/config" || ok=0
check "virt.config 的每一項都在，蓋過 tinyconfig 的" "$ok" "$(cat "$WORK/p/config")"
check "交叉編譯、固定的時間、版本沒有尾巴" "$(head -1 "$WORK/p/Image" | grep -qx 'riscv riscv64-linux-gnu- 2026-12-30 \[\]' && echo 1 || echo 0)" "$(head -1 "$WORK/p/Image")"
check "打包時說兩個編譯器相同：不要把工具換成 riscv64 的" "$(grep -qx 'same same' "$WORK/p/linux-dev/Makefile" && echo 1 || echo 0)" "$(cat "$WORK/p/linux-dev/Makefile")"
run "同一版再跑一次 → 直接結束，不用連網路" 0 "核心已建好" env BUILD_LINUX_REPO=file:///nonexistent "$B" "$WORK/p"
run "--stamp 和裝好的紀錄相同" 0 "^$(cat "$WORK/p/.linux-stamp")$" "$B" --stamp

run "--debug：會抓錯的那一份，用同一份原始碼" 0 "已安裝到" env BUILD_LINUX_REPO=file:///nonexistent "$B" --debug --work "$WORK/w" "$WORK/pd"
ok=1; for l in CONFIG_KASAN=y CONFIG_SERIAL_8250=y '# CONFIG_SLUB_TINY is not set'; do grep -qxF "$l" "$WORK/pd/config" || ok=0; done
if grep -q KASAN "$WORK/p/config"; then ok=0; fi
check "…兩份設定都在裡面；平常的那一份沒有被動到" "$ok" "$(cat "$WORK/pd/config")"
run "…--debug --stamp 和它的紀錄相同，和平常的不同" 0 "^$(cat "$WORK/pd/.linux-stamp")$" "$B" --debug --stamp
check "…真的不同" "$(cmp -s "$WORK/p/.linux-stamp" "$WORK/pd/.linux-stamp" && echo 0 || echo 1)" "兩個相同"
run "「不要開」的設定又被打開 → 也算被拿掉" 1 '^  # CONFIG_SLUB_TINY is not set$' env DROP=CONFIG_SLUB_TINY "$B" --debug --work "$WORK/w" "$WORK/pd2"

echo "CONFIG_NEW=y" >> "$d/linux/configs/virt.config"
run "設定改了 → 重建，而且不用再連網路" 0 "已安裝到" env BUILD_LINUX_REPO=file:///nonexistent "$B" --work "$WORK/w" "$WORK/p"
check "…新的那一項在裡面" "$(grep -qx 'CONFIG_NEW=y' "$WORK/p/config" && echo 1 || echo 0)" "$(cat "$WORK/p/config")"
run "設定被默默拿掉 → 結束碼 1，說出是哪一項" 1 '^  CONFIG_SERIAL_8250_CONSOLE=y$' env DROP=CONFIG_SERIAL_8250_CONSOLE "$B" --work "$WORK/w" "$WORK/p2"
run "抓不到原始碼 → 結束碼 1" 1 "下載失敗" env BUILD_LINUX_REPO=file:///nonexistent "$B" "$WORK/p2"
run "編譯失敗 → 結束碼 1，印出錯誤那一行" 1 'init/main.c:7:1: error: broken' env BREAK=1 "$B" --work "$WORK/w" "$WORK/p2"
check "…沒有留下裝到一半的東西" "$([[ -e "$WORK/p2/.linux-stamp" ]] && echo 0 || echo 1)" "有 .linux-stamp"

mkdir "$WORK/bin"
for t in bash env realpath dirname sha256sum cut cat git make cc flex bison bc; do ln -s "$(type -P $t)" "$WORK/bin/$t"; done
run "缺交叉編譯器 → 結束碼 2，說出缺哪一個" 2 "缺少 riscv64-linux-gnu-gcc" env PATH="$WORK/bin" "$B" "$WORK/p3"
run "--check：工具都在 → 結束碼 0，但是不建" 0 "!已安裝" "$B" --check "$WORK/p3"
check "…真的沒有建" "$([[ -e "$WORK/p3" ]] && echo 0 || echo 1)" "p3 出現了"
run "--check：已建好就不需要那些工具" 0 "核心已建好" env PATH="$WORK/bin" "$B" --check "$WORK/p"
run "不認得的參數 → 結束碼 2" 2 "用法" "$B" --bogus

echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
