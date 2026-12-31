// SPDX-License-Identifier: GPL-2.0-only
/*
 * linux/driver/selftest.c — 載入時自己跑幾層，和標準答案比（Step 49）。
 *
 * 題目與答案在 /lib/firmware/bitexact/selftest.bin（格式 BXRL，寫在 test/tools/dump_random_layers.cpp 的開頭），
 * 由 scripts/cnn_layers.py 用 NumPy 算好。核心本來就有「替裝置讀一個檔案」的功能（request_firmware），借來用。
 */
#include <linux/device.h>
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

/* 跑檔案裡的下一層。回傳 1 = 對、0 = 不對（原因印出來了）、-ETIMEDOUT = NPU 沒有回應、其他負的 = 檔案壞了。 */
static int run_one(struct bitexact_npu *npu, const struct firmware *fw, size_t *pos, unsigned int index)
{
	const u8 *head, *record, *input, *want;
	struct bitexact_npu_result r;
	struct bitexact_npu_job job;
	struct vector v;
	size_t size, i;
	u8 *output;
	int ret;

	head = take(fw, pos, sizeof(v));
	if (!head)
		return -EINVAL;
	for (i = 0; i < sizeof(v) / 4; i++)
		((u32 *)&v)[i] = get_unaligned_le32(head + 4 * i);
	size = (size_t)v.out_h * v.out_w * v.out_c;
	record = take(fw, pos, v.record_size);
	input = take(fw, pos, v.input_size);
	want = take(fw, pos, size);
	if (!record || !input || !want)
		return -EINVAL;

	job = (struct bitexact_npu_job){
		.layer = 0,
		.input = ALIGN(v.record_size, 64),
		.output = ALIGN(ALIGN(v.record_size, 64) + v.input_size, 64),
		.h = v.in_h, .w = v.in_w, .c = v.in_c, .zero_point = v.in_zp,
	};
	if (job.output + size > BITEXACT_NPU_BUF_SIZE)
		return -EFBIG;
	output = npu->buf + job.output;
	memcpy(npu->buf + job.layer, record, v.record_size);
	memcpy(npu->buf + job.input, input, v.input_size);
	memset(output, 0xa5, size); /* 上一層留下的答案不能算數 */

	ret = bitexact_npu_run(npu, &job, &r);
	if (ret) {
		dev_err(npu->dev, "selftest: layer %u: error %d\n", index, ret);
		return ret;
	}
	if (r.error != (v.overflow ? NPU_ERR_OVERFLOW : NPU_ERR_NONE)) {
		dev_err(npu->dev, "selftest: layer %u: NPU error code %u\n", index, r.error);
		return 0;
	}
	if (r.cycles != v.cycles) {
		dev_err(npu->dev, "selftest: layer %u: %u cycles, expected %u\n", index, r.cycles, v.cycles);
		return 0;
	}
	if (v.overflow)
		return 1; /* 溢位的層沒有答案可比 */
	if (r.h != v.out_h || r.w != v.out_w || r.c != v.out_c) {
		dev_err(npu->dev, "selftest: layer %u: shape %ux%ux%u, expected %ux%ux%u\n", index,
			r.h, r.w, r.c, v.out_h, v.out_w, v.out_c);
		return 0;
	}
	for (i = 0; i < size; i++) {
		if (output[i] != want[i]) {
			dev_err(npu->dev, "selftest: layer %u: output byte %zu is %d, expected %d\n", index,
				i, (s8)output[i], (s8)want[i]);
			return 0;
		}
	}
	return 1;
}

/* 照檔案的順序跑 layers 層，到底了就從頭再來。 */
void bitexact_npu_selftest(struct bitexact_npu *npu, unsigned int layers)
{
	unsigned int index, good = 0, silent = 0, before = npu->interrupts;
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
	for (index = 0; index < layers; index++) {
		if (pos == fw->size)
			pos = HEADER_SIZE;
		ret = run_one(npu, fw, &pos, index);
		silent = ret == -ETIMEDOUT ? silent + 1 : 0;
		if (silent == GIVE_UP_AFTER) {
			dev_err(npu->dev, "selftest: %u layers in a row without an answer, giving up\n", silent);
			break;
		}
		if (silent)
			continue;
		if (ret < 0) {
			dev_err(npu->dev, "selftest: layer %u: bad data in selftest.bin: %d\n", index, ret);
			break;
		}
		good += ret;
	}
	dev_info(npu->dev, "selftest: %u of %u layers correct, %u interrupts\n", good, layers,
		 npu->interrupts - before);
out:
	release_firmware(fw);
}
