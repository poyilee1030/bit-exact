/* SPDX-License-Identifier: (GPL-2.0-only WITH Linux-syscall-note) OR MIT */
/*
 * linux/uapi/bitexact_npu.h — 一般程式與驅動共用的標頭：/dev/bitexact-npu 的 ioctl（Step 51）。
 * 每一個欄位的意思、每一種錯誤：docs/npu-uapi.md。
 *
 * 公布之後就不能改：排列、大小、號碼都是約定。要加東西，用 flags、reserved，或另外加一個 ioctl。
 */
#ifndef BITEXACT_NPU_UAPI_H
#define BITEXACT_NPU_UAPI_H

#include <linux/ioctl.h>
#include <linux/types.h>

/* 這份約定的版本。只會往上加，舊的程式永遠能用。 */
#define BITEXACT_NPU_UAPI_VERSION 1

struct bitexact_npu_info {
	__u32 uapi_version;
	__u32 npu_version; /* 硬體規格的版本：主版本在 15:8，次版本在 7:0 */
	__u32 array_n;     /* MAC 陣列是 N×N */
	__u32 buffer_size; /* 開檔時配到的緩衝區有幾個位元組，mmap 最多就這麼長 */
	__u32 reserved[4]; /* 現在都是 0 */
};

struct bitexact_npu_run {
	/* 程式填：三個位置都是「從緩衝區開頭算起第幾個位元組」 */
	__u32 layer;
	__u32 input;
	__u32 output;
	__u32 in_h;
	__u32 in_w;
	__u32 in_c;
	__s32 in_zero_point;
	__u32 flags; /* 要是 0 */

	/* 驅動填 */
	__u32 error; /* NPU 自己說的錯誤碼（docs/npu-spec.md 7.3），0 是沒有錯 */
	__u32 out_h;
	__u32 out_w;
	__u32 out_c;
	__u32 cycles;

	__u32 reserved[3]; /* 要是 0 */
};

#define BITEXACT_NPU_IOC_MAGIC 0xBE
#define BITEXACT_NPU_IOC_INFO _IOR(BITEXACT_NPU_IOC_MAGIC, 0, struct bitexact_npu_info)
#define BITEXACT_NPU_IOC_RUN _IOWR(BITEXACT_NPU_IOC_MAGIC, 1, struct bitexact_npu_run)

#endif
