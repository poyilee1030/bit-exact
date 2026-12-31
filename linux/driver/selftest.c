// SPDX-License-Identifier: GPL-2.0-only
/*
 * linux/driver/selftest.c — 載入時自己跑幾層，和標準答案比（Step 49）。
 *
 * 題目與答案在 /lib/firmware/bitexact/selftest.bin（格式 BXRL，寫在 test/tools/dump_random_layers.cpp 的開頭），
 * 由 scripts/cnn_layers.py 用 NumPy 算好。核心本來就有「替裝置讀一個檔案」的功能（request_firmware），借來用。
 */
#include <linux/device.h>
#include <linux/dma-mapping.h>
#include <linux/firmware.h>
#include <linux/unaligned.h>

#include "bitexact/npu/regs.h"
#include "npu_hw.h"

/* 一層的檔頭：12 個 32 位元整數，順序和檔案相同。 */
struct vector {
	u32 seed, in_h, in_w, in_c, in_zp, out_h, out_w, out_c, cycles, overflow, record_size, input_size;
};

#define MAGIC 0x4c525842 /* "BXRL" */
#define HEADER_SIZE 16

/* 從檔案拿 size 個位元組；不夠就回傳 NULL。 */
static const u8 *take(const struct firmware *fw, size_t *pos, size_t size)
{
	const u8 *p = fw->data + *pos;

	if (size > fw->size - *pos)
		return NULL;
	*pos += size;
	return p;
}

/* NPU 連續這麼多層都沒有回應，就不再試：每一層都要等到時限。 */
#define GIVE_UP_AFTER 3

/* 題目：檔案裡的一層。 */
struct question {
	struct vector v;
	const u8 *record, *input, *want;
	size_t size; /* 輸出幾個位元組 */
};

/* 從檔案拿下一題。回傳 0，或 -EINVAL（檔案壞了）。 */
static int next_question(const struct firmware *fw, size_t *pos, struct question *q)
{
	const u8 *head = take(fw, pos, sizeof(q->v));
	size_t i;

	if (!head)
		return -EINVAL;
	for (i = 0; i < sizeof(q->v) / 4; i++)
		((u32 *)&q->v)[i] = get_unaligned_le32(head + 4 * i);
	q->size = (size_t)q->v.out_h * q->v.out_w * q->v.out_c;
	q->record = take(fw, pos, q->v.record_size);
	q->input = take(fw, pos, q->v.input_size);
	q->want = take(fw, pos, q->size);
	return q->record && q->input && q->want ? 0 : -EINVAL;
}

/* 把層紀錄和輸入放進緩衝區，填好 job：三樣東西照順序排，每一樣從 64 的倍數開始。 */
static int load_question(const struct bitexact_npu_buffer *buf, const struct question *q,
			 struct bitexact_npu_job *job)
{
	const struct vector *v = &q->v;

	*job = (struct bitexact_npu_job){
		.layer = 0,
		.input = ALIGN(v->record_size, 64),
		.output = ALIGN(ALIGN(v->record_size, 64) + v->input_size, 64),
		.h = v->in_h, .w = v->in_w, .c = v->in_c, .zero_point = v->in_zp,
	};
	if (job->output + q->size > BITEXACT_NPU_BUF_SIZE)
		return -EFBIG;
	memcpy(buf->cpu + job->layer, q->record, v->record_size);
	memcpy(buf->cpu + job->input, q->input, v->input_size);
	return 0;
}

/* 跑檔案裡的下一層。回傳 1 = 對、0 = 不對（原因印出來了）、-ETIMEDOUT = NPU 沒有回應、其他負的 = 檔案壞了。 */
static int run_one(struct bitexact_npu *npu, const struct bitexact_npu_buffer *buf, const struct firmware *fw,
		   size_t *pos, unsigned int index)
{
	struct bitexact_npu_result r;
	struct bitexact_npu_job job;
	struct question q;
	const struct vector *v = &q.v;
	size_t i;
	u8 *output;
	int ret;

	ret = next_question(fw, pos, &q);
	if (!ret)
		ret = load_question(buf, &q, &job);
	if (ret)
		return ret;
	output = buf->cpu + job.output;
	memset(output, 0xa5, q.size); /* 上一層留下的答案不能算數 */

	ret = bitexact_npu_run_layer(npu, buf, &job, &r);
	if (ret) {
		dev_err(npu->dev, "selftest: layer %u: error %d\n", index, ret);
		return ret;
	}
	if (r.error != (v->overflow ? NPU_ERR_OVERFLOW : NPU_ERR_NONE)) {
		dev_err(npu->dev, "selftest: layer %u: NPU error code %u\n", index, r.error);
		return 0;
	}
	if (r.cycles != v->cycles) {
		dev_err(npu->dev, "selftest: layer %u: %u cycles, expected %u\n", index, r.cycles, v->cycles);
		return 0;
	}
	if (v->overflow)
		return 1; /* 溢位的層沒有答案可比 */
	if (r.h != v->out_h || r.w != v->out_w || r.c != v->out_c) {
		dev_err(npu->dev, "selftest: layer %u: shape %ux%ux%u, expected %ux%ux%u\n", index,
			r.h, r.w, r.c, v->out_h, v->out_w, v->out_c);
		return 0;
	}
	for (i = 0; i < q.size; i++) {
		if (output[i] != q.want[i]) {
			dev_err(npu->dev, "selftest: layer %u: output byte %zu is %d, expected %d\n", index,
				i, (s8)output[i], (s8)q.want[i]);
			return 0;
		}
	}
	return 1;
}

