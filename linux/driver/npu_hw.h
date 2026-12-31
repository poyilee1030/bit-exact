/* SPDX-License-Identifier: GPL-2.0-only */
/* linux/driver/npu_hw.h — NPU 的一個裝置，與「叫它做一層」（Step 49）。只有 npu_hw.c 碰暫存器。 */
#ifndef BITEXACT_NPU_HW_H
#define BITEXACT_NPU_HW_H

#include <linux/completion.h>
#include <linux/list.h>
#include <linux/miscdevice.h>
#include <linux/spinlock.h>
#include <linux/sizes.h>
#include <linux/types.h>

#include "bitexact_npu.h" /* linux/uapi/：和一般程式的約定 */

struct platform_device;

/* 給 NPU 用的一塊記憶體有多大。層紀錄、輸入、輸出都放在裡面。 */
#define BITEXACT_NPU_BUF_SIZE SZ_256K

struct bitexact_npu {
	struct device *dev;
	void __iomem *regs; /* 不是一般的指標：只能交給 readl、writel */
	int irq;
	u32 version, config;    /* 載入時讀出來的 VERSION、CONFIG */
	struct miscdevice misc; /* /dev/bitexact-npu */

	/* 排隊的人，先來的在前面。排在最前面的那一個，才能碰暫存器與下面的 done。 */
	struct list_head queue;
	spinlock_t queue_lock; /* 保護這條隊伍本身：只拿一下子，拿著的時候不睡 */

	/* 中斷處理函式寫，等的那一方讀；done 保證先寫完才讀。 */
	struct completion done;
	u32 status;
	unsigned int interrupts; /* 處理過幾次中斷 */
};

/* 同一塊記憶體，兩個位址：核心用 cpu，NPU 用 dma。 */
struct bitexact_npu_buffer {
	void *cpu;
	dma_addr_t dma;
};

/* 一層。三個位置都是「從緩衝區開頭算起第幾個位元組」，不是位址。 */
struct bitexact_npu_job {
	u32 layer, input, output;
	u32 h, w, c;
	s32 zero_point;
};

struct bitexact_npu_result {
	u32 error; /* NPU 自己說的錯誤碼（規格 7.3），0 是沒有錯 */
	u32 h, w, c;
	u32 cycles;
};

int bitexact_npu_hw_init(struct bitexact_npu *npu, struct platform_device *pdev);
int bitexact_npu_buffer_alloc(struct bitexact_npu *npu, struct bitexact_npu_buffer *buf);
void bitexact_npu_buffer_free(struct bitexact_npu *npu, struct bitexact_npu_buffer *buf);
int bitexact_npu_run_layer(struct bitexact_npu *npu, const struct bitexact_npu_buffer *buf,
			   const struct bitexact_npu_job *job, struct bitexact_npu_result *result);

int bitexact_npu_chardev_init(struct bitexact_npu *npu);

void bitexact_npu_selftest(struct bitexact_npu *npu, unsigned int layers);

#endif
