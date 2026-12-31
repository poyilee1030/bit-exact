/*
 * NPU 的外殼：QEMU 這一側只管暫存器怎麼進來、中斷線怎麼拉；算的部分是模擬器同一份 C++ 模型（Step 45）。
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * 模型在 libbitexact_npu.so 裡，執行時才載入，中間隔一層 C 介面（include/bitexact/npu/c_api.h，建置時複製到這個目錄）。
 *
 *   核心 ──sw──▶ npu_write ──api->write──▶ NpuDevice（C++）
 *   MEIP ◀──────── npu_sync ◀───api->irq───┘
 *
 * 時間與 DMA（Step 46）：模型在寫 START 的那一刻就把輸入讀走、算完了，但不說；它只說「還要 T 個週期」。
 * 外殼排一個 T 個週期之後的定時器，時間到才叫模型把輸出寫進 RAM、把 DONE 設起來（規格第 10 節）。
 *
 *   寫 START ──▶ npu_sync 排定時器 ──（T × ns-per-cycle）──▶ npu_timer_expired ──api->run_to_event──▶ 輸出、DONE、中斷
 */
#include "qemu/osdep.h"
#include <dlfcn.h>
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/sysbus.h"
#include "migration/vmstate.h"
#include "system/address-spaces.h"
#include "system/dma.h"
#include "c_api.h"

#define TYPE_BITEXACT_NPU "bitexact-npu"
OBJECT_DECLARE_SIMPLE_TYPE(NpuState, BITEXACT_NPU)

struct NpuState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    qemu_irq irq;
    QEMUTimer *timer;       /* 這一層做完的那一刻 */
    void *handle;           /* dlopen 拿到的 */
    const bx_npu_api *api;  /* 模型的函式表 */
    bx_npu *model;
    /* 屬性：由板子設定 */
    char *lib;
    uint32_t ram_base, ram_size;
    uint32_t ns_per_cycle;  /* NPU 的一個週期是幾奈秒；預設 10，也就是 100 MHz */
    /* 只給測試用，經 -global bitexact-npu.x-test-…= 設定；平常不必管 */
    uint32_t test_id;       /* 不是 0 就拿它當 ID：看驅動認不認得出「這不是我的裝置」（Step 48） */
    uint32_t test_hang;     /* 第幾次 START 永遠做不完（從 1 數起；0 是沒有這回事，UINT32_MAX 是每一次）：看驅動等不到會怎樣（Step 49） */
    uint32_t starts;        /* START 過幾次；重設不歸零 */
};

/* 模型自己壞了（C++ 丟了例外）：結果不能再相信，說出原因、馬上結束。
 * 只「請求」關機的話，韌體還會多跑一小段，它寫的 tohost 有時候會蓋掉這裡的結束碼。 */
static void npu_check(NpuState *s, int result)
{
    if (result == BX_NPU_BROKEN) {
        error_report("bitexact-npu: the model failed: %s", s->api->error(s->model));
        exit(2);
    }
}

/* 任何可能改變模型的事之後都叫一次：中斷線是位準，照模型現在的值再拉一次；定時器跟著模型有沒有在算。 */
static void npu_sync(NpuState *s)
{
    uint64_t cycles = s->api->cycles_to_event(s->model);

    qemu_set_irq(s->irq, s->api->irq(s->model));
    if (cycles == 0) {
        timer_del(s->timer);  /* 沒在算。重設時正在算的那一層也走這裡，不然時間到了還會有遲到的事 */
    } else if (s->test_hang && (s->starts == s->test_hang || s->test_hang == UINT32_MAX)) {
        /* 故意的：一直 BUSY，直到有人重設 */
    } else if (!timer_pending(s->timer)) {
        /* 已經排好的不能重排：BUSY 時又寫別的暫存器，做完的時刻不變。 */
        timer_mod(s->timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + cycles * s->ns_per_cycle);
    }
}