/* 把第一題的輸出放在 output（從緩衝區開頭算起，可以是負的），回傳對不對。前後各有一塊填滿 0xa5 的地方。 */
static bool window_holds(struct bitexact_npu *npu, const struct bitexact_npu_buffer *buf, const struct question *q,
			 s32 output, u32 want)
{
	const u8 *before = buf->cpu - BITEXACT_NPU_BUF_SIZE, *after = buf->cpu + BITEXACT_NPU_BUF_SIZE;
	struct bitexact_npu_result r;
	struct bitexact_npu_job job;
	size_t i, changed = 0;
	int ret;

	ret = load_question(buf, q, &job);
	if (!ret) {
		job.output = output;
		ret = bitexact_npu_run_layer(npu, buf, &job, &r);
	}
	if (ret) {
		dev_err(npu->dev, "selftest: DMA window: error %d\n", ret);
		return false;
	}
	for (i = 0; i < BITEXACT_NPU_BUF_SIZE; i++)
		changed += (before[i] != 0xa5) + (after[i] != 0xa5);
	if (r.error == want && !changed)
		return true;
	dev_err(npu->dev, "selftest: DMA window: output at offset %d: NPU error code %u, expected %u; %zu bytes outside changed\n",
		output, r.error, want, changed);
	return false;
}

/*
 * 故意把輸出放到緩衝區外面：NPU 要在啟動時就拒絕，外面一個位元組都不能變。
 * 真的緩衝區外面是別人的記憶體，不能拿來試。所以另外借三倍大的一塊，中間當緩衝區，前後填滿固定的值。
 */
static void check_window(struct bitexact_npu *npu, const struct firmware *fw)
{
	struct bitexact_npu_buffer buf;
	dma_addr_t area_dma;
	void *area;
	size_t pos = HEADER_SIZE;
	struct question q;
	u32 fits;
	s32 end;

	if (next_question(fw, &pos, &q))
		return; /* 檔案的第一題就壞了，前面已經說過 */
	area = dma_alloc_coherent(npu->dev, 3 * BITEXACT_NPU_BUF_SIZE, &area_dma, GFP_KERNEL);
	if (!area) {
		dev_err(npu->dev, "selftest: DMA window: no memory to try it\n");
		return;
	}
	memset(area, 0xa5, 3 * BITEXACT_NPU_BUF_SIZE);
	buf.cpu = area + BITEXACT_NPU_BUF_SIZE;
	buf.dma = area_dma + BITEXACT_NPU_BUF_SIZE;
	end = BITEXACT_NPU_BUF_SIZE - q.size;
	fits = q.v.overflow ? NPU_ERR_OVERFLOW : NPU_ERR_NONE;
	if (window_holds(npu, &buf, &q, end, fits) &&                                  /* 剛好貼齊尾端 */
	    window_holds(npu, &buf, &q, end + DIV_ROUND_UP(q.size, 2), NPU_ERR_ADDR) && /* 一半在外面 */
	    window_holds(npu, &buf, &q, end + 1, NPU_ERR_ADDR) &&                      /* 尾端多一個位元組 */
	    window_holds(npu, &buf, &q, -1, NPU_ERR_ADDR))                             /* 開頭前面一個位元組 */
		dev_info(npu->dev, "selftest: DMA window: one byte past either end is refused, nothing outside changed\n");
	dma_free_coherent(npu->dev, 3 * BITEXACT_NPU_BUF_SIZE, area, area_dma);
}

/* 照檔案的順序跑 layers 層，到底了就從頭再來。 */
void bitexact_npu_selftest(struct bitexact_npu *npu, unsigned int layers)
{
	unsigned int index, good = 0, silent = 0, before = npu->interrupts;
	struct bitexact_npu_buffer buf;
	const struct firmware *fw;
	size_t pos = HEADER_SIZE;
	int ret;

	ret = request_firmware_direct(&fw, "bitexact/selftest.bin", npu->dev);
	if (ret) {
		dev_err(npu->dev, "selftest: cannot read /lib/firmware/bitexact/selftest.bin: %d\n", ret);
		return;
	}
	/* 檔頭：魔術字、版本、層數、有沒有答案。 */
	if (fw->size <= HEADER_SIZE || get_unaligned_le32(fw->data) != MAGIC ||
	    get_unaligned_le32(fw->data + 4) != 1 || !get_unaligned_le32(fw->data + 12)) {
		dev_err(npu->dev, "selftest: selftest.bin is not a solved BXRL file\n");
		goto out;
	}
	if (bitexact_npu_buffer_alloc(npu, &buf)) {
		dev_err(npu->dev, "selftest: no memory for a buffer\n");
		goto out;
	}
	dev_info(npu->dev, "selftest: buffer of %u KiB, the NPU sees it at %pad\n", BITEXACT_NPU_BUF_SIZE / SZ_1K,
		 &buf.dma);
	for (index = 0; index < layers; index++) {
		if (pos == fw->size)
			pos = HEADER_SIZE;
		ret = run_one(npu, &buf, fw, &pos, index);
		silent = ret == -ETIMEDOUT ? silent + 1 : 0;
		if (silent == GIVE_UP_AFTER) {
			dev_err(npu->dev, "selftest: %u layers in a row without an answer, giving up\n", silent);
			break;
		}
		if (silent)
			continue;
		if (ret == -ERESTARTSYS) {
			dev_info(npu->dev, "selftest: interrupted at layer %u\n", index);
			goto free;
		}
		if (ret < 0) {
			dev_err(npu->dev, "selftest: layer %u: bad data in selftest.bin: %d\n", index, ret);
			break;
		}
		good += ret;
	}
	dev_info(npu->dev, "selftest: %u of %u layers correct, %u interrupts\n", good, layers,
		 npu->interrupts - before);
	if (silent < GIVE_UP_AFTER)
		check_window(npu, fw);
free:
	bitexact_npu_buffer_free(npu, &buf);
out:
	release_firmware(fw);
}
