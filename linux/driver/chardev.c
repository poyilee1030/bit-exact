// SPDX-License-Identifier: GPL-2.0-only
/*
 * linux/driver/chardev.c — /dev/bitexact-npu：一般程式怎麼用到 NPU（Step 51）。
 *
 * 約定寫在 docs/npu-uapi.md，結構在 linux/uapi/bitexact_npu.h。呼叫的人不能信：任何程式都可能傳來任何數字。
 *   open     配一塊它自己的緩衝區
 *   mmap     同一塊記憶體，對應到它的位址空間：直接讀寫，不用複製
 *   ioctl    查資訊、做一層
 *   release  檔案關了、對應也都拿掉了，核心才會叫它：這時候才還
 */
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "bitexact/npu/regs.h"
#include "npu_hw.h"

/* 開一次檔案，就有一份。 */
struct client {
	struct bitexact_npu *npu;
	struct bitexact_npu_buffer buf;
};

static int npu_open(struct inode *inode, struct file *file)
{
	/* misc 裝置在 open 之前，把 private_data 設成當初登記的那個 miscdevice。 */
	struct bitexact_npu *npu = container_of(file->private_data, struct bitexact_npu, misc);
	struct client *client;
	int ret;

	client = kzalloc(sizeof(*client), GFP_KERNEL);
	if (!client)
		return -ENOMEM;
	client->npu = npu;
	ret = bitexact_npu_buffer_alloc(npu, &client->buf);
	if (ret) {
		kfree(client);
		return ret;
	}
	file->private_data = client;
	return 0;
}

static int npu_release(struct inode *inode, struct file *file)
{
	struct client *client = file->private_data;

	bitexact_npu_buffer_free(client->npu, &client->buf);
	kfree(client);
	return 0;
}

static int npu_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct client *client = file->private_data;

	if (vma->vm_pgoff || vma->vm_end - vma->vm_start > BITEXACT_NPU_BUF_SIZE)
		return -EINVAL;
	/*
	 * 私有的對應，寫下去的那一刻會變成程式自己的一份：它以為放好了，NPU 卻看不到。
	 * 看 MAYSHARE 不看 SHARED：用唯讀開檔時，核心會先拿掉 SHARED，那也是正當的對應。
	 */
	if (!(vma->vm_flags & VM_MAYSHARE))
		return -EINVAL;
	return dma_mmap_coherent(client->npu->dev, vma, client->buf.cpu, client->buf.dma, BITEXACT_NPU_BUF_SIZE);
}

static long npu_ioctl_info(struct client *client, struct bitexact_npu_info __user *arg)
{
	struct bitexact_npu_info info = {
		.uapi_version = BITEXACT_NPU_UAPI_VERSION,
		.npu_version = client->npu->version,
		.array_n = client->npu->config & NPU_CONFIG_ARRAY_N_MASK,
		.buffer_size = BITEXACT_NPU_BUF_SIZE,
	};

	return copy_to_user(arg, &info, sizeof(info)) ? -EFAULT : 0;
}

/* 寫進暫存器就會變成別的意思的，在這裡擋。其餘的 NPU 自己會說，不重寫一份它的規則。 */
static bool run_is_valid(const struct bitexact_npu_run *run)
{
	const u32 max_side = 1024; /* 欄位有 11 個位元，2049 寫進去會變成 1 */

	if (run->flags || run->reserved[0] || run->reserved[1] || run->reserved[2])
		return false;
	/* 位移太大時，加上緩衝區的位址會繞回去。 */
	if (run->layer >= BITEXACT_NPU_BUF_SIZE || run->input >= BITEXACT_NPU_BUF_SIZE ||
	    run->output >= BITEXACT_NPU_BUF_SIZE)
		return false;
	if (run->in_h > max_side || run->in_w > max_side || run->in_c > max_side)
		return false;
	return run->in_zero_point >= S8_MIN && run->in_zero_point <= S8_MAX;
}

static long npu_ioctl_run(struct client *client, struct bitexact_npu_run __user *arg)
{
	struct bitexact_npu_result result;
	struct bitexact_npu_job job;
	struct bitexact_npu_run run;
	int ret;

	/* 只複製這一次，之後檢查和使用的都是這一份：程式改它那一份已經來不及了。 */
	if (copy_from_user(&run, arg, sizeof(run)))
		return -EFAULT;
	if (!run_is_valid(&run))
		return -EINVAL;

	job = (struct bitexact_npu_job){
		.layer = run.layer, .input = run.input, .output = run.output,
		.h = run.in_h, .w = run.in_w, .c = run.in_c, .zero_point = run.in_zero_point,
	};
	ret = bitexact_npu_run_layer(client->npu, &client->buf, &job, &result);
	if (ret)
		return ret;

	run.error = result.error;
	run.out_h = result.h;
	run.out_w = result.w;
	run.out_c = result.c;
	run.cycles = result.cycles;
	return copy_to_user(arg, &run, sizeof(run)) ? -EFAULT : 0;
}

static long npu_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	switch (cmd) {
	case BITEXACT_NPU_IOC_INFO:
		return npu_ioctl_info(file->private_data, (void __user *)arg);
	case BITEXACT_NPU_IOC_RUN:
		return npu_ioctl_run(file->private_data, (void __user *)arg);
	default:
		return -ENOTTY;
	}
}

static const struct file_operations npu_fops = {
	.owner = THIS_MODULE, /* 有人開著檔案，模組就不能卸載 */
	.open = npu_open,
	.release = npu_release,
	.mmap = npu_mmap,
	.unlocked_ioctl = npu_ioctl,
	.compat_ioctl = compat_ptr_ioctl, /* 32 位元的程式：排列相同，只有指標的寬度不同 */
};

static void npu_chardev_exit(void *data)
{
	struct bitexact_npu *npu = data;

	misc_deregister(&npu->misc);
}

/* 登記之後，程式馬上就可能開檔、送工作進來：其他東西都要先準備好。 */
int bitexact_npu_chardev_init(struct bitexact_npu *npu)
{
	int ret;

	npu->misc = (struct miscdevice){
		.minor = MISC_DYNAMIC_MINOR, .name = "bitexact-npu", .fops = &npu_fops, .parent = npu->dev,
	};
	ret = misc_register(&npu->misc);
	if (ret)
		return ret;
	return devm_add_action_or_reset(npu->dev, npu_chardev_exit, npu);
}