static void npu_timer_expired(void *opaque)
{
    NpuState *s = opaque;

    npu_check(s, s->api->run_to_event(s->model));
    npu_sync(s);
}

/* 回報 MEMTX_ERROR，核心就會收到 access fault。 */
static MemTxResult npu_read(void *opaque, hwaddr offset, uint64_t *data, unsigned size, MemTxAttrs attrs)
{
    NpuState *s = opaque;
    uint32_t value = 0;
    int result = s->api->read(s->model, offset, size, &value);

    npu_check(s, result);
    if (offset == 0 && s->test_id) {
        value = s->test_id;
    }
    *data = value;
    return result == BX_NPU_OK ? MEMTX_OK : MEMTX_ERROR;
}

static MemTxResult npu_write(void *opaque, hwaddr offset, uint64_t data, unsigned size, MemTxAttrs attrs)
{
    NpuState *s = opaque;
    bool idle = s->api->cycles_to_event(s->model) == 0;
    int result = s->api->write(s->model, offset, size, data);

    npu_check(s, result);
    if (idle && s->api->cycles_to_event(s->model) != 0) {
        s->starts++;
    }
    npu_sync(s);
    return result == BX_NPU_OK ? MEMTX_OK : MEMTX_ERROR;
}

static const MemoryRegionOps npu_ops = {
    .read_with_attrs = npu_read,
    .write_with_attrs = npu_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    /* 規格第 6 節：只收對齊的 4 個位元組。其他寬度 QEMU 在這裡就擋下，核心收到 access fault。 */
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

/* 模型要讀寫 RAM。走系統的位址空間，和核心看到的是同一個；蓋到別的裝置（例如 tohost）時那個裝置會拒絕。 */
static int npu_dma(void *opaque, uint32_t addr, void *data, uint32_t size, int is_write)
{
    return dma_memory_rw(&address_space_memory, addr, data, size,
                         is_write ? DMA_DIRECTION_FROM_DEVICE : DMA_DIRECTION_TO_DEVICE,
                         MEMTXATTRS_UNSPECIFIED) != MEMTX_OK;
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

    if (s->ns_per_cycle == 0) {
        error_setg(errp, "bitexact-npu: ns-per-cycle must be at least 1");
        return;
    }
    if (!npu_load_model(s, errp)) {
        if (s->handle) {
            dlclose(s->handle);
            s->handle = NULL;
        }
        return;
    }
    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, npu_timer_expired, s);
    memory_region_init_io(&s->mmio, OBJECT(dev), &npu_ops, s, TYPE_BITEXACT_NPU, 0x1000);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->irq);
}

static void npu_reset(Object *obj, ResetType type)
{
    NpuState *s = BITEXACT_NPU(obj);

    npu_check(s, s->api->reset(s->model));
    npu_sync(s);
}

static const Property npu_properties[] = {
    DEFINE_PROP_STRING("lib", NpuState, lib),
    DEFINE_PROP_UINT32("ram-base", NpuState, ram_base, 0x80000000),
    DEFINE_PROP_UINT32("ram-size", NpuState, ram_size, 0),
    DEFINE_PROP_UINT32("ns-per-cycle", NpuState, ns_per_cycle, 10),
    DEFINE_PROP_UINT32("x-test-id", NpuState, test_id, 0),
    DEFINE_PROP_UINT32("x-test-hang", NpuState, test_hang, 0),
};

/* 模型的狀態在 C++ 那一側，沒有存檔的格式。明說不能存，savevm 與遷移才會拒絕；
 * 不說的話 QEMU 照樣存，還原之後 NPU 是閒置的，韌體等不到中斷。 */
static const VMStateDescription npu_vmstate = {
    .name = TYPE_BITEXACT_NPU,
    .unmigratable = 1,
};

static void npu_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = npu_realize;
    dc->desc = "bit-exact NPU (register shell around libbitexact_npu.so)";
    dc->vmsd = &npu_vmstate;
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
