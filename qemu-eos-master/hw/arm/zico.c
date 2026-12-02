/*
 * Canon "Zico" co-processor machine (DIGIC X) - khung toi thieu.
 *
 * Zico la core rieng trong DIGIC X: chay DryOS rieng, lap trinh XIMR
 * (compositor) va GPU. Tren may that no la mot chip thu hai, giao tiep
 * voi ARM (ICU) qua ring buffer trong SRAM va message "Mzrm".
 *
 * Ban nay chi dung khung: CPU + RAM + ROM0/ROM1 + SRAM + DEBSIO + XIMR stub.
 * Chua co link toi ICU.
 */
#include "qemu/osdep.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "hw/arm/boot.h"
#include "hw/boards.h"
#include "hw/qdev-properties.h"
#include "hw/sysbus.h"
#include "exec/address-spaces.h"
#include "sysemu/sysemu.h"
#include "cpu.h"

#define ZICO_RAM_BASE     0x00000000ULL
#define ZICO_RAM_SIZE     (1 * GiB)
#define ZICO_WIN_BASE     0x80000000ULL
#define ZICO_WIN_SIZE     (256 * MiB)
#define ZICO_SRAM_BASE    0xBFE00000ULL
#define ZICO_SRAM_SIZE    (2 * MiB)
#define ZICO_XIMR_BASE    0xD0060000ULL
#define ZICO_XIMR_SIZE    0x1000
#define ZICO_DEBSIO_BASE  0xD0140000ULL
#define ZICO_DEBSIO_SIZE  0x1000
#define ZICO_ROM0_BASE    0xE0000000ULL
#define ZICO_ROM0_SIZE    (64 * MiB)
#define ZICO_ROM1_BASE    0xF0000000ULL
#define ZICO_ROM1_SIZE    (32 * MiB)

typedef struct ZicoState {
    MachineState parent;

    MemoryRegion ram;
    MemoryRegion win;
    MemoryRegion sram;
    MemoryRegion rom0;
    MemoryRegion rom1;
    MemoryRegion ximr;
    MemoryRegion debsio;
} ZicoState;

/* ---- XIMR compositor stub: dem ghi, doc tra 0 ---- */
static uint64_t zico_ximr_read(void *opaque, hwaddr addr, unsigned size)
{
    (void)opaque; (void)addr; (void)size;

    return 0;
}

static void zico_ximr_write(void *opaque, hwaddr addr, uint64_t val,
                            unsigned size)
{
    static int n;

    (void)opaque; (void)size;
    if (n < 20) {
        n++;
        fprintf(stderr, "[zico] XIMR write 0x%08x <= 0x%08x\n",
                (unsigned)addr, (unsigned)val);
    }
}

static const MemoryRegionOps zico_ximr_ops = {
    .read = zico_ximr_read,
    .write = zico_ximr_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- DEBSIO: Zico in debug, 1 ky tu moi lan ghi vao +0x34 ---- */
static void zico_debsio_write(void *opaque, hwaddr addr, uint64_t val,
                              unsigned size)
{
    (void)opaque; (void)size;
    if (addr == 0x34) {
        fputc((int)(val & 0xff), stderr);
    }
}

static uint64_t zico_debsio_read(void *opaque, hwaddr addr, unsigned size)
{
    (void)opaque; (void)addr; (void)size;

    return 0;
}

static const MemoryRegionOps zico_debsio_ops = {
    .read = zico_debsio_read,
    .write = zico_debsio_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

static void zico_init(MachineState *machine)
{
    ZicoState *s = (ZicoState *)machine;
    MemoryRegion *sysmem = get_system_memory();
    Object *cpuobj;

    if (!machine->cpu_type) {
        machine->cpu_type = ARM_CPU_TYPE_NAME("cortex-a9");
    }
    cpuobj = object_new(machine->cpu_type);
    object_property_set_bool(cpuobj, "realized", true, &error_fatal);

    memory_region_init_ram(&s->ram, NULL, "zico.ram", ZICO_RAM_SIZE,
                           &error_fatal);
    memory_region_add_subregion(sysmem, ZICO_RAM_BASE, &s->ram);

    memory_region_init_ram(&s->win, NULL, "zico.win", ZICO_WIN_SIZE,
                           &error_fatal);
    memory_region_add_subregion(sysmem, ZICO_WIN_BASE, &s->win);

    memory_region_init_ram(&s->sram, NULL, "zico.sram", ZICO_SRAM_SIZE,
                           &error_fatal);
    memory_region_add_subregion(sysmem, ZICO_SRAM_BASE, &s->sram);

    memory_region_init_io(&s->ximr, NULL, &zico_ximr_ops, NULL, "zico.ximr",
                          ZICO_XIMR_SIZE);
    memory_region_add_subregion(sysmem, ZICO_XIMR_BASE, &s->ximr);

    memory_region_init_io(&s->debsio, NULL, &zico_debsio_ops, NULL,
                          "zico.debsio", ZICO_DEBSIO_SIZE);
    memory_region_add_subregion(sysmem, ZICO_DEBSIO_BASE, &s->debsio);

    memory_region_init_ram(&s->rom0, NULL, "zico.rom0", ZICO_ROM0_SIZE,
                           &error_fatal);
    memory_region_add_subregion(sysmem, ZICO_ROM0_BASE, &s->rom0);

    memory_region_init_ram(&s->rom1, NULL, "zico.rom1", ZICO_ROM1_SIZE,
                           &error_fatal);
    memory_region_add_subregion(sysmem, ZICO_ROM1_BASE, &s->rom1);

    fprintf(stderr, "[zico] machine khoi tao: RAM %llu MB, SRAM @0x%llx, "
            "XIMR @0x%llx, ROM0/ROM1 da map\n",
            (unsigned long long)(ZICO_RAM_SIZE / MiB),
            (unsigned long long)ZICO_SRAM_BASE,
            (unsigned long long)ZICO_XIMR_BASE);
}

static void zico_class_init(ObjectClass *oc, void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "Canon Zico co-processor (DIGIC X) - khung thu nghiem";
    mc->init = zico_init;
    mc->max_cpus = 1;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-a9");
    mc->default_ram_size = ZICO_RAM_SIZE;
}

static const TypeInfo zico_type = {
    .name = MACHINE_TYPE_NAME("canon-zico"),
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(ZicoState),
    .class_init = zico_class_init,
};

static void zico_machine_init(void)
{
    type_register_static(&zico_type);
}

type_init(zico_machine_init)
