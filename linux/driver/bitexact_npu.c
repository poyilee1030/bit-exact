// SPDX-License-Identifier: GPL-2.0-only
/*
 * bit-exact 的 NPU 的 Linux 驅動（Phase 12）。這個檔案認識裝置：核心照裝置樹找到它，叫 probe。
 *
 *   裝置樹  npu@10010000 { compatible = "bitexact,npu"; reg = <…>; interrupts = <13>; }
 *              │ compatible 和下面的表對上
 *              ▼
 *   probe()    把暫存器對應到核心的虛擬位址 → 讀 ID，不對就退出 → 讀版本
 *
 * 用 devm_ 開頭的函式拿的東西，probe 失敗或裝置拿掉時由核心照相反的順序歸還，不用自己寫。
 */
#include <linux/io.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>

#include "bitexact/npu/regs.h"

struct bitexact_npu {
	struct device *dev;
	void __iomem *regs; /* 不是一般的指標：只能交給 readl、writel */
};

static int bitexact_npu_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct bitexact_npu *npu;
	u32 id, version, config;

	npu = devm_kzalloc(dev, sizeof(*npu), GFP_KERNEL);
	if (!npu)
		return -ENOMEM;
	npu->dev = dev;

	npu->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(npu->regs))
		return PTR_ERR(npu->regs);

	/* 裝置樹是人寫的，可能寫錯。ID 不對就什麼都不碰：那可能是別人的暫存器。 */
	id = readl(npu->regs + NPU_ID_OFFSET);
	if (id != NPU_ID_RESET)
		return dev_err_probe(dev, -ENODEV, "not a bit-exact NPU: ID is %#010x, expected %#010x\n",
				     id, NPU_ID_RESET);

	version = readl(npu->regs + NPU_VERSION_OFFSET);
	config = readl(npu->regs + NPU_CONFIG_OFFSET);
	dev_info(dev, "bit-exact NPU, version %u.%u, %u x %u MACs\n",
		 (version & NPU_VERSION_MAJOR_MASK) >> NPU_VERSION_MAJOR_SHIFT,
		 (version & NPU_VERSION_MINOR_MASK) >> NPU_VERSION_MINOR_SHIFT,
		 config & NPU_CONFIG_ARRAY_N_MASK, config & NPU_CONFIG_ARRAY_N_MASK);
	return 0;
}

static const struct of_device_id bitexact_npu_of_match[] = {
	{ .compatible = "bitexact,npu" },
	{ }
};
MODULE_DEVICE_TABLE(of, bitexact_npu_of_match);

static struct platform_driver bitexact_npu_driver = {
	.probe = bitexact_npu_probe,
	.driver = {
		.name = "bitexact-npu",
		.of_match_table = bitexact_npu_of_match,
	},
};
module_platform_driver(bitexact_npu_driver);

MODULE_DESCRIPTION("bit-exact toy NPU");
MODULE_LICENSE("GPL");
