// SPDX-License-Identifier: GPL-2.0-only
/*
 * linux/driver/npu_hw.c — 暫存器、共用的記憶體、中斷（Step 49）。
 *
 *   bitexact_npu_run_layer()          NPU                      核心的其他部分
 *   寫暫存器 ───── START ──────────▶  BUSY
 *   睡在 npu->done 上 ─────────────────────────────────────▶   去跑別的程式
 *                                     做完，拉中斷線 ──PLIC──▶  bitexact_npu_irq()：
 *   醒來，讀結果  ◀──────────────────────── complete() ───────  記下狀態、清掉
 *
 * 流程和韌體的驅動（fw/drivers/npu.c）相同；不同的是等的時候 CPU 可以去做別的事，而且等不到會放棄。
 */
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/platform_device.h>

#include "bitexact/npu/regs.h"
#include "npu_hw.h"

/*
 * 最慢的一層是 2^28 次比較（規格第 8 節的上限），只有一個通道時一個週期比一次：QEMU 裡一個週期 10 奈秒，
 * 要 2.7 秒，加上模型真的去算的時間（那段時間 CPU 停在寫 START 的那一行）。等得不夠久，正常的層會被當成壞掉。
 */
static unsigned int timeout_ms = 10000;
module_param(timeout_ms, uint, 0444);
MODULE_PARM_DESC(timeout_ms, "how long to wait for one layer, in milliseconds");

static u32 npu_read(struct bitexact_npu *npu, u32 offset)
{
	return readl(npu->regs + offset);
}

static void npu_write(struct bitexact_npu *npu, u32 offset, u32 value)
{
	writel(value, npu->regs + offset);
}

/*
 * 停下來，所有暫存器回到重置值：正在算的那一層不會再寫記憶體，中斷線也放開。
 * 寫給裝置的東西可能還在路上（匯流排可以先收下、晚點才送到）；讀它一次，讀到了就表示前面的寫也到了。
 * 回來之後，緩衝區才能還給別人。
 */
static void bitexact_npu_reset(void *data)
{
	npu_write(data, NPU_CTRL_OFFSET, NPU_CTRL_SOFT_RESET_MASK);
	npu_read(data, NPU_STATUS_OFFSET);
}

/* 中斷處理函式：不能睡、不能久，只做「讀狀態、清掉、叫醒」。讀結果是醒來的那一方的事。 */
static irqreturn_t bitexact_npu_irq(int irq, void *data)
{
	struct bitexact_npu *npu = data;
	u32 status = npu_read(npu, NPU_STATUS_OFFSET) & (NPU_STATUS_DONE_MASK | NPU_STATUS_ERROR_MASK);

	if (!status)
		return IRQ_NONE; /* 不是我的 */
	npu_write(npu, NPU_STATUS_OFFSET, status); /* 寫 1 清除：不清的話中斷線一直拉著，馬上又進來 */
	npu->status = status;
	npu->interrupts++;
	complete(&npu->done);
	return IRQ_HANDLED;
}

int bitexact_npu_hw_init(struct bitexact_npu *npu, struct platform_device *pdev)
{
	struct device *dev = npu->dev;
	int ret;

	init_completion(&npu->done);
	INIT_LIST_HEAD(&npu->queue);
	spin_lock_init(&npu->queue_lock);

	/* NPU 的位址暫存器只有 32 位元：告訴核心，配給它的記憶體要在 4 GiB 以下。 */
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;

	/* 開機前的程式可能留著一層沒做完，先停掉。拿掉驅動時也停一次：交還的是一顆閒著的 NPU。 */
	bitexact_npu_reset(npu);
	ret = devm_add_action_or_reset(dev, bitexact_npu_reset, npu);
	if (ret)
		return ret;

	npu->irq = platform_get_irq(pdev, 0);
	if (npu->irq < 0)
		return npu->irq;
	return devm_request_irq(dev, npu->irq, bitexact_npu_irq, 0, dev_name(dev), npu);
}

/* 配一塊 CPU 與 NPU 都看得到的記憶體。這個函式配的一定是全 0：要給程式用的話，不能留著別人的資料。 */
int bitexact_npu_buffer_alloc(struct bitexact_npu *npu, struct bitexact_npu_buffer *buf)
{
	/* NOWARN：程式可以一直開到記憶體不夠，那是它的事，不必每次都在核心的訊息裡印一大段。 */
	buf->cpu = dma_alloc_coherent(npu->dev, BITEXACT_NPU_BUF_SIZE, &buf->dma, GFP_KERNEL | __GFP_NOWARN);
	return buf->cpu ? 0 : -ENOMEM;
}

/* 還回去。NPU 不能還在用它：run_layer 回來之後，NPU 一定已經停了。 */
void bitexact_npu_buffer_free(struct bitexact_npu *npu, struct bitexact_npu_buffer *buf)
{
	dma_free_coherent(npu->dev, BITEXACT_NPU_BUF_SIZE, buf->cpu, buf->dma);
}

/* 排隊的一個人。放在他自己的堆疊上：離開隊伍之前，他不會回去。 */
struct turn {
	struct list_head node;
	struct completion mine; /* 輪到我了 */
};

