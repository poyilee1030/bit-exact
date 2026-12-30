/*
 * -M bitexact：和 bitexact run 的 System 相同的板子。
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Step 43 只有 RAM、tohost 與一個還沒有程式可跑的核心：夠讓測試程式從外面讀寫裝置（qtest）。
 * 核心的選項、CLINT、UART 與載入 ELF 在 Step 44。
 */
#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "hw/core/boards.h"
#include "hw/core/cpu.h"
#include "hw/core/sysbus.h"
#include "system/address-spaces.h"

#define RAM_BASE 0x80000000u  /* 和 System::kRamBase 相同 */
#define TOHOST_SIZE 8

#define TYPE_BITEXACT_MACHINE MACHINE_TYPE_NAME("bitexact")
OBJECT_DECLARE_SIMPLE_TYPE(BitexactMachine, BITEXACT_MACHINE)

struct BitexactMachine {
    MachineState parent_obj;
    uint64_t tohost;  /* tohost 的位址；Step 44 起由 ELF 的符號決定 */
};

static void bitexact_init(MachineState *machine)
{
    BitexactMachine *s = BITEXACT_MACHINE(machine);
    DeviceState *dev;

    /* 先減再比：tohost 太大時 tohost + 8 會繞回 0，比 RAM 的上界還小。 */
    if (s->tohost < RAM_BASE || s->tohost - RAM_BASE > machine->ram_size - TOHOST_SIZE) {
        error_report("tohost 0x%" PRIx64 " is outside RAM", s->tohost);
        exit(1);
    }
    if (s->tohost % TOHOST_SIZE != 0) {
        error_report("tohost 0x%" PRIx64 " is not 8-byte aligned", s->tohost);
        exit(1);
    }
    memory_region_add_subregion(get_system_memory(), RAM_BASE, machine->ram);

    /* qtest 不跑指令，但它的讀寫是「從第一個核心看出去」的，沒有核心 QEMU 會當掉。 */
    cpu_create(machine->cpu_type);

    dev = qdev_new("bitexact-tohost");
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    /* 疊在 RAM 上面（優先權 1 > RAM 的 0）：這 8 個位元組歸 tohost，其他照樣是 RAM。 */
    sysbus_mmio_map_overlap(SYS_BUS_DEVICE(dev), 0, s->tohost, 1);
}

static void bitexact_class_init(ObjectClass *klass, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(klass);

    mc->desc = "bit-exact SoC (same memory map as bitexact run)";
    mc->init = bitexact_init;
    mc->max_cpus = 1;
    mc->default_cpu_type = "max-riscv-cpu";
    mc->default_ram_size = 16 * MiB;
    mc->default_ram_id = "bitexact.ram";
    object_class_property_add_uint64_ptr(klass, "tohost", offsetof(BitexactMachine, tohost), OBJ_PROP_FLAG_READWRITE);
    object_class_property_set_description(klass, "tohost", "Address of the 8-byte tohost register inside RAM");
}

static const TypeInfo bitexact_machine_info = {
    .name = TYPE_BITEXACT_MACHINE,
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(BitexactMachine),
    .class_init = bitexact_class_init,
};

static void bitexact_machine_register(void)
{
    type_register_static(&bitexact_machine_info);
}
type_init(bitexact_machine_register)
