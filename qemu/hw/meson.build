# SPDX-License-Identifier: GPL-2.0-or-later
# 這個目錄建置時放進 QEMU 的 hw/bitexact/（scripts/build_qemu.sh）。
system_ss.add(when: 'CONFIG_BITEXACT', if_true: files('bitexact_board.c', 'bitexact_npu.c', 'bitexact_tohost.c'))
