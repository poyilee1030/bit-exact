/*
 * -M bitexact：和 bitexact run 的 System 相同的板子（記憶體配置見 include/bitexact/system.h）。
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 *   qemu-system-riscv32 -M bitexact -bios 韌體.elf -nodefaults -display none -serial stdio
 *   （scripts/run_qemu.sh 幫忙打這一串）
 *
 * 板子只做三件事：建零件、擺到位址上、把線接起來。除了 tohost 與 NPU，零件都是 QEMU 現成的。
 * 加上 npu-lib=libbitexact_npu.so 的路徑才有 NPU（Step 45）；沒有的話，碰它的位址就是 access fault。
 */
#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "elf.h"
#include "hw/char/serial-mm.h"
#include "hw/core/boards.h"
#include "hw/core/cpu.h"
#include "hw/core/loader.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/sysbus.h"
#include "hw/intc/riscv_aclint.h"
#include "system/address-spaces.h"
#include "system/reset.h"
#include "system/system.h"
#include "system/tcg.h"

#define RAM_BASE     0x80000000u  /* 和 System::kRamBase 相同 */
#define CONSOLE_BASE 0x10000000u  /* System::kConsoleBase */
#define CLINT_BASE   0x02000000u  /* System::kClintBase */
#define NPU_BASE     0x10010000u  /* System::kNpuBase */
#define MEIP         11           /* 核心的中斷輸入：機器模式的外部中斷 */
#define TOHOST_SIZE  8
#define EXIT_CANNOT_LOAD 2    /* 載不進來：和 bitexact run 的結束碼相同；1 留給「韌體說它失敗了」 */
#define MTIME_HZ     10000000     /* mtime 每秒加幾次。模擬器是一步加 1；QEMU 跟著主機的時鐘走 */

#define TYPE_BITEXACT_MACHINE MACHINE_TYPE_NAME("bitexact")
OBJECT_DECLARE_SIMPLE_TYPE(BitexactMachine, BITEXACT_MACHINE)

struct BitexactMachine {
    MachineState parent_obj;
    uint64_t tohost;  /* 命令列給的 tohost 位址；0 表示用 ELF 的符號 */
    char *npu;        /* NPU 模型的函式庫；NULL 表示板子上沒有 NPU */
};

/* load_elf 對符號表的每一個符號呼叫一次；它不能帶自己的參數，所以找到的位址只好放在全域變數。 */
static uint64_t tohost_symbol;

static void find_tohost(const char *name, int info, uint64_t value, uint64_t size)
{
    if (strcmp(name, "tohost") == 0) {
        tohost_symbol = value;
    }
}

/* 把 ELF 的段放進 RAM，回傳入口的位址。載不進來就說出原因、結束。 */
static uint64_t load_program(MachineState *machine)
{
    uint64_t entry, low, high;
    bool is64;

    if (!machine->firmware) {
        return RAM_BASE;  /* 沒有程式：給 qtest 用 */
    }
    if (access(machine->firmware, R_OK) != 0) {
        error_report("cannot read %s: %s", machine->firmware, strerror(errno));
        exit(EXIT_CANNOT_LOAD);
    }
    /* 64 位元的要自己擋：RV32 與 RV64 的 EM_RISCV 是同一個，load_elf 會照檔案的寬度載入，核心卻是 32 位元的。 */
    if (!load_elf_hdr(machine->firmware, NULL, &is64, NULL) || is64 ||
        load_elf_ram_sym(machine->firmware, NULL, NULL, NULL, &entry, &low, &high, NULL, ELFDATA2LSB, EM_RISCV,
                         1, 0, NULL, true, find_tohost) <= 0) {
        error_report("%s is not a 32-bit RISC-V ELF", machine->firmware);
        exit(EXIT_CANNOT_LOAD);
    }
    if (low < RAM_BASE || high > RAM_BASE + machine->ram_size) {
        error_report("%s: 0x%" PRIx64 "-0x%" PRIx64 " is outside RAM", machine->firmware, low, high);
        exit(EXIT_CANNOT_LOAD);
    }
    return entry;
}

static uint64_t tohost_address(BitexactMachine *s, uint64_t ram_size)
{
    uint64_t at = s->tohost ? s->tohost : tohost_symbol;

    if (at == 0) {
        error_report("no 'tohost' symbol in the program (give one with -bios, or set -M bitexact,tohost=ADDR)");
        exit(EXIT_CANNOT_LOAD);
    }
    /* 先減再比：at 太大時 at + 8 會繞回 0，比 RAM 的上界還小。 */
    if (at < RAM_BASE || at - RAM_BASE > ram_size - TOHOST_SIZE) {
        error_report("tohost 0x%" PRIx64 " is outside RAM", at);
        exit(EXIT_CANNOT_LOAD);
    }
    if (at % TOHOST_SIZE != 0) {
        error_report("tohost 0x%" PRIx64 " is not 8-byte aligned", at);
        exit(EXIT_CANNOT_LOAD);
    }
    return at;
}

