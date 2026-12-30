/*
 * tohost：程式寫一個值，QEMU 就結束（Step 43）。
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * 協定和模擬器的 ToHost 相同（include/bitexact/tohost.h）：
 *   1 → 通過，結束碼 0；(n << 1) | 1 → 第 n 項失敗，結束碼 1；其他不是 0 的值 → 不支援，結束碼 1
 * 佔 8 個位元組，只有低的 4 個會觸發；只收對齊的 4 位元組存取。
 *
 * 一個 QEMU 裝置的最小樣子，由下往上讀：登記型別 → class_init → instance_init → 讀寫函式。
 */
#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include "qemu/module.h"
#include "hw/core/sysbus.h"
#include "system/runstate.h"

#define TYPE_BITEXACT_TOHOST "bitexact-tohost"
OBJECT_DECLARE_SIMPLE_TYPE(ToHostState, BITEXACT_TOHOST)

struct ToHostState {
    SysBusDevice parent_obj;  /* 父類別的部分一定放在第一個：C 的「繼承」 */
    MemoryRegion mmio;
    uint32_t reg[2];          /* 低、高 32 位元 */
    bool done;                /* 第一次的結果為準 */
};

static uint64_t tohost_read(void *opaque, hwaddr offset, unsigned size)
{
    ToHostState *s = opaque;
    return s->reg[offset / 4];
}

static void tohost_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    ToHostState *s = opaque;

    if (offset == 4) {
        s->reg[1] = value;
        return;
    }
    if (s->done) {
        return;
    }
    s->reg[0] = value;
    if (value == 0) {
        return;
    }
    s->done = true;
    if ((value & 1) == 0) {
        error_report("tohost: unsupported value 0x%08x", s->reg[0]);
    } else if (value != 1) {
        error_report("tohost: test %u failed", s->reg[0] >> 1);
    }
    /* 只是登記「請結束」：真的結束由主迴圈做，所以這個函式會照常返回。 */
    qemu_system_shutdown_request_with_code(SHUTDOWN_CAUSE_GUEST_SHUTDOWN, value == 1 ? 0 : 1);
}

static const MemoryRegionOps tohost_ops = {
    .read = tohost_read,
    .write = tohost_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    /* 其他寬度由 QEMU 擋下，不會進到上面兩個函式；核心會收到存取錯誤。 */
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

static void tohost_reset(Object *obj, ResetType type)
{
    ToHostState *s = BITEXACT_TOHOST(obj);

    memset(s->reg, 0, sizeof(s->reg));
    s->done = false;
}

static void tohost_init(Object *obj)
{
    ToHostState *s = BITEXACT_TOHOST(obj);

    memory_region_init_io(&s->mmio, obj, &tohost_ops, s, TYPE_BITEXACT_TOHOST, 8);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
}

static void tohost_class_init(ObjectClass *klass, const void *data)
{
    RESETTABLE_CLASS(klass)->phases.hold = tohost_reset;
}

static const TypeInfo tohost_info = {
    .name = TYPE_BITEXACT_TOHOST,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ToHostState),
    .instance_init = tohost_init,
    .class_init = tohost_class_init,
};

static void tohost_register(void)
{
    type_register_static(&tohost_info);
}
type_init(tohost_register)
