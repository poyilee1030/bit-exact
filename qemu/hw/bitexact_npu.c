/*
 * NPU 的外殼：QEMU 這一側只管暫存器怎麼進來、中斷線怎麼拉；算的部分是模擬器同一份 C++ 模型（Step 45）。
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * 模型在 libbitexact_npu.so 裡，執行時才載入，中間隔一層 C 介面（include/bitexact/npu/c_api.h，建置時複製到這個目錄）。
 *
 *   核心 ──sw──▶ npu_write ──api->write──▶ NpuDevice（C++）
 *   MEIP ◀─────── npu_update_irq ◀──api->irq──┘
 *
 * 還沒有的（Step 46）：NPU 讀寫 RAM、算完要多久。所以現在寫 START 之後會一直是 BUSY。
 */
#include "qemu/osdep.h"
#include <dlfcn.h>
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/module.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/sysbus.h"
#include "system/runstate.h"
#include "c_api.h"

#define TYPE_BITEXACT_NPU "bitexact-npu"
OBJECT_DECLARE_SIMPLE_TYPE(NpuState, BITEXACT_NPU)

struct NpuState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    qemu_irq irq;
    void *handle;           /* dlopen 拿到的 */
    const bx_npu_api *api;  /* 模型的函式表 */
    bx_npu *model;
    /* 屬性：由板子設定 */
    char *lib;
    uint32_t ram_base, ram_size;
};

/* 模型自己壞了（C++ 丟了例外）：結果不能再相信，說出原因、停下來。 */
static void npu_check(NpuState *s, int result)
{
    if (result == BX_NPU_BROKEN) {
        error_report("bitexact-npu: the model failed: %s", s->api->error(s->model));
        qemu_system_shutdown_request_with_code(SHUTDOWN_CAUSE_HOST_ERROR, 2);
    }
}

/* 中斷線是位準：任何可能改變它的事之後，都照模型現在的值再拉一次。 */
static void npu_update_irq(NpuState *s)
{
    qemu_set_irq(s->irq, s->api->irq(s->model));
}

/* 回報 MEMTX_ERROR，核心就會收到 access fault。 */
static MemTxResult npu_read(void *opaque, hwaddr offset, uint64_t *data, unsigned size, MemTxAttrs attrs)
{
    NpuState *s = opaque;
    uint32_t value = 0;
    int result = s->api->read(s->model, offset, size, &value);

    npu_check(s, result);
    *data = value;
    return result == BX_NPU_OK ? MEMTX_OK : MEMTX_ERROR;
}

static MemTxResult npu_write(void *opaque, hwaddr offset, uint64_t data, unsigned size, MemTxAttrs attrs)
{
    NpuState *s = opaque;
    int result = s->api->write(s->model, offset, size, data);

    npu_check(s, result);
    npu_update_irq(s);
    return result == BX_NPU_OK ? MEMTX_OK : MEMTX_ERROR;
}

static const MemoryRegionOps npu_ops = {
    .read_with_attrs = npu_read,
    .write_with_attrs = npu_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    /* 規格第 6 節：只收對齊的 4 個位元組。其他寬度 QEMU 在這裡就擋下，核心收到 access fault。 */
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

/* Step 46 才接上 RAM：現在每一次都回報「那裡沒有東西」。 */
static int npu_dma(void *opaque, uint32_t addr, void *data, uint32_t size, int is_write)
{
    return 1;
}

static bool npu_load_model(NpuState *s, Error **errp)
{
    bx_npu_get_api_fn get_api;

    if (!s->lib) {
        error_setg(errp, "bitexact-npu needs lib=PATH (libbitexact_npu.so)");
        return false;
    }
    s->handle = dlopen(s->lib, RTLD_NOW | RTLD_LOCAL);
    if (!s->handle) {
        error_setg(errp, "bitexact-npu: %s", dlerror());
        return false;
    }
    get_api = (bx_npu_get_api_fn)dlsym(s->handle, "bx_npu_get_api");
    if (!get_api) {
        error_setg(errp, "bitexact-npu: %s is not an NPU model (no bx_npu_get_api)", s->lib);
        return false;
    }
    /* 版本不同，表裡的函式就可能放在別的位置。除了 version，什麼都不能碰。 */
    if (get_api()->version != BX_NPU_API_VERSION) {
        error_setg(errp, "bitexact-npu: %s speaks API version %u, this QEMU speaks %u; rebuild the older one",
                   s->lib, get_api()->version, BX_NPU_API_VERSION);
        return false;
    }
    s->api = get_api();
    s->model = s->api->create(s->ram_base, s->ram_size, npu_dma, s);
    if (!s->model) {
        error_setg(errp, "bitexact-npu: cannot create the model");
        return false;
    }
    return true;
}

/* realize：屬性都設好了，拿資源。會失敗的事放這裡，不放 instance_init（那裡沒有地方回報）。 */
static void npu_realize(DeviceState *dev, Error **errp)
{
    NpuState *s = BITEXACT_NPU(dev);

    if (!npu_load_model(s, errp)) {
        if (s->handle) {
            dlclose(s->handle);
            s->handle = NULL;
        }
        return;
    }
    memory_region_init_io(&s->mmio, OBJECT(dev), &npu_ops, s, TYPE_BITEXACT_NPU, 0x1000);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->irq);
}

static void npu_reset(Object *obj, ResetType type)
{
    NpuState *s = BITEXACT_NPU(obj);

    npu_check(s, s->api->reset(s->model));
    npu_update_irq(s);
}

static const Property npu_properties[] = {
    DEFINE_PROP_STRING("lib", NpuState, lib),
    DEFINE_PROP_UINT32("ram-base", NpuState, ram_base, 0x80000000),
    DEFINE_PROP_UINT32("ram-size", NpuState, ram_size, 0),
};

static void npu_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = npu_realize;
    dc->desc = "bit-exact NPU (register shell around libbitexact_npu.so)";
    device_class_set_props(dc, npu_properties);
    RESETTABLE_CLASS(klass)->phases.hold = npu_reset;
}

static const TypeInfo npu_info = {
    .name = TYPE_BITEXACT_NPU,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(NpuState),
    .class_init = npu_class_init,
};

static void npu_register(void)
{
    type_register_static(&npu_info);
}
type_init(npu_register)