/* 核心：RV32IM，加上 CSR、fence.i、計數器與 PMP，和模擬器的 Hart 相同。沒寫的（A、F、C、S 模式…）都沒有。 */
static CPUState *create_cpu(MachineState *machine, uint64_t entry)
{
    static const char *const features[] = { "m", "zicsr", "zifencei", "zicntr", "pmp" };
    Object *cpu = object_new(machine->cpu_type);

    if (tcg_enabled()) {  /* 這些選項屬於翻譯指令的部分；qtest 不跑指令，也就沒有它們 */
        for (int i = 0; i < ARRAY_SIZE(features); i++) {
            object_property_set_bool(cpu, features[i], true, &error_fatal);
        }
        object_property_set_bool(cpu, "sv32", false, &error_fatal);  /* 沒有虛擬記憶體；不明說，每次開機都有一行警告 */
    }
    /* 重設之後直接從入口開始。QEMU 其他板子先跑一小段 ROM；模擬器沒有，暫存器都是 0。 */
    qdev_prop_set_uint64(DEVICE(cpu), "resetvec", entry);
    qdev_realize(DEVICE(cpu), NULL, &error_fatal);
    qemu_register_resettable(cpu);  /* 核心不在任何匯流排上，要自己登記，system_reset 才輪得到它 */
    return CPU(cpu);
}

static void create_npu(BitexactMachine *s, CPUState *cpu, uint64_t ram_size)
{
    DeviceState *dev = qdev_new("bitexact-npu");
    Error *err = NULL;

    qdev_prop_set_string(dev, "lib", s->npu);
    qdev_prop_set_uint32(dev, "ram-base", RAM_BASE);
    qdev_prop_set_uint32(dev, "ram-size", ram_size);
    object_property_add_child(OBJECT(s), "npu", OBJECT(dev));  /* 有名字（/machine/npu），測試才找得到它的中斷線 */
    if (!sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &err)) {
        error_report_err(err);
        exit(EXIT_CANNOT_LOAD);  /* error_fatal 的結束碼是 1，會被當成韌體沒過 */
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, NPU_BASE);
    sysbus_connect_irq(SYS_BUS_DEVICE(dev), 0, qdev_get_gpio_in(DEVICE(cpu), MEIP));
}

static char *bitexact_get_npu(Object *obj, Error **errp)
{
    return g_strdup(BITEXACT_MACHINE(obj)->npu);
}

static void bitexact_set_npu(Object *obj, const char *value, Error **errp)
{
    BitexactMachine *s = BITEXACT_MACHINE(obj);

    g_free(s->npu);
    s->npu = g_strdup(value);
}

static void bitexact_init(MachineState *machine)
{
    BitexactMachine *s = BITEXACT_MACHINE(machine);
    MemoryRegion *bus = get_system_memory();
    uint64_t entry, tohost;
    DeviceState *dev;
    CPUState *cpu;

    if (machine->ram_size > 2 * GiB) {  /* RAM 從 2 GiB 的地方開始，32 位元的位址只剩這麼多 */
        error_report("at most 2 GiB of RAM");
        exit(EXIT_CANNOT_LOAD);
    }
    entry = load_program(machine);
    tohost = tohost_address(s, machine->ram_size);
    memory_region_add_subregion(bus, RAM_BASE, machine->ram);
    cpu = create_cpu(machine, entry);

    /* CLINT：前半是軟體中斷（msip），後半是計時器。兩個都會自己找到第 0 個核心，把線接到 MSIP、MTIP。 */
    riscv_aclint_swi_create(bus, CLINT_BASE, 0, 1, false);
    riscv_aclint_mtimer_create(bus, CLINT_BASE + RISCV_ACLINT_SWI_SIZE, RISCV_ACLINT_DEFAULT_MTIMER_SIZE, 0, 1,
                               RISCV_ACLINT_DEFAULT_MTIMECMP, RISCV_ACLINT_DEFAULT_MTIME, MTIME_HZ, true);
    /* UART：16550，韌體只往第一個暫存器寫字。不接中斷；鮑率只影響送得多快，填常見的值。 */
    serial_mm_init(bus, CONSOLE_BASE, 0, NULL, 115200, serial_hd(0), DEVICE_LITTLE_ENDIAN);

    if (s->npu) {
        create_npu(s, cpu, machine->ram_size);
    }

    dev = qdev_new("bitexact-tohost");
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    /* 疊在 RAM 上面（優先權 1 > RAM 的 0）：這 8 個位元組歸 tohost，其他照樣是 RAM。 */
    sysbus_mmio_map_overlap(SYS_BUS_DEVICE(dev), 0, tohost, 1);
}

static void bitexact_class_init(ObjectClass *klass, const void *data)
{
    static const char *const cpu_types[] = { "rv32i-riscv-cpu", NULL };
    MachineClass *mc = MACHINE_CLASS(klass);

    mc->desc = "bit-exact SoC (same memory map as bitexact run)";
    mc->init = bitexact_init;
    mc->max_cpus = 1;
    mc->default_cpu_type = cpu_types[0];
    mc->valid_cpu_types = cpu_types;
    mc->default_ram_size = 16 * MiB;
    mc->default_ram_id = "bitexact.ram";
    object_class_property_add_str(klass, "npu-lib", bitexact_get_npu, bitexact_set_npu);
    object_class_property_set_description(klass, "npu-lib", "Path of libbitexact_npu.so (default: no NPU)");
    object_class_property_add_uint64_ptr(klass, "tohost", offsetof(BitexactMachine, tohost), OBJ_PROP_FLAG_READWRITE);
    object_class_property_set_description(klass, "tohost", "Address of the 8-byte tohost register (default: the ELF's symbol)");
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