/*
 * 離開隊伍，叫醒現在排在最前面的人。做完了、不想等了，都走這裡。
 * 離開的是中間的人時，最前面那一個早就在做了：多叫他一次沒有作用，不必分兩種情況。
 */
static void leave_queue(struct bitexact_npu *npu, struct turn *turn)
{
	struct turn *next;

	spin_lock(&npu->queue_lock);
	list_del(&turn->node);
	next = list_first_entry_or_null(&npu->queue, struct turn, node);
	if (next)
		complete(&next->mine);
	spin_unlock(&npu->queue_lock);
}

/* 排到隊伍後面，等到輪到我。回傳 0，或 -ERESTARTSYS（等的時候收到訊號，已經離開隊伍了）。 */
static int join_queue(struct bitexact_npu *npu, struct turn *turn)
{
	bool first;

	init_completion(&turn->mine);
	spin_lock(&npu->queue_lock);
	first = list_empty(&npu->queue);
	list_add_tail(&turn->node, &npu->queue);
	spin_unlock(&npu->queue_lock);

	if (first || !wait_for_completion_interruptible(&turn->mine))
		return 0;
	/* 訊號和「輪到你了」可能同時來：不能走掉就算了，要叫下一個，不然後面的人永遠等不到。 */
	leave_queue(npu, turn);
	return -ERESTARTSYS;
}

/* 排到最前面才能叫。 */
static int run_first(struct bitexact_npu *npu, const struct bitexact_npu_buffer *buf,
		     const struct bitexact_npu_job *job, struct bitexact_npu_result *result)
{
	u32 base = lower_32_bits(buf->dma);
	long left;

	/* 要在 START 之前：做完的中斷可能馬上就來。 */
	reinit_completion(&npu->done);

	/*
	 * NPU 只准碰這塊緩衝區（規格 7.5）。一層要讀多長、寫多長，由緩衝區裡的層紀錄決定，驅動不去解析它：
	 * 解析完到啟動之前，內容還可能被改掉；NPU 檢查的是它自己讀進來的那一份。
	 * 重設會把視窗打開，所以每次啟動前都要設。
	 */
	npu_write(npu, NPU_DMA_BASE_OFFSET, base);
	npu_write(npu, NPU_DMA_LIMIT_OFFSET, base + BITEXACT_NPU_BUF_SIZE - 1);
	npu_write(npu, NPU_LAYER_ADDR_OFFSET, base + job->layer);
	npu_write(npu, NPU_IN_ADDR_OFFSET, base + job->input);
	npu_write(npu, NPU_OUT_ADDR_OFFSET, base + job->output);
	npu_write(npu, NPU_IN_H_OFFSET, job->h);
	npu_write(npu, NPU_IN_W_OFFSET, job->w);
	npu_write(npu, NPU_IN_C_OFFSET, job->c);
	npu_write(npu, NPU_IN_ZP_OFFSET, job->zero_point & NPU_IN_ZP_VALUE_MASK);
	/* writel 保證：前面寫進緩衝區的東西，NPU 看到 START 的時候都已經看得到。 */
	npu_write(npu, NPU_CTRL_OFFSET, NPU_CTRL_IRQ_EN_MASK | NPU_CTRL_START_MASK);

	/* 一般的訊號不理：層已經開始了，等它做完。只有要殺掉這支程式的訊號會叫醒。 */
	left = wait_for_completion_killable_timeout(&npu->done, msecs_to_jiffies(max(timeout_ms, 1)));
	if (left <= 0) {
		if (left == 0)
			dev_err(npu->dev, "no answer after %u ms, status %#x: resetting\n", timeout_ms,
				npu_read(npu, NPU_STATUS_OFFSET));
		/* 這一層沒有人要了。先讓 NPU 停下來才能回去：回去之後，緩衝區隨時會還給別人。 */
		bitexact_npu_reset(npu);
		/* 別的 CPU 可能正在處理剛好這時才來的中斷：等它做完，才輪到下一層。 */
		synchronize_irq(npu->irq);
		return left ? -ERESTARTSYS : -ETIMEDOUT;
	}

	*result = (struct bitexact_npu_result){ .cycles = npu_read(npu, NPU_CYCLES_OFFSET) };
	if (npu->status & NPU_STATUS_ERROR_MASK) {
		result->error = npu_read(npu, NPU_ERR_CODE_OFFSET);
		return 0;
	}
	result->h = npu_read(npu, NPU_OUT_H_OFFSET);
	result->w = npu_read(npu, NPU_OUT_W_OFFSET);
	result->c = npu_read(npu, NPU_OUT_C_OFFSET);
	return 0;
}

/*
 * 做一層，睡到它做完。前面有人就排隊，先來先做。
 * 回傳 0（NPU 自己說的錯在 result->error）、-ETIMEDOUT，或 -ERESTARTSYS（排隊時收到訊號，或做到一半被殺掉）。
 * 不管怎麼回來，NPU 都已經停了，不會再碰 buf。
 */
int bitexact_npu_run_layer(struct bitexact_npu *npu, const struct bitexact_npu_buffer *buf,
			   const struct bitexact_npu_job *job, struct bitexact_npu_result *result)
{
	struct turn turn;
	int ret;

	ret = join_queue(npu, &turn);
	if (ret)
		return ret;
	ret = run_first(npu, buf, job, result);
	leave_queue(npu, &turn);
	return ret;
}
