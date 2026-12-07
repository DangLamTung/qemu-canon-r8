/*
 * PORT R6 -> R8 (DIGIC X). Sinh tu patches_r6.c boi analysis/gen_r8_from_r6.py
 *
 * DA XAC MINH tren ROM R8 1.5.0 (so lan xuat hien literal trong ROM0):
 *   0xE0100001 entry             (entry: ldr r0,[pc,#0x24] + mcr p15,c12,c0,0)
 *   0xE034D6A0 VBAR              (literal @0xE0100028)
 *   0xE0289354 IRQ dispatcher    (push + mov r0,#0xC1000000 + ldr
 * r7,[r0,#0x10C]) 0xC1000000 GIC               6 refs; EOIR 0xC1000110 1 ref;
 * SGIR 0xC1001F00 2 refs 0xBF002000 UART              6 refs (0xE000CD00..)
 *   0xC0208000 Marius            1 ref; 0xC0208890 (ch0) 6 refs
 *   0xDFFC0000 power/SRAM        6 refs
 *   0xF0000000 ROM1 (gang200)    32 MB (R6 dung 0xE4000000 - KHAC)
 *
 * Timer/I-O block thuc te cua R8: 0xC0242000 (25 reg) + 0xC0243000 (216 reg).
 * Timer model them vao: 0xC0800000 (status +0x14). INTC phu: 0xD231A000.
 *
 * KHONG tim thay trong R8 (TODO): LED 0xD22390C0, INTC 0xD231A000/0xD233A000
 * (dang dung offset +0x010/+0x200), MARV framebuffer 0x14B000.
 */
/*
 * QEMU model of the Canon EOS R8 (DIGIC X)
 *
 * Copyright (C) 2026 R8-Bionic (port tu r6-bionic) Project
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Based on reverse engineering of Canon EOS R8 firmware 1.7.0 ROM dumps
 * (boot00.bin / gang100.bin / gang200.bin), cross-checked against the
 * Magic Lantern R8.150 platform definitions and hardware-verified
 * findings (LED GPIO, secondary core release, FIO functions).
 *
 * SoC: DIGIC X, dual ARM Cortex-A9 (ARMv7-A), DryOS runs Thumb-2.
 *
 * Memory map (firmware 1.7.0, from ROM constant + disassembly analysis):
 *   0x00000000 - 0x3FFFFFFF : 1 GB DRAM. boot00 preloaded at 0x4000.
 *   0x40000000 - 0xBEFFFFFF : 2 GB DRAM.
 *   0xBF000000 - 0xDEFFFFFF : MMIO window (logging-stub catch-all).
 *     0xBF002000 : debug UART (best guess; 29 ROM literal refs)
 *     0xC0208000 : Marius timer block (ch0 @ 0xC0208890)
 *     0xC1000000 : GIC (DIGIC X NON-STANDARD layout, custom shim)
 *       0xC1000100 GICC_CTLR   0xC1000104 GICC_PMR
 *       0xC100010C GICC_IAR    0xC1000110 GICC_EOIR
 *       0xC1001000 GICD_CTLR   0xC1001080.. ISENABLER[n]
 *       0xC1001180.. ICENABLER[n]  0xC1001800.. ITARGETSR[n]
 *       0xC1001C00.. ICFGR[n]      0xC1001F00 GICD_SGIR
 *     0xD22390C0 : status/LED GPIO (ML: 0x24D0002 on / 0x24C0003 off)
 *     0xDFFC0000 : power / SRAM0 block; mailbox 0xDFFC4FA0 (core-1 entry)
 *   0xE0000000 - 0xE3FFFFFF : internal flash: gang100.bin (64 MB)
 *   0xF0000000 - 0xF1FFFFFF : internal flash: gang200.bin (32 MB)
 *
 * THE GIC (confirmed by disassembly, the boot blocker):
 *   IRQ dispatcher 0xE0289354:
 *       mov.w r0, #0xC1000000 ; ldr r7, [r0, #0x10c]   (IAR -> INTID)
 *       ...
 *       str r7, [r0, #0x110]                        (EOIR)
 *   SGIR trigger 0xE0163C34:
 *       orr.w r0, r0, r1, lsl #16 ; str r0, [0xC1001F00]
 *   Standard ARM GICv2 has IAR@+0x008/EOIR@+0x00C from the cpuif base;
 *   DIGIC X puts them at +0x10C/+0x110 and the distributor at the HIGHER
 *   address (0xC1001000). No stock GIC base aligns them => custom shim.
 *
 * CORE-1 BRING-UP (confirmed):
 *   The firmware releases core 1 by firing GIC SGI 12 to CPU 1
 *   (boot trace last write: 0xC1001F00 <= 0x0002000C).  Core 1's
 *   wakeup reads the mailbox 0xDFFC4FA0 (= 0xE0100001) and branches
 *   there; the entry (0xE0100001) reads MPIDR and routes core 1 to its
 *   secondary init (0xE01000EC).  We emulate this: core 1 starts
 *   powered-off; on SGI 12 to CPU 1 the shim starts core 1 at the
 *   entry with SP/VBAR set.  Do NOT pre-release core 1 before core 0
 *   has configured the GIC (causes lockups).
 *
 *   entry (0xE0100001): VBAR = 0xE034D6A0 ; SP = 0x2000
 *       if core 0: cold-boot copy + cstart (0xE01000EC path)
 *       if core 1: 0xE01000EC secondary init
 */

#include "qemu/osdep.h"
#include "chardev/char.h"
#include "cpu.h"
#include "exec/cpu-common.h"
#include "exec/exec-all.h"
#include "hw/boards.h"
#include "hw/char/pl011.h"
#include "hw/irq.h"
#include "hw/loader.h"
#include "hw/sysbus.h"
#include "qapi/error.h"
#include "qemu-common.h"
#include "qemu/cutils.h"
#include "qemu/datadir.h"
#include "qemu/error-report.h"
#include "qemu/timer.h"
#include "qemu/units.h"
#include "qom/object.h"
#include "sysemu/cpus.h"
#include "sysemu/qtest.h"
#include "sysemu/reset.h"
#include "sysemu/sysemu.h"
#include "ui/console.h"
#include <dirent.h>

/*
 * Canon EOS R8 (DIGIC X) map
 */
#define R8_RAM_BASE 0x00000000
#define R8_RAM_SIZE (1 * GiB) /* 0x00000000 - 0x3FFFFFFF */

#define R8_UCRAM_BASE 0x40000000
#define R8_UCRAM_SIZE (2 * GiB) /* 0x40000000 - 0xBEFFFFFF */

#define R8_MMIO_BASE 0xBF000000   /* generic logging-stub window base */
#define R8_MMIO_SIZE (0x20000000) /* 0xBF000000 - 0xDEFFFFFF */

/* DIGIC X GIC (custom, non-standard layout) */
#define R8_GIC_BASE 0xC1000000
#define R8_GIC_SIZE 0x2000 /* cpuif (0x1000) + dist (0x1000) */
#define R8_GIC_NUM_IRQ 704 /* headroom over the 640-vector table */
#define R8_GIC_NUM_CPUS 2

#define R8_UART_BASE 0xBF002000   /* SoC debug UART (best guess) */
#define R8_MARIUS_BASE 0xC0208000 /* Marius timer block */

#define R8_LED_BASE 0xD22390C0   /* status/LED GPIO */
#define R8_POWER_BASE 0xDFFC0000 /* power/clock/secondary-core block */
#define R8_POWER_SIZE 0x10000

/*
 * --- Hang so RIENG cua R8, do duoc tu firmware 1.5.0 (khong co trong r6.c) ---
 *
 * R8_TIMER_BASE : block clock/timer thuc te ma firmware poll
 *                 (0xC0800014 bi doc 131 lan trong mot tick; ghi 2 de clear)
 * R8_INTC_BASE  : interrupt controller phu
 *                 (0xD231A010 = gui id, 0xD231A200 = pending)
 * R8_GPIO_BASE  : block GPIO that cua R8 (18 reg duoc firmware cham toi)
 *
 * CANH BAO - UART: trong suot qua trinh boot KHONG co lan truy cap nao vao
 *   0xBF00xxxx. Nghia la R8 KHONG dung PL011 @0xBF002000 (gia thiet cua R6).
 *   => PL011 van duoc tao de an toan, nhung dung ky vong thay log tren do.
 *
 * Cac block lon khac quan sat duoc (chi de tham khao):
 *   0xC0242000 (25 reg)  0xC0243000 (216 reg)  0xD2100000 (207)  0xD2120000
 * (207) 0xD2C10000 (133 reg) 0xD2300000 (42)       0xD2310000 (32)   0xD2330000
 * (32) 0xD221B000 (18)      0xD2220000 (19)       0xD2241000 (32)
 */
#define R8_TIMER_BASE 0xC0210000
#define R8_DBGUART_BASE 0xC0800000
#define R8_DBGUART_DATA 0xC0800000
#define R8_DBGUART_STATUS 0xC0800014
#define R8_INTC_BASE 0xD2310000
#define R8_INTC_MSG 0xD231A010
#define R8_INTC_PENDING 0xD231A200
#define R8_TIMERBLK2_BASE 0xC0242000
#define R8_TIMERBLK3_BASE 0xC0243000
#define R8_GPIO_BASE 0xD221B000
#define R8_BLK_D2C1_BASE 0xD2C10000
#define R8_INTC2_BASE 0xD2300000
#define R8_INTC3_BASE 0xD2310000
#define R8_INTC4_BASE 0xD2330000
#define R8_SEC_CORE_POK 0x4FA0 /* offset: secondary core mailbox */

#define R8_FLASH_BASE 0xE0000000
#define R8_GANG100_SIZE (64 * MiB) /* gang100.bin @ 0xE0000000 */
#define R8_GANG200_BASE 0xF0000000 /* gang200.bin @ 0xF0000000 */
#define R8_GANG200_SIZE (32 * MiB)

#define R8_BOOT00_FLASH_OFF 0x100000        /* boot00 = gang100[0x100000...] */
#define R8_BOOT00_SIZE (36 * MiB + 0xC0000) /* 38535168 = 0x24C000 */
#define R8_ENTRY 0xE0100001                 /* Thumb entry of boot00 */

/* Runtime entry point. R8_AUTOEXEC chainloads a Canon AUTOEXEC.BIN at
 * 0x00800000 (the DIGIC-X autoexec load address) and starts the CPU there
 * instead of the ROM entry, which is exactly what a BOOTDISK-enabled
 * bootloader does. */
static uint32_t r8_entry = R8_ENTRY;

#define R8_BOOT00_RAM_ADDR 0x00004000 /* SoC boot ROM preload target */
#define R8_VBAR_VALUE 0xE034D6A0 /* firmware vector table (entry sets it) */
#define R8_VBAR_OLD 0x49234822   /* older observed VBAR; install both */
#define R8_IRQ_DISPATCHER                                                      \
  0xE0289354                        /* firmware GIC IRQ dispatcher (IAR/EOIR) */
#define R8_VEC_SAFE_ADDR 0x49235000 /* WFE/WFI loop for non-IRQ vectors */

/* MARV framebuffer reader state (defined fully before use below) */
typedef struct {
  QemuConsole *con;
  uint32_t last_bitmap;
  uint32_t last_w;
  uint32_t last_h;
  QEMUTimer *timer;
} R8GfxState;

/*
 * =========================================================================
 * DIGIC X GIC shim (custom, non-standard register layout)
 *
 * Serves the firmware's exact GIC protocol at the DIGIC X addresses:
 *   IAR  read  0xC100010C -> INTID of highest-priority pending IRQ (or 1023)
 *   EOIR write 0xC1000110 <- INTID
 *   SGIR write 0xC1001F00 <- (TargetList<<16) | INTID
 *   ISENABLER[n]  0xC1001080 + n*4   (set enable bits)
 *   ICENABLER[n]  0xC1001180 + n*4   (write-1-clears enable bits)
 *   ITARGETSR[n]  0xC1001800 + n*4   (per-IRQ CPU target mask)
 *   ICFGR[n]      0xC1001C00 + n*8   (edge-triggered; ignored)
 *
 * On SGIR SGI 12 to CPU 1, releases (starts) core 1.
 * =========================================================================
 */
typedef struct R8GicState {
  MemoryRegion mr;
  CPUState *cpu[R8_GIC_NUM_CPUS];
  qemu_irq nirq[R8_GIC_NUM_CPUS]; /* each CPU's ARM_CPU_IRQ input */

  uint32_t enabled[R8_GIC_NUM_IRQ / 32];
  uint32_t pending[R8_GIC_NUM_IRQ / 32]; /* SPIs (32+) pending, global */
  uint32_t active[R8_GIC_NUM_IRQ / 32];
  uint8_t target[R8_GIC_NUM_IRQ];        /* ITARGETSR: 1 BYTE / IRQ (bit0=cpu0,
                                            bit1=cpu1) */
  uint8_t priority[R8_GIC_NUM_IRQ];      /* IPRIORITYR: 1 BYTE / IRQ */
  uint32_t sgi_pending[R8_GIC_NUM_CPUS]; /* per-CPU SGI 0..15 pending */

  uint32_t ctr[R8_GIC_NUM_CPUS]; /* GICC CTR - PER-CPU (moi CPU co interface
                                    rieng) */
  uint32_t pmr[R8_GIC_NUM_CPUS]; /* GICC PMR - PER-CPU */
  uint32_t dctr;                 /* GICD CTR */

  bool core1_released;
} R8GicState;

/* R8_XIMR_PROBE: stub XIMR tai 0xD0060000 de xem firmware co lap trinh khong */
/* R8_SRAM_PROBE: stub SRAM 0xBFE00000 de xem firmware co nap Zico image khong
 */
static MemoryRegion r8_sramp_mr;

static uint64_t r8_sramp_read(void *opaque, hwaddr addr, unsigned size) {
  (void)opaque;
  (void)addr;
  (void)size;

  return 0;
}

static void r8_sramp_write(void *opaque, hwaddr addr, uint64_t val,
                           unsigned size) {
  static int n__;

  (void)opaque;
  (void)size;
  if (n__ < 30) {
    n__++;
    fprintf(stderr, "[r8] SRAM write 0x%08x <= 0x%08x\n",
            (unsigned)(0xBFE00000u + addr), (unsigned)val);
  }
}

static const MemoryRegionOps r8_sramp_ops = {
    .read = r8_sramp_read,
    .write = r8_sramp_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* R8_PROBE2241: probe khoi MMIO 0xD2241000 / 0xD2241580 (init_task khoi tao) */
static MemoryRegion r8_p2241_r;

static uint64_t r8_p2241_rd(void *o, hwaddr a, unsigned sz) {
  static int n__;

  (void)o;
  (void)sz;
  if (n__ < 60) {
    n__++;
    fprintf(stderr, "[r8] 2241 RD 0x%08x\n", (unsigned)(0xD2241000u + a));
  }

  return 0;
}

static void r8_p2241_wr(void *o, hwaddr a, uint64_t v, unsigned sz) {
  static int n__;

  (void)o;
  (void)sz;
  if (n__ < 60) {
    n__++;
    fprintf(stderr, "[r8] 2241 WR 0x%08x <= 0x%08x\n",
            (unsigned)(0xD2241000u + a), (unsigned)v);
  }
}

static const MemoryRegionOps r8_p2241_ops = {
    .read = r8_p2241_rd,
    .write = r8_p2241_wr,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* R8_HWTIMER: Hardware Timer CPU0 @ 0xD2300000 (0x0502544 dung +0x0C lam
 * counter) */
static MemoryRegion r8_hwt_mr;
static uint32_t r8_hwt_ch[8][5]; /* enable,target,irq_en,status */

static uint64_t r8_hwt_read(void *o, hwaddr a, unsigned sz) {
  (void)o;
  (void)sz;
  if ((a & 0xFFF) == 0x00C) {
    return (uint32_t)qemu_clock_get_us(QEMU_CLOCK_VIRTUAL);
  }
  if ((a & 0xFFF) >= 0x240) {
    unsigned off = (a & 0xFFF) - 0x240;
    unsigned ch = off / 0x40, r = (off % 0x40) / 4;

    if (ch < 8 && r < 5) {
      return r8_hwt_ch[ch][r];
    }
  }

  return 0;
}

static void r8_hwt_write(void *o, hwaddr a, uint64_t v, unsigned sz) {
  (void)o;
  (void)sz;
  if ((a & 0xFFF) >= 0x240) {
    unsigned off = (a & 0xFFF) - 0x240;
    unsigned ch = off / 0x40, r = (off % 0x40) / 4;

    if (ch < 8 && r < 5) {
      static int n__;

      r8_hwt_ch[ch][r] = (uint32_t)v;
      if (n__ < 20) {
        n__++;
        fprintf(stderr, "[r8] HWT ch%u reg%u <= 0x%08x (target=%u)\n", ch, r,
                (unsigned)v, r8_hwt_ch[ch][1]);
      }
    }
  }
}

static const MemoryRegionOps r8_hwt_ops = {
    .read = r8_hwt_read,
    .write = r8_hwt_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* R8_MEMIF_MASK: cac khoi MEMIF mask (bang 0xE0F39FD4).
 * MemifMask.c:393 assert vi [+0x104] doc ve 0 -> unit = 1 byte
 * -> ceil(bytes/1) > 255. Tra 0x0F (unit = 32 KB) de het assert. */
static MemoryRegion r8_mask_a, r8_mask_b, r8_mask_c, r8_mask_d, r8_mask_e;

static uint64_t r8_mask_read(void *o, hwaddr a, unsigned sz) {
  (void)o;
  (void)sz;
  if ((a & 0xFFF) == 0x104) {
    return 0x0F;
  }
  /* R8_B780: helper 0xE0923494 tra 1 khi bit1 cua [base+0x780] duoc set */
  if ((a & 0xFFF) == 0x780) {
    return 0x02;
  }

  return 0;
}

static void r8_mask_write(void *o, hwaddr a, uint64_t v, unsigned sz) {
  (void)o;
  (void)a;
  (void)v;
  (void)sz;
}

static const MemoryRegionOps r8_mask_ops = {
    .read = r8_mask_read,
    .write = r8_mask_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

static MemoryRegion r8_ximr_mr;

static uint64_t r8_ximr_read(void *opaque, hwaddr addr, unsigned size) {
  (void)opaque;
  (void)addr;
  (void)size;

  return 0;
}

static void r8_ximr_write(void *opaque, hwaddr addr, uint64_t val,
                          unsigned size) {
  static int n__;

  (void)opaque;
  (void)size;
  if (n__ < 40) {
    n__++;
    fprintf(stderr, "[r8] XIMR write 0x%08x <= 0x%08x\n", (unsigned)addr,
            (unsigned)val);
  }
}

static const MemoryRegionOps r8_ximr_ops = {
    .read = r8_ximr_read,
    .write = r8_ximr_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

static MemoryRegion r8_memif_mr;

/* R8_MEMIF_RW: luu gia tri ghi de doc lai dung (MemifMask.c:393 assert vi lech)
 */
static uint32_t r8_memif_cur[12] = {
    0x00000001, 0x10000001, 0x00000002, 0x10000002, 0x00000001, 0x10000001,
    0x00000002, 0x10000002, 0x20000001, 0x30000001, 0x20000002, 0x30000002,
};

static uint64_t r8_memif_read(void *opaque, hwaddr addr, unsigned size) {
  (void)opaque;
  (void)size;
  unsigned w = addr >> 2;

  return w < 12 ? r8_memif_cur[w] : 0;
}

static void r8_memif_write(void *opaque, hwaddr addr, uint64_t val,
                           unsigned size) {
  (void)opaque;
  (void)size;
  {
    unsigned w = addr >> 2;

    if (w < 12) {
      r8_memif_cur[w] = (uint32_t)val;
    }
  }
}

static const MemoryRegionOps r8_memif_ops = {
    .read = r8_memif_read,
    .write = r8_memif_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* R8_RAW_LV: minimal EDMAC ch8 + pack unit model for the raw_lv harness (T6).
 * ch8 is at 0xd2430200 (block 0xd243xxxx, slot 3); pack control is at
 * 0xd24315f4 (unit 0xa +0x34, default 0x21 = 14 bpp). Mem1WritePath programs
 * xb / yb (yn = 0) and the destination address; r8_raw_lv_tick feeds frames. */
static MemoryRegion r8_rawlvedmac_mr;
static uint32_t r8_rawlvedmac_addr = 0x30000000;
static uint32_t r8_rawlvedmac_region = 0x22;
static uint32_t r8_rawlvedmac_xb = 3612;   /* 2064 px * 14 bpp / 8 */
static uint32_t r8_rawlvedmac_yb = 687;    /* lines - 1 -> 688 lines */
static uint32_t r8_rawlvedmac_yn = 0;      /* Mem1WritePath leaves yn = 0 */
static uint32_t r8_rawlv_pack_ctrl = 0x21; /* 0x21=14b, 0x11=12b, 0x01=10b */

static uint64_t r8_rawlvedmac_read(void *opaque, hwaddr addr, unsigned size) {
  (void)opaque;
  (void)size;
  if (addr == 0x15f4) {
    return r8_rawlv_pack_ctrl;
  }
  if (addr >= 0x200 && addr < 0x300) {
    uint32_t off = (uint32_t)addr - 0x200;

    switch (off) {
    case 0x48: return r8_rawlvedmac_xb;
    case 0x4c: return r8_rawlvedmac_yb;
    case 0x54: return r8_rawlvedmac_yn;
    case 0xa0: return r8_rawlvedmac_region;
    case 0xa4: return r8_rawlvedmac_addr;
    default: return 0;
    }
  }
  return 0;
}

static void r8_rawlvedmac_write(void *opaque, hwaddr addr, uint64_t val,
                                unsigned size) {
  (void)opaque;
  (void)size;
  if (addr == 0x15f4) {
    r8_rawlv_pack_ctrl = (uint32_t)val;
    return;
  }
  if (addr >= 0x200 && addr < 0x300) {
    uint32_t off = (uint32_t)addr - 0x200;

    switch (off) {
    case 0x48: r8_rawlvedmac_xb = (uint32_t)val; break;
    case 0x4c: r8_rawlvedmac_yb = (uint32_t)val; break;
    case 0x54: r8_rawlvedmac_yn = (uint32_t)val; break;
    case 0xa0: r8_rawlvedmac_region = (uint32_t)val; break;
    case 0xa4: r8_rawlvedmac_addr = (uint32_t)val; break;
    default: break;
    }
  }
}

static const MemoryRegionOps r8_rawlvedmac_ops = {
    .read = r8_rawlvedmac_read,
    .write = r8_rawlvedmac_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

static MemoryRegion r8_ram_alias;
static R8GicState *r8_gic_global; /* de cac ham som truy cap GIC */

static inline bool r8_gic_pending(R8GicState *g, int irq, int cpu) {
  if (irq < 16) {
    return (g->sgi_pending[cpu] & (1u << irq)) != 0;
  }
  return (g->pending[irq / 32] & (1u << (irq % 32))) != 0;
}

static int r8_gic_cur_cpu(void) {
  if (current_cpu) {
    return current_cpu->cpu_index & (R8_GIC_NUM_CPUS - 1);
  }
  return 0;
}

static void r8_gic_update_irqs(R8GicState *g);

static void r8_init_canon_mmu(CPUState *cs, uint32_t ttbr0) {
  CPUARMState *env = &ARM_CPU(cs)->env;

  env->cp15.dacr_ns = 0x55555555u;
  env->cp15.dacr_s = 0x55555555u;
  env->cp15.ttbr0_el[1] = ttbr0;
  env->cp15.ttbr1_el[1] = 0xE0000000u;
  env->cp15.tcr_el[1].raw_tcr = 7u;
  env->cp15.tcr_el[1].mask = ~(((uint32_t)0xffffffffu) >> 7);
  env->cp15.tcr_el[1].base_mask = ~((uint32_t)0x3fffu >> 7);
  env->cp15.sctlr_el[1] |= (1u << 0) | (1u << 30); /* M=1, TE=1 */
  tlb_flush(cs);
}

static void r8_release_core1(R8GicState *g) {
  if (g->core1_released || !g->cpu[1]) {
    return;
  }
  if (getenv("R8_NO_CORE1")) {
    if (!g->core1_released) {
      fprintf(stderr, "[r8] R8_NO_CORE1 set -> khong release core1\n");
    }
    g->core1_released = true;
    return;
  }
  g->core1_released = true;

  CPUState *cs = g->cpu[1];
  ARMCPU *cpu = ARM_CPU(cs);

  fprintf(stderr, "[r8] GIC SGI12 -> releasing core1 (entry=0x%08x)\n",
          (unsigned)r8_entry);
  /* Giu DUNG thu tu cua r6.c (ban tham chieu): cpu_reset() truoc, roi moi
   * set PC. Bo cpu_reset() tung lam CPU1 chay tu 0x0. */
  cpu_reset(cs);
  cpu_set_pc(cs, r8_entry);
  cpu->env.regs[13] = 0x2000; /* SP (entry also sets it + VBAR) */
  cpu->env.pstate &= ~(PSTATE_I | PSTATE_A | PSTATE_F);
  if (getenv("R8_ML_XCM")) {
    r8_init_canon_mmu(cs, 0xE0004880u);
  }
  cs->halted = 0;
  cpu->power_state = PSCI_ON;
  qemu_cpu_kick(cs);
}

/* IAR: return the lowest-numbered pending+enabled IRQ for the calling CPU. */
static uint32_t r8_gic_iar(R8GicState *g) {
  int cpu = 0;

  if (current_cpu) {
    cpu = current_cpu->cpu_index & (R8_GIC_NUM_CPUS - 1);
  }
  for (int irq = 0; irq < R8_GIC_NUM_IRQ; irq++) {
    if (!r8_gic_pending(g, irq, cpu)) {
      continue;
    }
    /*
     * SGI (0..15) coi nhu luon duoc enable: firmware khong set ISENABLER cho
     * SGI, nen truoc day SGI 11 khong bao gio duoc giao (TRACE=0 o vector).
     */
    if (irq >= 16 && !(g->enabled[irq / 32] & (1u << (irq % 32)))) {
      continue;
    }
    /* R8_NO_ACTIVE: khong dat active -> dam bao IRQ duoc giao lai
     * (firmware co the EOI bang sub_intid khac 32 -> active 32 ket). */
    if (!getenv("R8_NO_ACTIVE")) {
      g->active[irq / 32] |= (1u << (irq % 32));
    }
    /*
     * Edge-triggered: phai xoa pending khi acknowledge. Neu khong, IRQ
     * van pending sau EOIR -> CPU tai nhap vo han -> tran stack -> panic
     * (dung hien tuong thay khi bom IRQ 32 moi 1ms).
     */
    if (irq < 16) {
      if (getenv("R8_T2LOG")) {
        static int ial__;

        if (ial__ < 12) {
          ial__++;
          fprintf(stderr, "[r8] IAR ack irq=%d t=%lld\n", irq,
                  (long long)qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL));
        }
      }
      g->sgi_pending[cpu] &= ~(1u << irq);
    } else {
      g->pending[irq / 32] &= ~(1u << (irq % 32));
    }
    {
      static int iarl__;

      if (iarl__ < 20) {
        iarl__++;
        fprintf(stderr, "[r8] IARLOG: -> %d (cpu%d)\n", irq, cpu);
      }
    }
    return (uint32_t)irq;
  }
  return 1023; /* no pending interrupt */
}

static void r8_gic_eoir(R8GicState *g, uint32_t intid) {
  if (intid < R8_GIC_NUM_IRQ) {
    g->active[intid / 32] &= ~(1u << (intid % 32));
  }
  r8_gic_update_irqs(g);
}

static void r8_gic_sgir(R8GicState *g, uint32_t val) {
  uint32_t targetlist = (val >> 16) & 0xFFFF;
  uint32_t intid = val & 0x3FF;

  for (int cpu = 0; cpu < R8_GIC_NUM_CPUS; cpu++) {
    if (!(targetlist & (1u << cpu))) {
      continue;
    }
    if (intid == 12 && cpu == 1 && !g->core1_released && g->cpu[1] &&
        g->cpu[1]->halted) {
      /* R8_SGI12_FIX: chi NUOT SGI12 o lan dau (dung de release core 1).
       * Sau khi core 1 da chay, SGI 12 la RPC/GIC_suspend that su ->
       * phai giao cho CPU1, neu khong CPU1 se khong bao gio nhan duoc. */
      r8_release_core1(g);
      continue;
    }
    if (intid < 16) {
      g->sgi_pending[cpu] |= (1u << intid);
    }
  }
  r8_gic_update_irqs(g);
}

static void r8_gic_update_irqs(R8GicState *g) {
  for (int cpu = 0; cpu < R8_GIC_NUM_CPUS; cpu++) {
    bool has = false;
    for (int irq = 0; irq < R8_GIC_NUM_IRQ && !has; irq++) {
      if (!r8_gic_pending(g, irq, cpu)) {
        continue;
      }
      if (irq < 16) {
        /* SGI: da duoc chon dich trong sgi_pending[] */
        has = true;
        continue;
      }
      if (!(g->enabled[irq / 32] & (1u << (irq % 32)))) {
        continue;
      }
      /* R8_GIC_TARGET: ITARGETSR quyet dinh core nao nhan IRQ.
       * Truoc day moi IRQ duoc giao cho CA HAI core -> core1 chay
       * handler IRQ khong danh cho no, giu spinlock va lam core0
       * timeout (DryOS panic module 6). target==0 => chi core0. */
      {
        uint8_t t__ = g->target[irq];

        if (t__ == 0 ? (cpu != 0) : !(t__ & (1u << cpu))) {
          continue;
        }
      }
      has = true;
    }
    if (g->nirq[cpu]) {
      qemu_set_irq(g->nirq[cpu], has ? 1 : 0);
    }
  }
}

static uint64_t r8_gic_read32(void *opaque, hwaddr addr) {
  R8GicState *g = opaque;
  addr &= (R8_GIC_SIZE - 1);

  if (addr == 0x100) {
    return g->ctr[r8_gic_cur_cpu()] & 1;
  }
  if (addr == 0x104) {
    return g->pmr[r8_gic_cur_cpu()] & 0xFF;
  }
  if (addr == 0x10C) {
    return r8_gic_iar(g);
  }
  if (addr == 0x110) {
    return 0; /* EOIR read */
  }
  if (addr == 0x1000) {
    return g->dctr & 1;
  }
  if (addr >= 0x1100 && addr < 0x1100 + (R8_GIC_NUM_IRQ / 32) * 4) {
    static int force_zero = -1;
    if (force_zero < 0) {
      force_zero = getenv("R8_GIC_EN_READ0") ? 1 : 0;
    }
    if (force_zero) {
      return 0; /* thi nghiem: luon bao "chua enable" */
    }
    return g->enabled[(addr - 0x1100) / 4]; /* ISENABLER (DIGIC X: 0x1100) */
  }
  if (addr >= 0x1200 && addr < 0x1200 + (R8_GIC_NUM_IRQ / 32) * 4) {
    return g->pending[(addr - 0x1200) / 4]; /* ICPENDR */
  }
  if (addr >= 0x1400 && addr < 0x1400 + R8_GIC_NUM_IRQ) {
    /* IPRIORITYR: 1 byte / IRQ. Tra ve nhom 4 byte quanh dia chi. */
    uint32_t base = (addr - 0x1400) & ~3u;

    if (base + 4 <= R8_GIC_NUM_IRQ) {
      return (uint32_t)g->priority[base] |
             ((uint32_t)g->priority[base + 1] << 8) |
             ((uint32_t)g->priority[base + 2] << 16) |
             ((uint32_t)g->priority[base + 3] << 24);
    }
    return 0;
  }
  if (addr >= 0x1180 && addr < 0x1180 + (R8_GIC_NUM_IRQ / 32) * 4) {
    return g->enabled[(addr - 0x1180) / 4]; /* ICENABLER read */
  }
  if (addr >= 0x1800 && addr < 0x1800 + R8_GIC_NUM_IRQ) {
    /* ITARGETSR: 1 byte / IRQ. Tra ve nhom 4 byte quanh dia chi,
     * KHONG mask &3 (mask se xoa lane 1..3 -> IRQ 33.. luon doc ra 0). */
    uint32_t base = (addr - 0x1800) & ~3u;

    if (base + 4 <= R8_GIC_NUM_IRQ) {
      return (uint32_t)g->target[base] | ((uint32_t)g->target[base + 1] << 8) |
             ((uint32_t)g->target[base + 2] << 16) |
             ((uint32_t)g->target[base + 3] << 24);
    }
    return 0;
  }
  if (addr >= 0x1C00) {
    return 0; /* ICFGR: edge-triggered */
  }
  return 0;
}

static void r8_gic_write(void *opaque, hwaddr addr, uint64_t val,
                         unsigned size) {
  R8GicState *g = opaque;
  uint32_t lane = addr & 3;
  /* Firmware ghi ITARGETSR/ISENABLER bang tung byte -> mo rong ra word */
  uint32_t w =
      (size >= 4) ? (uint32_t)val : (((uint32_t)val & 0xFFu) << (lane * 8));

  addr &= (R8_GIC_SIZE - 1);

  /* Thi nghiem: bo qua tung loai ghi de khoanh vung nguon panic */
  if (getenv("R8_GIC_NO_CTR") && addr == 0x100) {
    return;
  }
  if (getenv("R8_GIC_NO_EN") && addr >= 0x1180 && addr < 0x1180 + 32) {
    return;
  }
  if (getenv("R8_GIC_NO_PEND") && addr >= 0x1420 && addr < 0x1440) {
    return;
  }

  if (addr == 0x100) {
    g->ctr[r8_gic_cur_cpu()] = val & 1;
    r8_gic_update_irqs(g);
  } else if (addr == 0x104) {
    g->pmr[r8_gic_cur_cpu()] = val & 0xFF;
    r8_gic_update_irqs(g);
  } else if (addr == 0x110) {
    r8_gic_eoir(g, (uint32_t)val);
  } else if (addr == 0x1000) {
    g->dctr = val & 1;
    r8_gic_update_irqs(g);
  } else if (addr >= 0x1100 && addr < 0x1100 + (R8_GIC_NUM_IRQ / 32) * 4) {
    g->enabled[(addr - 0x1100) / 4] |= w; /* ISENABLER (DIGIC X: 0x1100) */
    r8_gic_update_irqs(g);
  } else if (addr >= 0x1180 && addr < 0x1180 + (R8_GIC_NUM_IRQ / 32) * 4) {
    g->enabled[(addr - 0x1180) / 4] &= ~w; /* clear enable */
    r8_gic_update_irqs(g);
  } else if (addr >= 0x1200 && addr < 0x1200 + (R8_GIC_NUM_IRQ / 32) * 4) {
    g->pending[(addr - 0x1200) / 4] &= ~w; /* ICPENDR */
    r8_gic_update_irqs(g);
  } else if (addr >= 0x1400 && addr < 0x1400 + R8_GIC_NUM_IRQ) {
    g->priority[addr - 0x1400] = (uint8_t)(val & 0xFF); /* IPRIORITYR */
  } else if (addr >= 0x1800 && addr < 0x1800 + R8_GIC_NUM_IRQ) {
    g->target[addr - 0x1800] =
        (uint8_t)(val & 0xFF); /* ITARGETSR: 1 byte/IRQ */
    r8_gic_update_irqs(g);
  } else if (addr >= 0x1C00 && addr < 0x1C00 + (R8_GIC_NUM_IRQ / 16) * 8) {
    /* ICFGR: treat everything as edge-triggered; ignore. */
  } else if (addr == 0x1F00) {
    {
      static int n__;

      if (n__ < 20) {
        n__++;
        fprintf(stderr, "[r8] SGIR <= 0x%08x (INTID=%u target=0x%04x)\n",
                (unsigned)val, (unsigned)(val & 0x3FF),
                (unsigned)((val >> 16) & 0xFFFF));
      }
    }
    r8_gic_sgir(g, (uint32_t)val);
  }
}

static uint64_t r8_gic_read(void *opaque, hwaddr addr, unsigned size) {
  uint32_t v = (uint32_t)r8_gic_read32(opaque, addr);

  if (size >= 4) {
    return v;
  }
  /* truy cap 1-2 byte: tra dung lane */
  return (v >> ((addr & 3) * 8)) & 0xFF;
}

static const MemoryRegionOps r8_gic_ops = {
    .read = r8_gic_read,
    .write = r8_gic_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid =
        {
            .min_access_size = 1,
            .max_access_size = 4,
        },
};

/*
 * =========================================================================
 * Logging MMIO stubs
 * =========================================================================
 */
typedef struct R8ReadWindow {
  uint32_t base;
  uint32_t size;
  uint32_t value;
} R8ReadWindow;

typedef struct R8StubInfo {
  const char *name;
  hwaddr base;
  uint32_t count[16];  /* (offset >> 2) & 15 : access counts per slot */
  bool wake_secondary; /* power block: 0x4FA0 releases core 2 */
  CPUState *secondary; /* CPU to release */
  R8GicState *gic;     /* for core-1 release on mailbox write */
  R8ReadWindow win[4]; /* read windows (win[0].size == 0 => none) */
} R8StubInfo;

/*
 * R8 command mailbox @ 0xC1200000 (giai ma tu 0xE000F1DC).
 *   +0xD00 : busy flag - firmware poll trong khi == 1
 *   +0xD08 : command word = (0xA0 | ch<<8) << 16
 *   +0xD0C : argument
 *   +0xD04 : kick (ghi 0)
 *   +0x020 : status (ghi 1/2/4 tu 0xE0217ADD)
 * Day KHONG phai copy engine - la mailbox gui lenh xuong sub-system.
 */
#define R8_C120_BASE 0xC1200000u
#define R8_C120_SIZE 0x2000u

static uint32_t r8_c120_busy;
static uint32_t r8_c120_cmd;
static uint32_t r8_c120_arg;
static uint32_t r8_c120_st20;
static int r8_c120_logged;

static uint64_t r8_c120_read(void *opaque, hwaddr addr, unsigned size) {
  uint32_t off = (uint32_t)(R8_C120_BASE + addr) - R8_C120_BASE;

  (void)opaque;
  (void)size;
  switch (off) {
  case 0x000:
    return r8_c120_busy; /* 0 = idle */
  case 0x020:
    return r8_c120_st20;
  case 0x0D00:
    r8_c120_busy = 0;
    return 0;
  case 0x0D04:
    return 0;
  case 0x0D08:
    return r8_c120_cmd;
  case 0x0D0C:
    return r8_c120_arg;
  default:
    return 0;
  }
}

static void r8_c120_write(void *opaque, hwaddr addr, uint64_t val,
                          unsigned size) {
  uint32_t off = (uint32_t)(R8_C120_BASE + addr) - R8_C120_BASE;

  (void)opaque;
  (void)size;
  switch (off) {
  case 0x020:
    r8_c120_st20 = (uint32_t)val;
    break;
  case 0x0D08:
    r8_c120_cmd = (uint32_t)val;
    break;
  case 0x0D0C:
    r8_c120_arg = (uint32_t)val;
    break;
  case 0x0D04:
    /* kick: hoan tat ngay, bao idle */
    if (r8_c120_logged < 16) {
      r8_c120_logged++;
      fprintf(stderr, "[r8] C120 cmd=0x%08x arg=0x%08x (ch=%u)\n", r8_c120_cmd,
              r8_c120_arg, (r8_c120_cmd >> 24) & 0xFF);
    }
    r8_c120_busy = 0;
    break;
  default:
    break;
  }
}

static const MemoryRegionOps r8_c120_ops = {
    .read = r8_c120_read,
    .write = r8_c120_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static MemoryRegion r8_c120_mr;

/* ------------------------------------------------------------------
 * Clean host-directory SD card FIO peripheral (R8_SD_DIR @ 0xD0090000).
 * Serves read-only FAT32-like paths from A:/ (mapped to R8_SD_DIR).
 * ------------------------------------------------------------------ */
#define R8_SD_BASE 0xD0090000u
#define R8_SD_SIZE 0x100u
#define R8_SD_MAXFD 32
#define R8_SD_MAXDIR 16

static uint32_t r8_sd_args[5];
static uint32_t r8_sd_ret_lo;
static uint32_t r8_sd_ret_hi;
static int r8_sd_fds[R8_SD_MAXFD];
static DIR *r8_sd_dirs[R8_SD_MAXDIR];
static char r8_sd_dir_paths[R8_SD_MAXDIR][1024];

static hwaddr r8_sd_norm(uint32_t addr) {
  if (addr >= 0x40000000u && addr < 0x80000000u) {
    return (hwaddr)(addr - 0x40000000u);
  }
  return (hwaddr)addr;
}

static void r8_sd_read_str(uint32_t guest_addr, char *out, size_t max_len) {
  hwaddr a = r8_sd_norm(guest_addr);
  size_t i;

  if (!guest_addr || max_len == 0) {
    if (max_len) {
      out[0] = '\0';
    }
    return;
  }
  for (i = 0; i + 1 < max_len; i++) {
    uint8_t c = 0;
    cpu_physical_memory_read(a + i, &c, 1);
    out[i] = (char)c;
    if (c == '\0') {
      return;
    }
  }
  out[max_len - 1] = '\0';
}

static int r8_sd_resolve(const char *guest_path, char *host_out, size_t out_sz,
                         bool strip_wildcard) {
  const char *root = getenv("R8_SD_DIR");
  char rel[512];
  char cur[1024];
  char *p, *tok, *saveptr = NULL;
  size_t len;

  if (!root || !root[0] || !guest_path) {
    return -1;
  }
  /* Drive letter handling: A: -> SD root, B:/others -> not present */
  if (guest_path[0] && guest_path[1] == ':') {
    if (guest_path[0] != 'A' && guest_path[0] != 'a') {
      return -1;
    }
    guest_path += 2;
  }
  while (*guest_path == '/' || *guest_path == '\\') {
    guest_path++;
  }
  snprintf(rel, sizeof(rel), "%s", guest_path);
  for (p = rel; *p; p++) {
    if (*p == '\\') {
      *p = '/';
    }
  }
  len = strlen(rel);
  if (strip_wildcard && len > 0 && rel[len - 1] == '*') {
    rel[--len] = '\0';
  }
  while (len > 0 && rel[len - 1] == '/') {
    rel[--len] = '\0';
  }
  snprintf(cur, sizeof(cur), "%s", root);

  for (tok = strtok_r(rel, "/", &saveptr); tok;
       tok = strtok_r(NULL, "/", &saveptr)) {
    DIR *d;
    struct dirent *de;
    bool found = false;

    if (strcmp(tok, ".") == 0 || tok[0] == '\0') {
      continue;
    }
    if (strcmp(tok, "..") == 0) {
      return -1;
    }
    d = opendir(cur);
    if (!d) {
      return -1;
    }
    while ((de = readdir(d)) != NULL) {
      if (strcasecmp(de->d_name, tok) == 0) {
        size_t clen = strlen(cur);
        snprintf(cur + clen, sizeof(cur) - clen, "/%s", de->d_name);
        found = true;
        break;
      }
    }
    closedir(d);
    if (!found) {
      return -1;
    }
  }
  snprintf(host_out, out_sz, "%s", cur);
  return 0;
}

static void r8_sd_fill_fio_file(uint32_t guest_ptr, const char *full_path,
                                const char *name, bool force_dir) {
  uint8_t buf[0xA8];
  struct stat st;
  uint16_t mode = 0x20u; /* ATTR_ARCHIVE */
  uint32_t size32 = 0;
  uint32_t ts32 = 0;

  memset(buf, 0, sizeof(buf));
  if (force_dir) {
    mode = 0x10u; /* ATTR_DIRECTORY */
  } else if (full_path && stat(full_path, &st) == 0) {
    if (S_ISDIR(st.st_mode)) {
      mode = 0x10u;
    } else {
      size32 = (uint32_t)st.st_size;
    }
    ts32 = (uint32_t)st.st_mtime;
  }
  stl_le_p(buf + 0x00, mode);
  stl_le_p(buf + 0x08, size32);
  stl_le_p(buf + 0x10, ts32);
  if (name) {
    snprintf((char *)(buf + 0x18), 0x80, "%s", name);
  }
  cpu_physical_memory_write(r8_sd_norm(guest_ptr), buf, sizeof(buf));
}

static int r8_sd_next_dirent(int idx, uint32_t guest_fio_ptr) {
  struct dirent *de;

  if (idx <= 0 || idx >= R8_SD_MAXDIR || !r8_sd_dirs[idx]) {
    return -1;
  }
  while ((de = readdir(r8_sd_dirs[idx])) != NULL) {
    char child[1280];

    if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
      continue;
    }
    snprintf(child, sizeof(child), "%s/%s", r8_sd_dir_paths[idx], de->d_name);
    r8_sd_fill_fio_file(guest_fio_ptr, child, de->d_name, false);
    return 0;
  }
  return -1;
}

/* ---- R8_PF3_SIM / R8_LV_IMAGE / R8_XPAN_NATIVE (all opt-in, default OFF) ---- */
static uint16_t *r8_pf3_lut;
static uint32_t r8_pf3_lut_n;
static int32_t r8_pf3_wbs_ba;
static int32_t r8_pf3_wbs_gm;
static int r8_pf3_dirty = 1;
static uint8_t *r8_lv_img_rgb;
static uint32_t r8_lv_img_w;
static uint32_t r8_lv_img_h;
static int r8_lv_img_tried;
static uint32_t *r8_lv_graded;
static uint32_t r8_lv_graded_px;

static int r8_pf3_parse_flut(const uint8_t *buf, uint32_t len) {
  uint16_t n;
  uint32_t need;

  if (len < 8u || memcmp(buf, "FLUT", 4) != 0) {
    return 0;
  }
  n = lduw_le_p(buf + 4);
  if (n < 2u || n > 65u) {
    return 0;
  }
  need = 8u + (uint32_t)n * n * n * 6u;
  if (len < need) {
    return 0;
  }
  g_free(r8_pf3_lut);
  r8_pf3_lut = g_malloc((size_t)n * n * n * 3u * sizeof(uint16_t));
  if (!r8_pf3_lut) {
    r8_pf3_lut_n = 0;
    return 0;
  }
  for (uint32_t i = 0; i < (uint32_t)n * n * n * 3u; i++) {
    r8_pf3_lut[i] = lduw_le_p(buf + 8u + i * 2u);
  }
  r8_pf3_lut_n = n;
  r8_pf3_dirty = 1;
  return 1;
}

static int r8_pf3_parse_container(const uint8_t *buf, uint32_t len) {
  uint32_t pos = 16u;

  if (len < 64u || memcmp(buf, "PF3\0", 4) != 0) {
    return 0;
  }
  /* Scan TLV tags for Tag 0x40001070 (sRGB 33x33x33 12-bit 3D LUT = 215,628 B) */
  while (pos + 8u <= len) {
    uint32_t tag = ldl_le_p(buf + pos);
    uint32_t tlen = ldl_le_p(buf + pos + 4u);

    pos += 8u;
    if (tlen > len - pos) {
      break;
    }
    if (tag == 0x40001070u && tlen >= 33u * 33u * 33u * 6u) {
      const uint32_t n = 33u;

      g_free(r8_pf3_lut);
      r8_pf3_lut = g_malloc((size_t)n * n * n * 3u * sizeof(uint16_t));
      if (!r8_pf3_lut) {
        r8_pf3_lut_n = 0;
        return 0;
      }
      for (uint32_t i = 0; i < n * n * n * 3u; i++) {
        uint16_t v12 = lduw_le_p(buf + pos + i * 2u) & 0x0FFFu;
        r8_pf3_lut[i] = (uint16_t)((v12 << 4) | (v12 >> 8));
      }
      r8_pf3_lut_n = n;
      r8_pf3_dirty = 1;
      return 1;
    }
    pos += tlen;
  }
  return 0;
}

static void r8_pf3_on_prop_change(uint32_t prop, uint32_t addr, uint32_t len) {
  uint32_t phys = addr & ~0x40000000u;

  if (prop == 0x04010001u && phys >= 0x1000u && len >= 8u && len <= 1048576u) {
    uint8_t *buf = g_malloc(len);

    if (buf) {
      const char *fmt = "RAW";
      uint32_t magic;

      cpu_physical_memory_read(phys, buf, len);
      magic = ldl_le_p(buf);
      if (r8_pf3_parse_flut(buf, len)) {
        fmt = "FLUT";
      } else if (r8_pf3_parse_container(buf, len)) {
        fmt = "PF3_33";
      } else if (len >= 4u && lduw_le_p(buf) == 0x4041u) {
        fmt = "SLOT1";
      }
      fprintf(stderr,
              "[PF3_SIM] rx 0x04010001 len=%u magic=0x%08x format=%s lut_n=%u\n",
              len, magic, fmt, r8_pf3_lut_n);
      g_free(buf);
    }
  } else if (prop == 0x80000011u && phys >= 0x1000u && len >= 4u) {
    int32_t v = 0;

    cpu_physical_memory_read(phys, &v, 4);
    if (v > 9) {
      v = 9;
    }
    if (v < -9) {
      v = -9;
    }
    r8_pf3_wbs_ba = v;
    r8_pf3_dirty = 1;
    fprintf(stderr, "[PF3_SIM] rx PROP_WBS_BA (0x80000011) -> %d\n", v);
  } else if (prop == 0x80000010u && phys >= 0x1000u && len >= 4u) {
    int32_t v = 0;

    cpu_physical_memory_read(phys, &v, 4);
    if (v > 9) {
      v = 9;
    }
    if (v < -9) {
      v = -9;
    }
    r8_pf3_wbs_gm = v;
    r8_pf3_dirty = 1;
    fprintf(stderr, "[PF3_SIM] rx PROP_WBS_GM (0x80000010) -> %d\n", v);
  }
}

static void r8_pf3_load_lv_image(void) {
  const char *p = getenv("R8_LV_IMAGE");
  FILE *f;
  char magic[8];
  int w = 0, h = 0, maxv = 0;

  if (r8_lv_img_tried || !p || !*p) {
    return;
  }
  r8_lv_img_tried = 1;
  f = fopen(p, "rb");
  if (!f) {
    fprintf(stderr, "[PF3_SIM] R8_LV_IMAGE: cannot open %s\n", p);
    return;
  }
  if (fscanf(f, "%7s %d %d %d", magic, &w, &h, &maxv) == 4 &&
      strcmp(magic, "P6") == 0 && w > 0 && h > 0 && w <= 2048 && h <= 2048 &&
      maxv == 255) {
    fgetc(f); /* single whitespace after maxv */
    r8_lv_img_rgb = g_malloc((size_t)w * h * 3u);
    if (r8_lv_img_rgb &&
        fread(r8_lv_img_rgb, 1, (size_t)w * h * 3u, f) == (size_t)w * h * 3u) {
      r8_lv_img_w = (uint32_t)w;
      r8_lv_img_h = (uint32_t)h;
      r8_pf3_dirty = 1;
      fprintf(stderr, "[PF3_SIM] R8_LV_IMAGE: loaded %s (%ux%u)\n", p,
              r8_lv_img_w, r8_lv_img_h);
    } else {
      g_free(r8_lv_img_rgb);
      r8_lv_img_rgb = NULL;
    }
  }
  fclose(f);
}

static inline uint8_t r8_clamp_u8(int v) {
  return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static void r8_pf3_sample_lut(uint8_t r, uint8_t g, uint8_t b, uint8_t *or_,
                              uint8_t *og_, uint8_t *ob_) {
  const uint32_t n = r8_pf3_lut_n;
  float rf = (float)r * (float)(n - 1u) / 255.0f;
  float gf = (float)g * (float)(n - 1u) / 255.0f;
  float bf = (float)b * (float)(n - 1u) / 255.0f;
  uint32_t ir = (uint32_t)rf, ig = (uint32_t)gf, ib = (uint32_t)bf;
  float fr, fg, fb;
  uint32_t n2 = n * n;
  uint8_t *out[3] = {or_, og_, ob_};

  if (ir >= n - 1u) {
    ir = n - 2u;
  }
  if (ig >= n - 1u) {
    ig = n - 2u;
  }
  if (ib >= n - 1u) {
    ib = n - 2u;
  }
  fr = rf - (float)ir;
  fg = gf - (float)ig;
  fb = bf - (float)ib;
  for (int c = 0; c < 3; c++) {
    uint32_t i000 = ((ib * n2 + ig * n + ir) * 3u) + (uint32_t)c;
    uint32_t i100 = i000 + 3u;
    uint32_t i010 = i000 + n * 3u;
    uint32_t i110 = i010 + 3u;
    uint32_t i001 = i000 + n2 * 3u;
    uint32_t i101 = i001 + 3u;
    uint32_t i011 = i001 + n * 3u;
    uint32_t i111 = i011 + 3u;
    float c00 = r8_pf3_lut[i000] * (1.0f - fr) + r8_pf3_lut[i100] * fr;
    float c10 = r8_pf3_lut[i010] * (1.0f - fr) + r8_pf3_lut[i110] * fr;
    float c01 = r8_pf3_lut[i001] * (1.0f - fr) + r8_pf3_lut[i101] * fr;
    float c11 = r8_pf3_lut[i011] * (1.0f - fr) + r8_pf3_lut[i111] * fr;
    float val = (c00 * (1.0f - fg) + c10 * fg) * (1.0f - fb) +
                (c01 * (1.0f - fg) + c11 * fg) * fb;
    *out[c] = r8_clamp_u8((int)(val * 255.0f / 65535.0f + 0.5f));
  }
}

static void r8_pf3_apply_to_simg(uint32_t *simg, uint32_t dw, uint32_t dh) {
  int pf3_en = getenv("R8_PF3_SIM") != NULL;
  int xpan_en = getenv("R8_XPAN_NATIVE") != NULL;
  int bars_en = getenv("R8_XPAN_BARS") != NULL;

  if (!pf3_en && !xpan_en && !bars_en && !getenv("R8_LV_IMAGE")) {
    return;
  }
  (void)xpan_en;
  r8_pf3_load_lv_image();
  if (r8_lv_img_rgb && (pf3_en || getenv("R8_LV_IMAGE"))) {
    uint32_t need = dw * dh;

    if (r8_lv_graded_px != need) {
      g_free(r8_lv_graded);
      r8_lv_graded = g_malloc((size_t)need * 4u);
      r8_lv_graded_px = r8_lv_graded ? need : 0u;
      r8_pf3_dirty = 1;
    }
    if (r8_lv_graded && r8_pf3_dirty) {
      float gr = 1.0f + 0.025f * (float)r8_pf3_wbs_ba;
      float gg = 1.0f + 0.025f * (float)r8_pf3_wbs_gm;
      float gb = 1.0f - 0.025f * (float)r8_pf3_wbs_ba;

      r8_pf3_dirty = 0;
      for (uint32_t y = 0; y < dh; y++) {
        uint32_t sy = y * r8_lv_img_h / dh;

        for (uint32_t x = 0; x < dw; x++) {
          uint32_t sx = x * r8_lv_img_w / dw;
          const uint8_t *p =
              r8_lv_img_rgb + ((size_t)sy * r8_lv_img_w + sx) * 3u;
          uint8_t r = p[0], g = p[1], b = p[2];

          if (pf3_en && r8_pf3_lut && r8_pf3_lut_n >= 2u) {
            r8_pf3_sample_lut(r, g, b, &r, &g, &b);
          }
          if (pf3_en && (r8_pf3_wbs_ba != 0 || r8_pf3_wbs_gm != 0)) {
            r = r8_clamp_u8((int)((float)r * gr + 0.5f));
            g = r8_clamp_u8((int)((float)g * gg + 0.5f));
            b = r8_clamp_u8((int)((float)b * gb + 0.5f));
          }
          r8_lv_graded[(size_t)y * dw + x] =
              0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
        }
      }
    }
    if (r8_lv_graded) {
      memcpy(simg, r8_lv_graded, (size_t)dw * dh * 4u);
    }
  } else if (pf3_en &&
             ((r8_pf3_lut && r8_pf3_lut_n >= 2u) || r8_pf3_wbs_ba != 0 ||
              r8_pf3_wbs_gm != 0)) {
    float gr = 1.0f + 0.025f * (float)r8_pf3_wbs_ba;
    float gg = 1.0f + 0.025f * (float)r8_pf3_wbs_gm;
    float gb = 1.0f - 0.025f * (float)r8_pf3_wbs_ba;

    for (uint32_t i = 0; i < dw * dh; i++) {
      uint32_t p = simg[i];
      uint8_t r = (uint8_t)((p >> 16) & 0xFFu);
      uint8_t g = (uint8_t)((p >> 8) & 0xFFu);
      uint8_t b = (uint8_t)(p & 0xFFu);

      if (r8_pf3_lut && r8_pf3_lut_n >= 2u) {
        r8_pf3_sample_lut(r, g, b, &r, &g, &b);
      }
      if (r8_pf3_wbs_ba != 0 || r8_pf3_wbs_gm != 0) {
        r = r8_clamp_u8((int)((float)r * gr + 0.5f));
        g = r8_clamp_u8((int)((float)g * gg + 0.5f));
        b = r8_clamp_u8((int)((float)b * gb + 0.5f));
      }
      simg[i] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    }
  }
  if (bars_en) {
    /* HOST-SIDE SIMULATION ONLY (not real firmware behaviour): paint the
     * 2.71:1 (65:24) bars directly on the sensor plane, underneath Canon's
     * XCM[0] HUD. Kept separate from R8_XPAN_NATIVE so a run can prove what
     * Canon itself does.
     * active_h = dw * 24 / 65 (~266 px on 720x480 -> 107 px bar top+bottom). */
    uint32_t active_h = (dw * 24u) / 65u;
    uint32_t bar = (dh > active_h) ? ((dh - active_h) / 2u) : 0u;

    for (uint32_t y = 0; y < dh; y++) {
      if (y < bar || y >= dh - bar) {
        uint32_t *row = simg + (size_t)y * dw;
        for (uint32_t x = 0; x < dw; x++) {
          row[x] = 0xFF000000u;
        }
      }
    }
  }
}

/* Translate a 64-bit IBus address (dram_ch << 32 | bus) to a CPU physical
 * address using the fixed MEMIF windows (Ch1/Ch2 only; Ch3 has no fixed
 * window). Returns 0 when no window maps it. */
static uint32_t r8_ibus_to_phys(uint32_t dram_ch, uint32_t bus) {
  int i;

  if (dram_ch < 1 || dram_ch > 2) {
    return 0;
  }
  for (i = 0; i < 12; i++) {
    uint32_t v = r8_memif_cur[i];
    uint32_t ch = v & 7u;
    uint32_t nib = (v >> 28) & 0xFu;

    if (ch == dram_ch && nib == (bus >> 28)) {
      return ((uint32_t)i << 28) | (bus & 0x0FFFFFFFu);
    }
  }
  return 0;
}

/* R8_RAW_LV: feed the emulated ch8 stream. Mem1WritePath state at 0x16078
 * (+0x54 bpp, +0x58 width) is RAM, so keep it valid; fill the ML destination
 * buffer with a 14-bit pattern every 20 ms. This is test-harness emulation of
 * Canon's sensor state, not an ML RAM patch. */
static QEMUTimer *r8_raw_lv_timer;
static uint8_t *r8_raw_lv_frame;
static uint32_t r8_raw_lv_frame_size;

static void r8_raw_lv_tick(void *opaque) {
  uint32_t bpp = 14;
  uint32_t width = 2064;
  uint32_t lines = (r8_rawlvedmac_yb & 0x7FFFu) + 1u;
  uint32_t bytes = r8_rawlvedmac_xb * lines;
  uint32_t dram_ch;
  uint32_t phys;

  (void)opaque;

  /* Mem1WritePath state: +0x54 = bpp, +0x58 = width */
  cpu_physical_memory_write(0x00160CCu, &bpp, 4);
  cpu_physical_memory_write(0x00160D0u, &width, 4);

  /* Canon resets ch8 while probing; keep a valid default destination so
   * raw_get_default_lv_buffer() is non-NULL before ML redirects it. */
  if (!r8_rawlvedmac_region) {
    r8_rawlvedmac_region = 0x22;
  }
  if (!r8_rawlvedmac_addr) {
    r8_rawlvedmac_addr = 0x30000000;
  }

  dram_ch = r8_rawlvedmac_region & 0xFu;
  phys = r8_ibus_to_phys(dram_ch, r8_rawlvedmac_addr);

  if (phys && bytes && bytes <= (8u << 20)) {
    if (!r8_raw_lv_frame || r8_raw_lv_frame_size != bytes) {
      g_free(r8_raw_lv_frame);
      r8_raw_lv_frame = g_malloc0(bytes);
      r8_raw_lv_frame_size = bytes;
      /* 14-bit LSB-first packed pattern (4 pixels = 56 bits = 7 bytes),
       * base ~2048 (R8 black level) + mild ramp so it is verifiable. */
      for (uint32_t i = 0; i + 7 <= bytes; i += 7) {
        uint64_t p0 = (2048u + ((i / 7u) & 0x3FFu)) & 0x3FFFu;
        uint64_t p1 = (2048u + (((i / 7u) + 1u) & 0x3FFu)) & 0x3FFFu;
        uint64_t p2 = (2048u + (((i / 7u) + 2u) & 0x3FFu)) & 0x3FFFu;
        uint64_t p3 = (2048u + (((i / 7u) + 3u) & 0x3FFu)) & 0x3FFFu;
        uint64_t packed = p0 | (p1 << 14) | (p2 << 28) | (p3 << 42);
        for (int b = 0; b < 7; b++) {
          r8_raw_lv_frame[i + b] = (uint8_t)((packed >> (b * 8)) & 0xFFu);
        }
      }
    }
    cpu_physical_memory_write(r8_sd_norm(phys), r8_raw_lv_frame, bytes);
  }

  timer_mod(r8_raw_lv_timer,
            qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 20);
}

static void r8_sd_exec(uint32_t op) {
  char gpath[256];
  char hpath[1024];

  r8_sd_ret_lo = 0xFFFFFFFFu;
  r8_sd_ret_hi = 0xFFFFFFFFu;

  switch (op) {
  case 0: { /* _FIO_OpenFile(path, mode) */
    struct stat st;
    int fd, i;

    r8_sd_read_str(r8_sd_args[0], gpath, sizeof(gpath));
    if (r8_sd_resolve(gpath, hpath, sizeof(hpath), false) == 0 &&
        stat(hpath, &st) == 0 && S_ISREG(st.st_mode)) {
      fd = open(hpath, O_RDONLY);
      if (fd >= 0) {
        for (i = 1; i < R8_SD_MAXFD; i++) {
          if (r8_sd_fds[i] <= 0) {
            r8_sd_fds[i] = fd;
            r8_sd_ret_lo = (uint32_t)i;
            r8_sd_ret_hi = 0;
            return;
          }
        }
        close(fd);
      }
    }
    break;
  }
  case 1: { /* FIO_CloseFile(fd) */
    int h = (int)r8_sd_args[0];

    if (h > 0 && h < R8_SD_MAXFD && r8_sd_fds[h] > 0) {
      close(r8_sd_fds[h]);
      r8_sd_fds[h] = 0;
    }
    r8_sd_ret_lo = 0;
    r8_sd_ret_hi = 0;
    break;
  }
  case 2: { /* _FIO_ReadFile(fd, buf, count) */
    int h = (int)r8_sd_args[0];
    uint32_t gbuf = r8_sd_args[1];
    uint32_t count = r8_sd_args[2];
    uint32_t done = 0;
    uint8_t tmp[4096];

    if (h <= 0 || h >= R8_SD_MAXFD || r8_sd_fds[h] <= 0) {
      break;
    }
    while (done < count) {
      size_t chunk = count - done;
      ssize_t n;

      if (chunk > sizeof(tmp)) {
        chunk = sizeof(tmp);
      }
      n = read(r8_sd_fds[h], tmp, chunk);
      if (n < 0) {
        return;
      }
      if (n == 0) {
        break;
      }
      cpu_physical_memory_write(r8_sd_norm(gbuf) + done, tmp, (size_t)n);
      done += (uint32_t)n;
    }
    r8_sd_ret_lo = done;
    r8_sd_ret_hi = 0;
    break;
  }
  case 3: { /* FIO_SeekSkipFile(fd, pad, off_lo, off_hi, whence) */
    int h = (int)r8_sd_args[0];
    int64_t off =
        (int64_t)(((uint64_t)r8_sd_args[3] << 32) | (uint64_t)r8_sd_args[2]);
    int whence = (int)r8_sd_args[4];
    off_t pos;

    if (h <= 0 || h >= R8_SD_MAXFD || r8_sd_fds[h] <= 0) {
      break;
    }
    pos = lseek(r8_sd_fds[h], (off_t)off, whence);
    if (pos >= 0) {
      uint64_t u = (uint64_t)pos;
      r8_sd_ret_lo = (uint32_t)u;
      r8_sd_ret_hi = (uint32_t)(u >> 32);
    }
    break;
  }
  case 4: { /* _FIO_GetFileSize64(path, u64_out) */
    struct stat st;

    r8_sd_read_str(r8_sd_args[0], gpath, sizeof(gpath));
    if (r8_sd_resolve(gpath, hpath, sizeof(hpath), false) == 0 &&
        stat(hpath, &st) == 0 && S_ISREG(st.st_mode)) {
      uint64_t sz64 = (uint64_t)st.st_size;
      uint8_t raw[8];

      stq_le_p(raw, sz64);
      cpu_physical_memory_write(r8_sd_norm(r8_sd_args[1]), raw, 8);
      r8_sd_ret_lo = 0;
      r8_sd_ret_hi = 0;
    }
    break;
  }
  case 5: { /* _FIO_FindFirstEx(dirname, fio_file*) */
    struct stat st;
    int i;

    r8_sd_read_str(r8_sd_args[0], gpath, sizeof(gpath));
    if (r8_sd_resolve(gpath, hpath, sizeof(hpath), true) == 0 &&
        stat(hpath, &st) == 0 && S_ISDIR(st.st_mode)) {
      DIR *d = opendir(hpath);
      if (d) {
        for (i = 1; i < R8_SD_MAXDIR; i++) {
          if (!r8_sd_dirs[i]) {
            r8_sd_dirs[i] = d;
            snprintf(r8_sd_dir_paths[i], sizeof(r8_sd_dir_paths[i]), "%s",
                     hpath);
            if (r8_sd_next_dirent(i, r8_sd_args[1]) < 0) {
              /* Empty directory still exists for is_dir(). */
              r8_sd_fill_fio_file(r8_sd_args[1], NULL, ".", true);
            }
            /* Return even handle (bit0=0 => !IS_ERROR(dirent)). */
            r8_sd_ret_lo = (uint32_t)(0x100 + i * 2);
            r8_sd_ret_hi = 0;
            return;
          }
        }
        closedir(d);
      }
    }
    break;
  }
  case 6: { /* _FIO_FindNextEx(dirent, fio_file*) */
    uint32_t h = r8_sd_args[0];

    if (h >= 0x100u && (h & 1u) == 0) {
      int idx = (int)((h - 0x100u) >> 1);
      if (r8_sd_next_dirent(idx, r8_sd_args[1]) == 0) {
        r8_sd_ret_lo = 0;
        r8_sd_ret_hi = 0;
        return;
      }
    }
    r8_sd_ret_lo = 0xFFFFFFFFu;
    r8_sd_ret_hi = 0;
    break;
  }
  case 7: { /* FIO_FindClose(dirent) */
    uint32_t h = r8_sd_args[0];

    if (h >= 0x100u && (h & 1u) == 0) {
      int idx = (int)((h - 0x100u) >> 1);
      if (idx > 0 && idx < R8_SD_MAXDIR && r8_sd_dirs[idx]) {
        closedir(r8_sd_dirs[idx]);
        r8_sd_dirs[idx] = NULL;
        r8_sd_dir_paths[idx][0] = '\0';
      }
    }
    r8_sd_ret_lo = 0;
    r8_sd_ret_hi = 0;
    break;
  }
  case 8: { /* _FIO_CreateFile(path)
             * ML creates ML/MODULES/LOADING.LCK before it loads any module and
             * SKIPS module loading when that file cannot be created.  The host
             * directory used to be read-only, so no .mo module ever loaded in
             * the emulator.  Implement real create/write here.
             *
             * r8_sd_resolve() requires every component to already exist, so the
             * parent directory is resolved and the new file name appended. */
    int fd, i;
    char dir[256];
    char full[1024];
    const char *name, *sep;

    r8_sd_read_str(r8_sd_args[0], gpath, sizeof(gpath));
    sep = strrchr(gpath, '/');
    if (!sep) {
      sep = strrchr(gpath, '\\');
    }
    if (!sep || !sep[1]) {
      break;
    }
    name = sep + 1;
    snprintf(dir, sizeof(dir), "%.*s", (int)(sep - gpath), gpath);
    if (r8_sd_resolve(dir, hpath, sizeof(hpath), false) != 0) {
      break;
    }
    snprintf(full, sizeof(full), "%s/%s", hpath, name);
    fd = open(full, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
      for (i = 1; i < R8_SD_MAXFD; i++) {
        if (r8_sd_fds[i] <= 0) {
          r8_sd_fds[i] = fd;
          r8_sd_ret_lo = (uint32_t)i;
          r8_sd_ret_hi = 0;
          return;
        }
      }
      close(fd);
    }
    break;
  }
  case 9: { /* _FIO_WriteFile(fd, buf, len) */
    int h = (int)r8_sd_args[0];
    uint32_t gbuf = r8_sd_args[1];
    uint32_t len = r8_sd_args[2];
    uint32_t done = 0;

    if (h <= 0 || h >= R8_SD_MAXFD || r8_sd_fds[h] <= 0) {
      break;
    }
    while (done < len) {
      uint8_t tmp[4096];
      uint32_t chunk = len - done;
      ssize_t n;

      if (chunk > sizeof(tmp)) {
        chunk = sizeof(tmp);
      }
      cpu_physical_memory_read(r8_sd_norm(gbuf) + done, tmp, chunk);
      n = write(r8_sd_fds[h], tmp, chunk);
      if (n <= 0) {
        break;
      }
      done += (uint32_t)n;
    }
    r8_sd_ret_lo = done;
    r8_sd_ret_hi = 0;
    break;
  }
  case 11: { /* FIO_WriteFileIBus(fd, u64 ibus, size) — ARM EABI: r0, pad, r2, r3, [sp] */
    int h = (int)r8_sd_args[0];
    uint32_t ilo = r8_sd_args[2];
    uint32_t ihi = r8_sd_args[3];
    uint32_t len = r8_sd_args[4];
    uint32_t done = 0;
    uint32_t phys = r8_ibus_to_phys(ihi, ilo);

    if (h <= 0 || h >= R8_SD_MAXFD || r8_sd_fds[h] <= 0) {
      break;
    }
    if (!phys) {
      fprintf(stderr, "[r8] IBUS_WRITE unsupported: %u:%08x len=%u\n",
              (unsigned)ihi, (unsigned)ilo, (unsigned)len);
      break;
    }
    while (done < len) {
      uint8_t tmp[4096];
      uint32_t chunk = len - done;
      ssize_t n;

      if (chunk > sizeof(tmp)) {
        chunk = sizeof(tmp);
      }
      cpu_physical_memory_read(r8_sd_norm(phys) + done, tmp, chunk);
      n = write(r8_sd_fds[h], tmp, chunk);
      if (n <= 0) {
        break;
      }
      done += (uint32_t)n;
    }
    r8_sd_ret_lo = done;
    r8_sd_ret_hi = 0;
    break;
  }
  case 12: { /* FIO_ReadFileIBus(fd, u64 ibus, size) — ARM EABI: r0, pad, r2, r3, [sp] */
    int h = (int)r8_sd_args[0];
    uint32_t ilo = r8_sd_args[2];
    uint32_t ihi = r8_sd_args[3];
    uint32_t len = r8_sd_args[4];
    uint32_t done = 0;
    uint32_t phys = r8_ibus_to_phys(ihi, ilo);

    if (h <= 0 || h >= R8_SD_MAXFD || r8_sd_fds[h] <= 0) {
      break;
    }
    if (!phys) {
      fprintf(stderr, "[r8] IBUS_READ unsupported: %u:%08x len=%u\n",
              (unsigned)ihi, (unsigned)ilo, (unsigned)len);
      break;
    }
    while (done < len) {
      uint8_t tmp[4096];
      uint32_t chunk = len - done;
      ssize_t n;

      if (chunk > sizeof(tmp)) {
        chunk = sizeof(tmp);
      }
      n = read(r8_sd_fds[h], tmp, chunk);
      if (n < 0) {
        return;
      }
      if (n == 0) {
        break;
      }
      cpu_physical_memory_write(r8_sd_norm(phys) + done, tmp, (size_t)n);
      done += (uint32_t)n;
    }
    r8_sd_ret_lo = done;
    r8_sd_ret_hi = 0;
    break;
  }
  case 10: /* R8_PF3_SIM: non-invasive tap on _prop_request_change */
    r8_pf3_on_prop_change(r8_sd_args[0], r8_sd_args[1], r8_sd_args[2]);
    r8_sd_ret_lo = 0;
    r8_sd_ret_hi = 0;
    break;
  default:
    break;
  }
}

static uint64_t r8_sd_read(void *opaque, hwaddr addr, unsigned size) {
  (void)opaque;
  (void)size;
  if (addr == 0x00) {
    return r8_sd_ret_lo;
  }
  if (addr == 0x14) {
    return r8_sd_ret_hi;
  }
  return 0;
}

static void r8_sd_write(void *opaque, hwaddr addr, uint64_t val,
                        unsigned size) {
  (void)opaque;
  (void)size;
  if (addr == 0x00) {
    r8_sd_exec((uint32_t)val);
  } else if (addr >= 0x04 && addr <= 0x14 && (addr & 3u) == 0) {
    r8_sd_args[(addr - 0x04) >> 2] = (uint32_t)val;
  }
}

static const MemoryRegionOps r8_sd_ops = {
    .read = r8_sd_read,
    .write = r8_sd_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static MemoryRegion r8_sd_mr;

/*
 * AUDIO_SNIFF: capture the PCM that Canon's AudioSE engine is asked to play.
 *
 * The player (0xE02E2358) writes a 3-word descriptor to 0xD8000670
 * (pointer, length, format) and then a trigger word to 0xD80004BC.  The R8
 * model has no audio device: all of 0xBF000000-0xDEFFFFFF is a logging stub,
 * so nothing is audible.  With R8_AUDIO_SNIFF=<file.wav> we follow those
 * writes, copy the guest PCM into a host WAV file and log each transfer.
 * This verifies that a module really feeds the expected samples to the engine
 * (the hardware speaker itself still needs a real camera).
 */
static struct {
  uint32_t desc[3];
  uint32_t spk_ptr, spk_len;
  FILE *f;
  int init;
  uint32_t total;
  int transfers;
} r8_sniff;

#define R8_SNIFF_DESC 0xD8000670u
#define R8_SNIFF_TRIG 0xD80004BCu
/* Real speaker PCM DAC block used by AudioSE_PlayPCM (0xE02C63BC): the
 * controller object at 0xD8800000 receives pcm_ptr at +0x30 and pcm_len at
 * +0x34, and bit 3 of +0x1C enables playback. */
#define R8_SNIFF_SPK   0xD8800000u
/* Read-back store for the audio controller block: the model has no audio
 * device, so without this every register reads 0 and the driver cannot be
 * inspected. Enabled together with R8_AUDIO_SNIFF. */
static uint32_t r8_spk_regs[0x100 / 4];
#define R8_SNIFF_SPK_CTL  0x1Cu
#define R8_SNIFF_SPK_PTR  0x30u
#define R8_SNIFF_SPK_LEN  0x34u
#define R8_SNIFF_RATE 24000u /* all stock SE clips are 24 kHz mono 16-bit */

static void r8_sniff_close(void) {
  if (!r8_sniff.f) {
    return;
  }
  /* Patch the RIFF header with the final sizes. */
  if (fseek(r8_sniff.f, 0, SEEK_SET) == 0) {
    uint8_t h[44];
    uint32_t data = r8_sniff.total;
    uint32_t riff = data + 36;
    uint32_t byte_rate = R8_SNIFF_RATE * 2u;

    memcpy(h, "RIFF", 4);
    h[4] = riff & 0xFF; h[5] = (riff >> 8) & 0xFF; h[6] = (riff >> 16) & 0xFF; h[7] = riff >> 24;
    memcpy(h + 8, "WAVEfmt ", 8);
    h[16] = 16; h[17] = 0; h[18] = 0; h[19] = 0;
    h[20] = 1; h[21] = 0;              /* PCM */
    h[22] = 1; h[23] = 0;              /* mono */
    h[24] = R8_SNIFF_RATE & 0xFF; h[25] = (R8_SNIFF_RATE >> 8) & 0xFF;
    h[26] = (R8_SNIFF_RATE >> 16) & 0xFF; h[27] = R8_SNIFF_RATE >> 24;
    h[28] = byte_rate & 0xFF; h[29] = (byte_rate >> 8) & 0xFF;
    h[30] = (byte_rate >> 16) & 0xFF; h[31] = byte_rate >> 24;
    h[32] = 2; h[33] = 0;              /* block align */
    h[34] = 16; h[35] = 0;             /* bits per sample */
    memcpy(h + 36, "data", 4);
    h[40] = data & 0xFF; h[41] = (data >> 8) & 0xFF;
    h[42] = (data >> 16) & 0xFF; h[43] = data >> 24;
    fwrite(h, 1, sizeof(h), r8_sniff.f);
  }
  fclose(r8_sniff.f);
  r8_sniff.f = NULL;
  fprintf(stderr, "[AUDIO_SNIFF] closed: %d transfer(s), %u PCM bytes\n",
          r8_sniff.transfers, r8_sniff.total);
}

static void r8_audio_sniff(uint32_t a, uint32_t v) {
  if (!r8_sniff.init) {
    const char *path = getenv("R8_AUDIO_SNIFF");

    r8_sniff.init = 1;
    if (path && *path) {
      r8_sniff.f = fopen(path, "wb+");
      if (r8_sniff.f) {
        uint8_t zero[44] = {0};

        fwrite(zero, 1, sizeof(zero), r8_sniff.f); /* header patched on close */
        atexit(r8_sniff_close);
        fprintf(stderr, "[AUDIO_SNIFF] capturing PCM into %s\n", path);
      } else {
        fprintf(stderr, "[AUDIO_SNIFF] cannot open %s\n", path);
      }
    }
  }
  if (!r8_sniff.f) {
    return;
  }

  if (a >= R8_SNIFF_DESC && a <= R8_SNIFF_DESC + 8u) {
    r8_sniff.desc[(a - R8_SNIFF_DESC) >> 2] = v;
    return;
  }
  /* Real speaker block: latch (ptr, len) and capture on the enable bit. */
  if (a >= R8_SNIFF_SPK && a < R8_SNIFF_SPK + 0x100u) {
    uint32_t off = a - R8_SNIFF_SPK;

    r8_spk_regs[off >> 2] = v;

    if (off == R8_SNIFF_SPK_PTR) {
      r8_sniff.spk_ptr = v;
    } else if (off == R8_SNIFF_SPK_LEN) {
      r8_sniff.spk_len = v & 0xFFFFu;
    } else if (off == R8_SNIFF_SPK_CTL && (v & 8u) &&
               r8_sniff.spk_ptr && r8_sniff.spk_len) {
      uint32_t ptr = r8_sniff.spk_ptr;
      uint32_t len = r8_sniff.spk_len;

      if (len >= 2u && len <= 192000u && (ptr & ~0x40000000u) >= 0x1000u) {
        uint8_t *buf = g_malloc(len);

        cpu_physical_memory_read(ptr & ~0x40000000u, buf, len);
        fwrite(buf, 1, len, r8_sniff.f);
        fflush(r8_sniff.f);
        r8_sniff.total += len;
        r8_sniff.transfers++;
        fprintf(stderr,
                "[AUDIO_SNIFF] SPEAKER #%d ptr=0x%08x len=%u (ctl=0x%08x)\n",
                r8_sniff.transfers, ptr, len, v);
        g_free(buf);
      }
    }
    return;
  }
  if (a == R8_SNIFF_TRIG) {
    uint32_t ptr = r8_sniff.desc[0];
    uint32_t len = r8_sniff.desc[1];
    uint32_t fmt = r8_sniff.desc[2];

    if (len >= 2u && len <= 192000u && (ptr & ~0x40000000u) >= 0x1000u) {
      uint8_t *buf = g_malloc(len);

      /* DIGIC X shares RAM through the 0x40000000 uncached alias: mask it. */
      cpu_physical_memory_read(ptr & ~0x40000000u, buf, len);
      fwrite(buf, 1, len, r8_sniff.f);
      fflush(r8_sniff.f);
      r8_sniff.total += len;
      r8_sniff.transfers++;
      fprintf(stderr,
              "[AUDIO_SNIFF] transfer #%d ptr=0x%08x len=%u fmt=0x%08x "
              "trigger=0x%08x\n", r8_sniff.transfers, ptr, len, fmt, v);
      g_free(buf);
    }
    return;
  }
}

static void r8_stub_write(void *opaque, hwaddr addr, uint64_t val,
                          unsigned size) {
  R8StubInfo *s = opaque;
  uint32_t slot = (addr >> 2) & 15;

  if (getenv("R8_AUDIO_SNIFF")) {
    r8_audio_sniff((uint32_t)(s->base + addr), (uint32_t)val);
  }

  /* C120LR: ghi vao DMA/copy engine -> in LR de tim driver */
  if (getenv("R8_C120LR")) {
    uint32_t a__ = (uint32_t)(s->base + addr);

    if (a__ >= 0xC1100000 && a__ < 0xC1110000) {
      static int n2__;
      CPUState *cs2__ = qemu_get_cpu(0);
      uint32_t lr2__ = 0;

      if (cs2__) {
        lr2__ = ((ARMCPU *)cs2__)->env.regs[14];
      }
      if (n2__ < 20) {
        n2__++;
        fprintf(stderr, "[r8] C110LR 0x%08x <= 0x%08x lr=0x%08x\n",
                (unsigned)a__, (unsigned)val, lr2__);
      }
    }
    if (a__ >= 0xC1200000 && a__ < 0xC1202000) {
      static int n__;
      CPUState *cs__ = qemu_get_cpu(0);
      uint32_t lr__ = 0;

      if (cs__) {
        lr__ = ((ARMCPU *)cs__)->env.regs[14];
      }
      if (n__ < 24) {
        n__++;
        fprintf(stderr, "[r8] C120LR 0x%08x <= 0x%08x lr=0x%08x\n",
                (unsigned)a__, (unsigned)val, lr__);
      }
    }
  }

  /* 0xBF002000: cong debug thay the - in ky tu de doc thong diep firmware
   * (panic / banner). Truoc day stub nay im lang nen khong thay gi. */
  if ((uint32_t)(s->base + addr) >= 0xC0800000 &&
      (uint32_t)(s->base + addr) < 0xC0801000 && addr == 0) {
    uint8_t ch = val & 0xFF;

    if (ch) {
      fputc(ch, stderr);
      fflush(stderr);
    }
    return;
  }

  if (s->base == R8_UART_BASE && addr == 0) {
    uint8_t ch = val & 0xFF;
    if (ch) {
      fputc(ch, stderr);
      fflush(stderr);
    }
    return;
  }

  /* Bat ky stub nao nhan 1 byte printable -> coi la console, in ra.
   * Giup tim ra CONG THAT ma firmware dung de in (panic/banner). */
  if (size == 1 && val >= 0x20 && val < 0x7f) {
    fprintf(stderr, "%c", (int)val);
    fflush(stderr);
    return;
  }

  if (s->count[slot] < 8) {
    fprintf(stderr, "[r8] %s: write  0x%08x <= 0x%08x\n", s->name,
            (uint32_t)(s->base + addr), (uint32_t)val);
  }
  s->count[slot]++;

  /* Fallback core-1 release if the firmware writes the mailbox directly. */
  if (s->wake_secondary && addr == R8_SEC_CORE_POK && s->gic) {
    fprintf(stderr, "[r8] mailbox write 0x%08x -> releasing core1\n",
            (uint32_t)val);
    /* R8_MBOX_NO_CORE1: mailbox 0xDFFC4FA0 = lenh RESTART firmware,
     * KHONG phai release core 1 (r6 lam vay nhung sai cho R8). */
    if (getenv("R8_MBOX_CORE1")) {
      r8_release_core1(s->gic);
    }
  }
}

/*
 * R8_MMIO_FIX: bang (addr,value) tra ve tu stub read, nap tu env mot lan.
 * Dung de go cac vong poll status trong boot ma khong phai rebuild.
 */
static uint32_t r8_mmio_fix_addr[24];
static uint32_t r8_mmio_fix_val[24];
static int r8_mmio_fix_n;

static void r8_mmio_fix_parse(void) {
  const char *e__ = getenv("R8_MMIO_FIX");
  char *tmp__, *tok__;

  if (!e__) {
    return;
  }
  tmp__ = g_strdup(e__);
  for (tok__ = strtok(tmp__, ","); tok__ && r8_mmio_fix_n < 24;
       tok__ = strtok(NULL, ",")) {
    char *eq__ = strchr(tok__, '=');

    if (!eq__) {
      continue;
    }
    *eq__ = '\0';
    r8_mmio_fix_addr[r8_mmio_fix_n] = (uint32_t)strtoul(tok__, NULL, 0);
    r8_mmio_fix_val[r8_mmio_fix_n] = (uint32_t)strtoul(eq__ + 1, NULL, 0);
    r8_mmio_fix_n++;
  }
  g_free(tmp__);
  fprintf(stderr, "[r8] MMIO_FIX: %d thanh ghi duoc ep gia tri\n",
          r8_mmio_fix_n);
}

static uint64_t r8_stub_read(void *opaque, hwaddr addr, unsigned size) {
  {
    R8StubInfo *sx = opaque;
    uint32_t ax = (uint32_t)(sx->base + addr);

    if (getenv("R8_AUDIO_SNIFF") && ax >= R8_SNIFF_SPK &&
        ax < R8_SNIFF_SPK + 0x100u) {
      return r8_spk_regs[(ax - R8_SNIFF_SPK) >> 2];
    }
  }

  /* SIOLR: log doc SIO CDomain kem LR */
  if (getenv("R8_SIOLR")) {
    R8StubInfo *si__ = opaque;
    uint32_t a__ = (uint32_t)(si__->base + addr);

    if (a__ >= 0xC0820000 && a__ < 0xC0830000) {
      static int sn__;

      if (sn__ < 30) {
        CPUState *cs__ = qemu_get_cpu(0);

        sn__++;
        fprintf(stderr, "[r8] SIOLR 0x%08x lr=0x%08x\n", (unsigned)a__,
                cs__ ? (unsigned)((ARMCPU *)cs__)->env.regs[14] : 0);
      }
    }
  }

  R8StubInfo *s = opaque;
  uint32_t abs = (uint32_t)(s->base + addr);
  uint32_t slot = (addr >> 2) & 15;
  uint32_t val = 0;
  int i;

  /* RDLOG: liet ke 500 lan doc MMIO dau tien (addr, size, lr, t) */
  if (getenv("R8_RDLOG")) {
    static int rl__;
    static uint32_t last__ = 0xFFFFFFFFu;
    int64_t t__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);

    /* dedupe: chi log khi dia chi doi (bo qua burst poll) */
    if (abs != last__ && rl__ < 400) {
      CPUState *cs3__ = qemu_get_cpu(0);

      last__ = abs;
      rl__++;
      fprintf(stderr, "[r8] RD 0x%08x sz=%u lr=0x%08x t=%lld\n", (unsigned)abs,
              size, cs3__ ? (unsigned)((ARMCPU *)cs3__)->env.regs[14] : 0,
              (long long)t__);
    }
  }

  /*
   * R8_MMIO_FIX="addr=value[,addr=value...]": tra gia tri co dinh cho cac
   * thanh ghi status ma firmware poll trong luc boot (khong can rebuild).
   * Vi du: R8_MMIO_FIX=0xD98000BC=2,0xD9860050=1
   */
  if (r8_mmio_fix_n) {
    for (i = 0; i < r8_mmio_fix_n; i++) {
      if (r8_mmio_fix_addr[i] == abs) {
        if (getenv("R8_MMIO_FIXLOG")) {
          static int ml__;

          if (ml__ < 40) {
            ml__++;
            fprintf(stderr, "[r8] MMIO_FIX 0x%08x => 0x%08x\n", (unsigned)abs,
                    (unsigned)r8_mmio_fix_val[i]);
          }
        }
        return r8_mmio_fix_val[i];
      }
    }
  }

  /*
   * Display/DMA status mac dinh cho R8: firmware poll 2 thanh ghi nay ngay
   * sau khi qua Main::Startup (0xE035E12A va 0xE035E140):
   *   0xD98000BC bit1 = 1  (DMA/display san sang)
   *   0xD9860050 bit0 = 1  (LCDC ready)
   * Khong co 2 bit nay thi boot quay ve idle ngay.
   */
  if (abs == 0xD98000BCu) {
    return 0x00000002u;
  }
  if (abs == 0xD9860050u) {
    return 0x00000001u;
  }
  /* Peripheral::DengenApi.c:581 — power-domain ready status registers */
  if (abs >= 0xD2240100u && abs <= 0xD224013Cu) {
    return 0x00000001u;
  }

  /* STUBLOG: vung MMIO nao firmware doc trong giai doan init 100-400ms */
  if (getenv("R8_STUBLOG")) {
    int64_t t__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);

    if (t__ > 100 && t__ < 400) {
      static int sl__;

      if (sl__ < 40) {
        CPUState *cs2__ = qemu_get_cpu(0);

        sl__++;
        fprintf(stderr, "[r8] STUBLOG 0x%08x sz=%u lr=0x%08x t=%lld\n",
                (unsigned)abs, size,
                cs2__ ? (unsigned)((ARMCPU *)cs2__)->env.regs[14] : 0,
                (long long)t__);
      }
    }
  }

  /*
   * UART 0xBF002000: firmware poll status +0x14 cho bit1 (TX san sang)
   * tai e011a89e: ldr [r3,#0x14]; lsls #0x1e; bpl -> cho bit1=1.
   * Stub cu tra 0 => treo vinh vien o vong poll nay.
   */
  /*
   * Stub "mmio" (512MB) duoc map SAU nen CHE MAT device UART that tai
   * 0xC0800000. Firmware poll status +0x14 (bit1 = TX ready) tai
   * 0xC0800014 -> stub tra 0 -> treo vinh vien. Coi dai nay la UART.
   */
  /*
   * MPU mailbox 0xDEF00000 cung bi stub "mmio" che (giong UART 0xC0800000):
   * firmware poll 0xDEF00014 va nhan 0 mai -> dung o assert LiveView.
   * Mo phong giong r8_mpu_read.
   */
  if (abs >= 0xDEF00000 && abs < 0xDEF01000) {
    static uint32_t mpu_phase, mpu_reg14, mpu_reg20;

    switch (addr & 0xFF) {
    case 0x00: {
      uint32_t v = mpu_phase;

      mpu_phase ^= 0x10; /* dao bit4 moi lan doc */
      return v;
    }
    case 0x14:
      return mpu_reg14 | 0x02;
    case 0x20:
      return mpu_reg20 | 0x60;
    default:
      return 0;
    }
  }

  /*
   * 0xD2300000: firmware poll 0xD230000C va 0xD230024C lap vo tan sau khi
   * boot xong -> nghi la status cua display/DMA. Tra bit0=1 de thu.
   */
  if (abs >= 0xD2300000 && abs < 0xD2301000) {
    static int logged;

    if (!logged) {
      logged = 1;
      fprintf(stderr, "[r8] D2300xxx poll -> tra 0xFFFFFFFE (bit0=0)\n");
    }
    /* SUA: 0xFFFFFFFF lam bit0 luon =1 -> firmware spin vo han tai
     * 0xE028A3FA (ldr r1,[r0]; lsls r1,#31; bne). Tra bit0=0 de thoat. */
    if (getenv("R8_D2300_FE")) {
      return 0xFFFFFFFEu;
    }
    return 0xFFFFFFFFu;
  }

  if (abs >= 0xC0800000 && abs < 0xC0801000) {
    switch (addr & 0xFFF) {
    case 0x14:
      return 2; /* TX san sang */
    default:
      return 0;
    }
  }

  /* FIXPOLL: thu cho cac thanh ghi ma firmware poll tra ve "xong".
   * 0xC0820204/0x208/0x21C  (79/1/36 lan doc)
   * 0xC1200020               (sau khi ghi DMA 0xC1200D04/D08/D0C) */
  if (getenv("R8_FIXPOLL")) {
    if (abs >= 0xC0820000 && abs < 0xC0821000) {
      switch (addr & 0xFFF) {
      case 0x204:
      case 0x208:
      case 0x21C:
        return 1;
      default:
        return 0;
      }
    }
    if (abs >= 0xC1200000 && abs < 0xC1202000) {
      if ((addr & 0x1FFF) == 0x20) {
        return 1;
      }
      return 0;
    }
  }

  for (i = 0; i < 4 && s->win[i].size; i++) {
    if (abs >= s->win[i].base && abs < s->win[i].base + s->win[i].size) {
      val = s->win[i].value;
      break;
    }
  }

  /* Ghi MOI lan doc (khong gioi han) de xem firmware doc gi truoc assert */
  fprintf(stderr, "[r8] RD %-6s 0x%08x => 0x%08x\n", s->name, abs, val);
  s->count[slot]++;
  return val;
}

static const MemoryRegionOps r8_stub_ops = {
    .read = r8_stub_read,
    .write = r8_stub_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid =
        {
            .min_access_size = 4,
            .max_access_size = 4,
        },
};

/*
 * Machine state (defined before the boot/reset helpers that use it).
 * R8GicState (above) and R8GfxState (top) are already defined.
 */
typedef struct R8MachineState {
  MachineState parent;

  MemoryRegion ucr;    /* 2 GB second DRAM window */
  MemoryRegion flash0; /* gang100.bin (64 MB) */
  MemoryRegion flash1; /* gang200.bin (32 MB) */

  MemoryRegion mmio;     /* 512 MB logging stub window */
  MemoryRegion power;    /* 0xDFFC0000 block, releases core 2 */
  MemoryRegion pwrsleep; /* 0xDFFC7000-0xDFFFFFFFF 'bx lr' code region */
  MemoryRegion led;      /* 0xD22390C0 status LED */

  R8GicState gic; /* DIGIC X GIC shim */
  DeviceState *uart;

  R8GfxState gfx;
} R8MachineState;

#define TYPE_CANON_R8 "canon-r8-machine"
OBJECT_DECLARE_TYPE(R8MachineState, R8MachineClass, CANON_R8)

/*
 * =========================================================================
 * Vector table install
 *
 * The firmware sets VBAR = 0xE034D6A0 (entry code, both cores).  Its table
 * there has a working reset vector (-> 0xE0100001) but we install a complete
 * table (IRQ -> the firmware's GIC dispatcher 0xE0289354, other vectors to a
 * safe WFE loop) at that address AND at the older 0x49234822, so whichever
 * VBAR the firmware uses, IRQs are dispatched correctly.
 * =========================================================================
 */
static void r8_install_vectors(void) {
  /*
   * MAC DINH: KHONG cai bang vector.
   * Ly do (round 238): bang tu cai lam entry IRQ tro vao chinh o literal cua
   * no (T+0x3C), nhay vao du lieu -> b.n -> assert Camif -> treo.
   * Bang ROM tai VBAR da dung; firmware tu patch handler that luc chay
   * (flash0 la RAM). Chi cai khi bat R8_VEC_INSTALL=1.
   */
  if (!getenv("R8_VEC_INSTALL")) {
    fprintf(stderr, "[r8] giu nguyen bang vector ROM tai VBAR (mac dinh)\n");
    return;
  }

  /* R8 (DIGIC X, fw 1.5.0): VBAR = 0xE034D6A0.
   * Table format giong ROM goc: moi entry la Thumb-2 "ldr.w pc,[pc,#0x1c]"
   * (bytes df f8 1c f0), literal tuong ung nam o +0x20 + i*4.
   */
  uint8_t vecs[0x40];
  uint32_t lits[8];
  int i;

  /*
   * Dung ma ARM "ldr pc,[pc,#0x18]" (bytes 18 f0 9f e5) thay cho Thumb
   * "ldr.w pc,[pc,#0x1c]". Ly do: exception co the duoc lay o ARM state
   * (CPSR.T=0) khi SCTLR.TE bi firmware xoa -> ma Thumb bi dien giai sai
   * -> bao UDEF vo han. Ma ARM khong phu thuoc TE.
   * Voi entry i tai T+4i: PC = T+4i+8 ; literal tai T+0x20+4i
   * => imm = (T+0x20+4i) - (T+4i+8) = 0x18 cho MOI entry.
   */
  for (i = 0; i < 8; i++) {
    vecs[i * 4 + 0] = 0xdf;
    vecs[i * 4 + 1] = 0xf8;
    vecs[i * 4 + 2] = 0x1c;
    vecs[i * 4 + 3] = 0xf0;
  }
  /*
   * Dung DUNG bang vector goc trong ROM (doc tai 0xE034D6A0, literal @+0x20):
   * entry 1..4 = handler exception that cua firmware (truoc day ta thay bang
   * WFE loop -> moi exception bi nuot, mat thong bao panic). entry 6 (IRQ) =
   * 0xE035E0AD, KHONG phai 0xE0289354 nhu truoc.
   */
  {
    static const uint32_t rom_vec[8] = {
        0xE0100001, /* 0 reset        */
        0xE02BD221, /* 1 undef        */
        0xE02BD27F, /* 2 swi          */
        0xE02BD24B, /* 3 prefetch     */
        0xE02BD265, /* 4 data abort   */
        0xE034D6DD, /* 5 reserved     */
        0xE034D6DD, /* 6 IRQ   (lit @0xE034D6D4) */
        0xE035E0AD, /* 7 FIQ   (lit @0xE034D6D8) */
    };

    for (i = 0; i < 8; i++) {
      lits[i] = rom_vec[i];
    }
  }
  memcpy(vecs + 0x20, lits, sizeof(lits));

  cpu_physical_memory_write(R8_VBAR_VALUE, vecs, sizeof(vecs));

  /* Moi vector co stub rieng: wfe ; b .  -> pc0 = base + i*8 + 2 cho biet
   * vector nao */
  for (i = 0; i < 8; i++) {
    uint8_t wfe[] = {0x40, 0xBF, 0xFE, 0xE7}; /* wfe ; b . */
    cpu_physical_memory_write(R8_VEC_SAFE_ADDR + i * 8, wfe, sizeof(wfe));
  }

  fprintf(stderr, "[r8] vectors @0x%08x (irq -> 0x%08x)\n",
          (unsigned)R8_VBAR_VALUE, (unsigned)R8_IRQ_DISPATCHER);
}

/*
 * =========================================================================
 * Boot preload (emulates the SoC's internal boot ROM)
 * =========================================================================
 */
static void r8_preload_boot(R8MachineState *s) {
  char *fn;
  uint8_t *buf;
  size_t fsz;

  fn = qemu_find_file(QEMU_FILE_TYPE_BIOS, "boot00.bin");
  if (fn) {
    FILE *f = fopen(fn, "rb");
    if (f) {
      fseek(f, 0, SEEK_END);
      fsz = ftell(f);
      fseek(f, 0, SEEK_SET);

      size_t len = fsz < R8_BOOT00_SIZE ? fsz : R8_BOOT00_SIZE;
      buf = g_malloc(len);
      size_t read_bytes = fread(buf, 1, len, f);
      fclose(f);

      cpu_physical_memory_write(R8_BOOT00_RAM_ADDR, buf, read_bytes);
      g_free(buf);
      fprintf(stderr, "[r8] boot00: %zu bytes @ 0x%08x (from %s)\n", read_bytes,
              (unsigned)R8_BOOT00_RAM_ADDR, fn);
    } else {
      fprintf(stderr, "[r8] failed to open boot00.bin: %s\n", strerror(errno));
    }
    g_free(fn);
  } else {
    buf = g_malloc(R8_BOOT00_SIZE);
    cpu_physical_memory_read(R8_FLASH_BASE + R8_BOOT00_FLASH_OFF, buf,
                             R8_BOOT00_SIZE);
    cpu_physical_memory_write(R8_BOOT00_RAM_ADDR, buf, R8_BOOT00_SIZE);
    g_free(buf);
    fprintf(stderr, "[r8] boot00: %u bytes @ 0x%08x (from flash)\n",
            (unsigned)R8_BOOT00_SIZE, (unsigned)R8_BOOT00_RAM_ADDR);
  }

  r8_install_vectors();
}

/*
 * Reset handler.
 */

/*
 * =========================================================================
 * R8 debug UART @ 0xC0800000  (SUA LAI: truoc day bi hieu nham la timer)
 *
 * Bang chung: firmware ghi tung byte vao 0xC0800000 va ta doc duoc chuoi
 *     "K487 READY\r\n"     (4B 34 38 37 20 52 45 41 44 59 0D 0A)
 * nen day CHINH LA thanh ghi du lieu UART. Cung dia chi voi DIGIC 4
 * (hw/arm/digic.c: #define DIGIC_UART_BASE 0xc0800000).
 *
 *   +0x00 : du lieu TX (ghi = gui 1 byte)
 *   +0x08 : cfg      (firmware ghi 0)
 *   +0x10 : divisor  (firmware ghi 0x19 = 25)
 *   +0x14 : status — firmware (0xE011AA52) lam `lsls r1,r1,#0x1e ; bmi`
 *           => bit1 = 1 thi KHONG phai cho. Model tra 2 (TX san sang).
 *   +0x18 : ctl/div  (firmware ghi 0x3F, sau do bic bit1 roi ghi lai)
 *
 * Model: ghi +0x00 -> in ky tu ra stderr; cac thanh ghi khac luu va doc lai.
 * =========================================================================
 */
#define R8_DBGUART_IRQ 0

static MemoryRegion r8_dbguart_mr;
static uint32_t r8_dbguart_cfg08;
static uint32_t r8_dbguart_div10;
static uint32_t r8_dbguart_ctl18;

static QEMUTimer *r8_tick_timer;
static int r8_tick_irq = -1;

static void r8_gic_raise(R8GicState *g, int irq) {
  /* R8_FORCE_EN: bat bit enable cho IRQ nay neu firmware chua bat */
  if (getenv("R8_FORCE_EN") && irq >= 0 && irq < R8_GIC_NUM_IRQ) {
    static int fe__;

    if (!(g->enabled[irq / 32] & (1u << (irq % 32)))) {
      if (fe__ < 10) {
        fe__++;
        fprintf(stderr, "[r8] FORCE_EN: bat IRQ %d (firmware chua bat)\n", irq);
      }
      g->enabled[irq / 32] |= (1u << (irq % 32));
    }
  }

  if (irq < 0 || irq >= R8_GIC_NUM_IRQ) {
    return;
  }
  if (irq < 16) {
    g->sgi_pending[0] |= 1u << irq;
  } else {
    g->pending[irq / 32] |= 1u << (irq % 32);
  }
  /* ITARGETSR la 1 byte/IRQ: danh dau CPU0 nhu target mac dinh */
  g->target[irq] |= 1u;
  if (getenv("R8_IRQTL")) {
    static int it__;

    if (it__ < 80) {
      it__++;
      fprintf(stderr, "[r8] IRQTL t=%lld irq=%d\n",
              (long long)qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL), irq);
    }
  }
  if (getenv("R8_RAISELOG")) {
    static int rl__;

    if (rl__ < 12 && irq >= 16) {
      rl__++;
      fprintf(stderr,
              "[r8] RAISE irq=%d pend[%d]=0x%08x en[%d]=0x%08x tgt=%u\n", irq,
              irq / 32, (unsigned)g->pending[irq / 32], irq / 32,
              (unsigned)g->enabled[irq / 32], (unsigned)g->target[irq]);
    }
  }
  r8_gic_update_irqs(g);
}

static void r8_tick(void *opaque) {
  R8MachineState *s = opaque;

  if (r8_tick_irq >= 0) {
    r8_gic_raise(&s->gic, r8_tick_irq);
  }
  timer_mod(r8_tick_timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 1);
}

static QEMUTimer *r8_pc_timer;

static void r8_scan_marv(void) {
  static const uint8_t sig[10] = {'i', 'n', 'i', 't', '_',
                                  't', 'a', 's', 'k', 0};
  uint8_t buf[64 * 1024];
  uint32_t base;
  int found = 0;

  for (base = 0; base < 0x4000000 && found < 8; base += sizeof(buf)) {
    int i;

    cpu_physical_memory_read(base, buf, sizeof(buf));
    for (i = 0; i + 12 <= (int)sizeof(buf); i += 4) {
      if (memcmp(buf + i, sig, 10) == 0) {
        uint32_t hit = base + i;

        {
          uint32_t w[8];

          cpu_physical_memory_read(hit, w, sizeof(w));
          fprintf(
              stderr,
              "[r8] MARV @0x%08x: %08x %08x %08x %08x %08x %08x %08x %08x\n",
              (unsigned)hit, (unsigned)w[0], (unsigned)w[1], (unsigned)w[2],
              (unsigned)w[3], (unsigned)w[4], (unsigned)w[5], (unsigned)w[6],
              (unsigned)w[7]);
        }
        found++;
        if (found >= 8) {
          break;
        }
      }
    }
  }
  fprintf(stderr, "[r8] MARV scan xong, tim thay %d\n", found);
}

static uint32_t r8_intc_pending;

static int r8_seeded__;

/* ROM patch phai ap dung SAU khi ROM blob duoc nap (tai machine reset),
 * khong phai trong r8_init - luc do ROM chua nap va se ghi de patch. */
static void r8_reset_patch(void *opaque) {
  (void)opaque;
  if (getenv("R8_CALLWS")) {
    uint16_t bl__[2] = {0xF159u, 0xFA1Fu};
    uint16_t rb__[2] = {0, 0};

    cpu_physical_memory_write(0xE0100562, bl__, 4);
    cpu_physical_memory_read(0xE0100562, rb__, 4);
    fprintf(stderr, "[r8] RESET_PATCH: 0xE0100562 = 0x%04X 0x%04X (%s)\n",
            rb__[0], rb__[1],
            (rb__[0] == bl__[0] && rb__[1] == bl__[1]) ? "OK" : "FAIL");
  }
  /* R8_CALL_INIT_END: goi thang callback ket thuc init (0xE02FD66A) tu
   * vong idle, mot lan. Phai patch o reset handler (sau rom_reset) vi
   * load_image_targphys chi copy ROM luc reset. Stub o 0xE0276A00 tu tra
   * lai 2 byte goc cua cbz tai 0xE0276468 de khong lap lai. */
  if (getenv("R8_CALL_INIT_END")) {
    static const uint8_t stub__[28] = {
        0x4f, 0xf0, 0x40, 0x50, /* mov.w r0, #0x30000000 */
        0x03, 0x4b,             /* ldr   r3, [pc, #12]   */
        0x4b, 0xf2, 0x48, 0x12, /* movw  r2, #0xb148     */
        0x1a, 0x80,             /* strh  r2, [r3]        */
        0x02, 0x4b,             /* ldr   r3, [pc, #8]    */
        0x98, 0x47,             /* blx   r3              */
        0xff, 0xf7, 0x01, 0xbd, /* b.w   0xE0276416      */
        0x68, 0x64, 0x27, 0xe0, /* .word 0xE0276468      */
        0x6b, 0xd6, 0x2f, 0xe0, /* .word 0xE02FD66B      */
    };
    uint16_t b__ = 0xE2CA; /* b 0xE0276A00 tu 0xE0276468 */

    cpu_physical_memory_write(0xE0276A00u, stub__, sizeof(stub__));
    cpu_physical_memory_write(0xE0276468u, &b__, sizeof(b__));
    fprintf(stderr, "[r8] CALL_INIT_END: da patch idle -> 0xE02FD66A\n");
  }
}

static const uint8_t r8_fio_code[] = {
    0x10, 0xB5, 0x04, 0x46, 0x21, 0x78, 0xA1, 0xB1, 0x46, 0x29, 0x08, 0xD1,
    0x61, 0x78, 0x4F, 0x29, 0x05, 0xD1, 0xA1, 0x78, 0x4E, 0x29, 0x02, 0xD1,
    0xE1, 0x78, 0x54, 0x29, 0x01, 0xD0, 0x01, 0x34, 0xF0, 0xE7, 0x40, 0xF2,
    0x00, 0x02, 0xC0, 0xF2, 0x14, 0x02, 0x00, 0x23, 0x13, 0x60, 0x01, 0x20,
    0x10, 0xBD, 0x00, 0x20, 0x01, 0x38, 0x10, 0xBD, 0x00, 0x20, 0x70, 0x47,
    0x10, 0xB5, 0x04, 0x46, 0x22, 0x78, 0x92, 0xB1, 0x46, 0x2A, 0x08, 0xD1,
    0x62, 0x78, 0x4F, 0x2A, 0x05, 0xD1, 0xA2, 0x78, 0x4E, 0x2A, 0x02, 0xD1,
    0xE2, 0x78, 0x54, 0x2A, 0x01, 0xD0, 0x01, 0x34, 0xF0, 0xE7, 0x40, 0xF2,
    0xCB, 0x32, 0x0A, 0x60, 0x00, 0x23, 0x4B, 0x60, 0x02, 0xE0, 0x00, 0x20,
    0x01, 0x38, 0x10, 0xBD, 0x00, 0x20, 0x10, 0xBD, 0x08, 0x46, 0x70, 0x47,
    0x70, 0xB5, 0x16, 0x46, 0x10, 0x46, 0x40, 0xF2, 0x00, 0x04, 0xC0, 0xF2,
    0x14, 0x04, 0x25, 0x68, 0x40, 0xF2, 0x00, 0x03, 0xC0, 0xF2, 0x13, 0x03,
    0x1D, 0x44, 0x00, 0x2E, 0x05, 0xD0, 0x2B, 0x78, 0x0B, 0x70, 0x01, 0x35,
    0x01, 0x31, 0x01, 0x3E, 0xF7, 0xE7, 0x23, 0x68, 0x13, 0x44, 0x23, 0x60,
    0x70, 0xBD, 0x00, 0xBF,
};

static const uint8_t r8_mini_rbf[] = {
    0xE0, 0x0E, 0xF0, 0x0D, 0x03, 0x00, 0x00, 0x00, 0x6D, 0x69, 0x6E, 0x69,
    0x38, 0x78, 0x38, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x74, 0x00, 0x00, 0x00, 0xD3, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00, 0x00, 0x00,
    0x06, 0x06, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x14, 0x0C, 0x0C, 0x1E,
    0x0A, 0x1E, 0x0A, 0x08, 0x1C, 0x2A, 0x2A, 0x0E, 0x18, 0x28, 0x2A, 0x00,
    0x4E, 0x2A, 0x2A, 0x1E, 0xF0, 0xA8, 0xA4, 0x00, 0x1C, 0x02, 0x22, 0x7C,
    0x22, 0x22, 0x22, 0x00, 0x02, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x04, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00, 0x00, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x08, 0x2A, 0x1C, 0x14, 0x00,
    0x00, 0x00, 0x08, 0x08, 0x3E, 0x08, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x1C, 0x36, 0x22, 0x22, 0x22, 0x22, 0x36, 0x00,
    0x0C, 0x0A, 0x08, 0x08, 0x08, 0x08, 0x08, 0x00, 0x0C, 0x12, 0x10, 0x10,
    0x08, 0x04, 0x02, 0x00, 0x0E, 0x11, 0x10, 0x0C, 0x10, 0x11, 0x11, 0x00,
    0x10, 0x18, 0x14, 0x14, 0x12, 0x3F, 0x10, 0x00, 0x1E, 0x01, 0x01, 0x0D,
    0x13, 0x10, 0x11, 0x00, 0x1C, 0x24, 0x22, 0x1E, 0x22, 0x22, 0x22, 0x00,
    0x1F, 0x10, 0x08, 0x08, 0x04, 0x04, 0x02, 0x00, 0x1C, 0x22, 0x22, 0x1C,
    0x22, 0x22, 0x22, 0x00, 0x1C, 0x22, 0x22, 0x22, 0x3C, 0x22, 0x12, 0x00,
    0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x06, 0x02, 0x0C, 0x00,
    0x00, 0x00, 0x00, 0x1E, 0x00, 0x1E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06,
    0x18, 0x10, 0x0C, 0x00, 0x0C, 0x12, 0x12, 0x10, 0x08, 0x08, 0x00, 0x00,
    0x70, 0x8C, 0x74, 0x4A, 0x4A, 0x2A, 0xDA, 0x00, 0x08, 0x0C, 0x14, 0x12,
    0x1E, 0x22, 0x22, 0x00, 0x1E, 0x22, 0x22, 0x12, 0x3E, 0x22, 0x22, 0x00,
    0x38, 0x44, 0x42, 0x02, 0x02, 0x42, 0x44, 0x00, 0x1E, 0x22, 0x42, 0x42,
    0x42, 0x42, 0x22, 0x00, 0x3E, 0x02, 0x02, 0x02, 0x1E, 0x02, 0x02, 0x00,
    0x3E, 0x02, 0x02, 0x02, 0x1E, 0x02, 0x02, 0x00, 0x38, 0x64, 0x42, 0x02,
    0x72, 0x42, 0x64, 0x00, 0x42, 0x42, 0x42, 0x42, 0x7E, 0x42, 0x42, 0x00,
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00, 0x10, 0x10, 0x10, 0x10,
    0x10, 0x12, 0x12, 0x00, 0x22, 0x12, 0x0A, 0x0A, 0x0E, 0x0A, 0x12, 0x00,
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00, 0xC6, 0xC6, 0xC6, 0xAA,
    0xAA, 0xAA, 0x9A, 0x00, 0x26, 0x26, 0x26, 0x2A, 0x2A, 0x2A, 0x32, 0x00,
    0x38, 0x44, 0x82, 0x82, 0x82, 0x82, 0x44, 0x00, 0x1E, 0x22, 0x22, 0x22,
    0x1E, 0x02, 0x02, 0x00, 0x38, 0x44, 0x82, 0x82, 0x82, 0x82, 0x44, 0x00,
    0x1E, 0x22, 0x22, 0x22, 0x1E, 0x32, 0x22, 0x00, 0x1C, 0x22, 0x02, 0x04,
    0x38, 0x20, 0x22, 0x00, 0x3E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x00,
    0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x00, 0x21, 0x22, 0x22, 0x12,
    0x14, 0x14, 0x0C, 0x00, 0x31, 0x32, 0x32, 0x2A, 0xAA, 0xCA, 0xCC, 0x00,
    0x22, 0x12, 0x14, 0x0C, 0x0C, 0x14, 0x12, 0x00, 0x22, 0x22, 0x14, 0x14,
    0x08, 0x08, 0x08, 0x00, 0x3E, 0x20, 0x10, 0x08, 0x08, 0x04, 0x02, 0x06,
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
    0x00, 0x00, 0x0C, 0x0A, 0x0A, 0x12, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x1C, 0x12, 0x18, 0x16, 0x12, 0x00, 0x02, 0x02, 0x1E, 0x22,
    0x22, 0x22, 0x22, 0x00, 0x00, 0x00, 0x1C, 0x22, 0x02, 0x02, 0x22, 0x00,
    0x20, 0x20, 0x3C, 0x22, 0x22, 0x22, 0x22, 0x00, 0x00, 0x00, 0x1C, 0x22,
    0x3E, 0x02, 0x22, 0x04, 0x02, 0x02, 0x07, 0x02, 0x02, 0x02, 0x02, 0x00,
    0x00, 0x00, 0x3C, 0x22, 0x22, 0x22, 0x22, 0x00, 0x02, 0x02, 0x1E, 0x26,
    0x22, 0x22, 0x22, 0x00, 0x02, 0x00, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00,
    0x02, 0x00, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00, 0x02, 0x02, 0x12, 0x0A,
    0x06, 0x0A, 0x0A, 0x00, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00,
    0x00, 0x00, 0xEE, 0x92, 0x92, 0x92, 0x92, 0x00, 0x00, 0x00, 0x1E, 0x26,
    0x22, 0x22, 0x22, 0x00, 0x00, 0x00, 0x1C, 0x22, 0x22, 0x22, 0x22, 0x00,
    0x00, 0x00, 0x1E, 0x22, 0x22, 0x22, 0x22, 0x00, 0x00, 0x00, 0x3C, 0x22,
    0x22, 0x22, 0x22, 0x00, 0x00, 0x00, 0x0E, 0x02, 0x02, 0x02, 0x02, 0x00,
    0x00, 0x00, 0x0E, 0x12, 0x06, 0x18, 0x12, 0x00, 0x02, 0x02, 0x07, 0x02,
    0x02, 0x02, 0x02, 0x00, 0x00, 0x00, 0x22, 0x22, 0x22, 0x22, 0x32, 0x00,
    0x00, 0x00, 0x11, 0x11, 0x0A, 0x0A, 0x0A, 0x00, 0x00, 0x00, 0x99, 0x59,
    0x5A, 0x56, 0x66, 0x00, 0x00, 0x00, 0x04, 0x05, 0x02, 0x03, 0x05, 0x00,
    0x00, 0x00, 0x11, 0x11, 0x0A, 0x0A, 0x0A, 0x00, 0x00, 0x00, 0x1E, 0x10,
    0x08, 0x04, 0x02, 0x06, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x03, 0x02, 0x02, 0x02, 0x02,
    0x02, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x1A, 0x00,
};

static void r8_pc_tick(void *opaque) {
  /* CLEARFB: xoa buffer indexed cua ML (0x1D1EA4, pitch 960) = 3
   * de nen sach (bmp_init khong memset duoc vi thieu font). */
  if (getenv("R8_CLEARFB")) {
    static int cf__;

    if (!cf__ && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 3000) {
      uint8_t fill__[960];
      int y__;

      cf__ = 1;
      memset(fill__, 3, sizeof(fill__));
      for (y__ = 0; y__ < 480; y__++) {
        cpu_physical_memory_write(0x001D1EA4 + y__ * 960, fill__,
                                  sizeof(fill__));
      }
      fprintf(stderr, "[r8] CLEARFB: buffer ML da xoa = 3\n");
    }
  }

  /* TESTFB: ghi test pattern vao framebuffer de kiem chung pipeline hien thi */
  if (getenv("R8_TESTFB")) {
    static int tf__;

    if (!tf__ && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 3000) {
      static const uint32_t bars__[8] = {0xFFFFFFFFu, 0xFFFFFF00u, 0xFF00FFFFu,
                                         0xFF00FF00u, 0xFFFF00FFu, 0xFFFF0000u,
                                         0xFF0000FFu, 0xFF000000u};
      int y__;

      tf__ = 1;
      for (y__ = 0; y__ < 600; y__++) {
        int x__;

        for (x__ = 0; x__ < 900; x__++) {
          uint32_t c__ = bars__[(x__ * 8) / 900];

          cpu_physical_memory_write(0x03100000 + (y__ * 900 + x__) * 4, &c__,
                                    4);
        }
      }
      fprintf(stderr, "[r8] TESTFB: da ghi 900x600 color bars\n");
    }
  }

  /* LATEGUI: goi GUI init SAU khi firmware da init xong (t > 3s),
   * tu vong idle, stub dat trong vung RAM da relocate (0xE0100000). */
  if (getenv("R8_LATEGUI")) {
    static int lg__;

    if (!lg__ && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 3000) {
      /* stub @0xE0100562: movs r3,#0x1E ; movs r0,#0 ; bl GUI ; b idle */
      static const uint16_t st__[6] = {
          0x231Eu, 0x2000u, /* movs r3,#0x1E ; movs r0,#0 */
          0xF374u, 0xF8C4u, /* bl 0xE04746F2 */
          0xF000u, 0xBFF7u  /* b.w -> 0xE0276476 */
      };
      uint16_t bl__[2] = {0, 0};
      uint16_t rb__[2] = {0, 0};
      long off = 0xE0100562L - (0xE027647EL + 4);
      long sh = off;
      uint32_t S = (sh >> 24) & 1, I1 = (sh >> 23) & 1, I2 = (sh >> 22) & 1;
      uint32_t i10 = (sh >> 12) & 0x3FF, i11 = (sh >> 1) & 0x7FF;
      uint32_t J1 = 1 ^ (I1 ^ S), J2 = 1 ^ (I2 ^ S);

      lg__ = 1;
      bl__[0] = (uint16_t)(0xF000 | (S << 10) | i10);
      bl__[1] = (uint16_t)(0xD000 | (J1 << 13) | (J2 << 11) | i11);
      cpu_physical_memory_write(0xE0100562, st__, sizeof(st__));
      cpu_physical_memory_write(0xE027647E, bl__, 4);
      cpu_physical_memory_read(0xE027647E, rb__, 4);
      tb_flush(qemu_get_cpu(0));
      fprintf(stderr,
              "[r8] LATEGUI: stub@0xE0100562, idle 0xE027647E <- "
              "0x%04X 0x%04X (%s)\n",
              rb__[0], rb__[1],
              (rb__[0] == bl__[0] && rb__[1] == bl__[1]) ? "OK" : "FAIL");
    }
  }

  /* REPATCH: va lai ROM moi tick (patch bi ghi de boi ROM load/reset) */
  if (getenv("R8_REPATCH") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 100) {
    static int rp__;
    uint16_t bl__[2] = {0xF159u, 0xFA1Fu};
    uint16_t rb__[2] = {0, 0};

    cpu_physical_memory_write(0xE0100562, bl__, 4);
    cpu_physical_memory_read(0xE0100562, rb__, 4);
    if (!rp__) {
      rp__ = 1;
      fprintf(stderr, "[r8] REPATCH: sau khi va -> 0x%04X 0x%04X\n", rb__[0],
              rb__[1]);
    }
    tb_flush(qemu_get_cpu(0));
  }

  static const uint8_t r8_gui_boot[] = {
      0x40, 0xF2, 0x00, 0x11, 0xC0, 0xF2, 0x19, 0x01, 0x0A, 0x68, 0x00, 0x2A,
      0x27, 0xD1, 0x01, 0x22, 0x0A, 0x60, 0x30, 0xB5, 0x00, 0x20, 0x00, 0x21,
      0x4C, 0xF6, 0x89, 0x53, 0xCE, 0xF2, 0x4E, 0x03, 0x98, 0x47, 0x46, 0xF6,
      0x70, 0x62, 0x01, 0x20, 0x10, 0x60, 0x44, 0xF6, 0x74, 0x20, 0xCE, 0xF2,
      0x47, 0x00, 0x10, 0x21, 0x4F, 0xF2, 0x41, 0x33, 0xCE, 0xF2, 0x83, 0x03,
      0x98, 0x47, 0x44, 0xF6, 0x10, 0x72, 0x10, 0x60, 0x4D, 0xF6, 0xD7, 0x30,
      0xCE, 0xF2, 0x2F, 0x00, 0x00, 0x21, 0x01, 0x22, 0x44, 0xF6, 0x93, 0x03,
      0xCE, 0xF2, 0x47, 0x03, 0x98, 0x47, 0xBD, 0xE8, 0x30, 0x40, 0x70, 0x47,
  };

  /* GUI_BOOT: dat stub tao queue + goi GUI init vao RAM */
  if (getenv("R8_GUI_BOOT")) {
    static int gb__;

    if (!gb__) {
      gb__ = 1;
      cpu_physical_memory_write(0x0019A000, r8_gui_boot, sizeof(r8_gui_boot));
      fprintf(stderr, "[r8] GUI_BOOT: stub %u byte @0x150000\n",
              (unsigned)sizeof(r8_gui_boot));
    }
  }

  /* GUIDUMP2: cau truc doi tuong GUI tai 0x4ED8 sau khi boot */
  if (getenv("R8_GUIDUMP") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 3000) {
    static int gdu__;

    if (!gdu__) {
      uint32_t w__[28];
      int k__;

      gdu__ = 1;
      cpu_physical_memory_read(0x00004ED8u, w__, sizeof(w__));
      fprintf(stderr, "[r8] GUIDUMP @0x00004ED8:\n");
      for (k__ = 0; k__ < 28; k__++) {
        fprintf(stderr, "   +0x%02X = 0x%08x\n", k__ * 4, w__[k__]);
      }
    }
  }

  /* GUIWATCH: theo doi [0x4F10] (handle GUI) moi tick */
  if (getenv("R8_GUIWATCH")) {
    static uint32_t last__;
    static int seen__;
    uint32_t cur__ = 0;

    cpu_physical_memory_read(0x00004F10u, &cur__, 4);
    if (!seen__ || cur__ != last__) {
      fprintf(stderr, "[r8] GUIWATCH t=%lldms [0x4F10]=0x%08x\n",
              (long long)qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL), cur__);
      last__ = cur__;
      seen__ = 1;
    }
  }

  /* GUIDBG: handle ma GUI truy van ([0xE04749C4] + 0x38) */
  if (getenv("R8_GUIDBG") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 2500) {
    static int gd__;

    if (!gd__) {
      uint32_t p1__ = 0, v38__ = 0, obj__ = 0, obj0__ = 0;

      gd__ = 1;
      cpu_physical_memory_read(0xE04749C4u, &p1__, 4);
      fprintf(stderr, "[r8] GUIDBG [0xE04749C4]=0x%08x\n", p1__);
      if (p1__) {
        cpu_physical_memory_read(p1__ + 0x38, &v38__, 4);
        fprintf(stderr, "[r8] GUIDBG [+0x38]=0x%08x\n", v38__);
        if (v38__) {
          cpu_physical_memory_read(v38__, &obj__, 4);
          fprintf(stderr, "[r8] GUIDBG [handle]=0x%08x\n", obj__);
          if (obj__) {
            cpu_physical_memory_read(obj__, &obj0__, 4);
            fprintf(stderr,
                    "[r8] GUIDBG [obj]=0x%08x "
                    "(can < 8)\n",
                    obj0__);
          }
        }
      }
    }
  }

  /* DUMPSRAM: xem code firmware copy vao SRAM quanh 0xDFFC77A6 */
  if (getenv("R8_DUMPSRAM") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 2500) {
    static int ds__;

    if (!ds__) {
      uint8_t b__[0x40];
      int k__;

      ds__ = 1;
      cpu_physical_memory_read(0xDFFC77A6u, b__, sizeof(b__));
      fprintf(stderr, "[r8] DUMPSRAM 0xDFFC77A6:");
      for (k__ = 0; k__ < 0x40; k__++) {
        fprintf(stderr, "%s%02x", (k__ % 16) ? " " : "\n   ", b__[k__]);
      }
      fprintf(stderr, "\n");
    }
  }

  /* OBJDUMP: dump GUI object 0x4ED8..0x4F78 de xem field nao duoc cap */
  if (getenv("R8_OBJDUMP") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 2500) {
    static int od__;

    if (!od__) {
      uint32_t w__[0x28];
      int k__;

      od__ = 1;
      cpu_physical_memory_read(0x00004ED8u, w__, sizeof(w__));
      for (k__ = 0; k__ < 0x28; k__ += 4) {
        fprintf(stderr, "[r8] OBJ +0x%03x = %08x %08x %08x %08x\n", k__ * 4,
                w__[k__], w__[k__ + 1], w__[k__ + 2], w__[k__ + 3]);
      }
      {
        uint32_t pr__[8];

        cpu_physical_memory_read(0x00005A50u, pr__, sizeof(pr__));
        fprintf(stderr,
                "[r8] PRIO 0x5A50 = %08x %08x %08x %08x %08x %08x %08x %08x\n",
                pr__[0], pr__[1], pr__[2], pr__[3], pr__[4], pr__[5], pr__[6],
                pr__[7]);
      }
      {
        uint32_t ws__[16];

        cpu_physical_memory_read(0x000189FCu, ws__, sizeof(ws__));
        for (k__ = 0; k__ < 16; k__ += 4) {
          fprintf(stderr, "[r8] WINSYS +0x%02x = %08x %08x %08x %08x\n",
                  k__ * 4, ws__[k__], ws__[k__ + 1], ws__[k__ + 2],
                  ws__[k__ + 3]);
        }
      }
    }
  }

  /* POOLDUMP3: cau truc pool ma pool_alloc dung (0x000EB7A8) */
  if (getenv("R8_POOLDUMP3") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 2500) {
    static int pd3__;

    if (!pd3__) {
      uint32_t b__[32];
      int k__;

      pd3__ = 1;
      cpu_physical_memory_read(0x000EB7A8, b__, sizeof(b__));
      fprintf(stderr, "[r8] POOLDUMP3 @0x000EB7A8:\n");
      for (k__ = 0; k__ < 32; k__++) {
        fprintf(stderr, "   +0x%02X = 0x%08x\n", k__ * 4, b__[k__]);
      }
    }
  }

  /* POOLDUMP2: xem free list head cua pool (0x000D1108 / 0x000D1110) */
  if (getenv("R8_POOLDUMP2") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 1500) {
    static int pd2__;

    if (!pd2__) {
      uint32_t b1__[8], b2__[8];
      int k__;

      pd2__ = 1;
      cpu_physical_memory_read(0x000D1108, b1__, sizeof(b1__));
      cpu_physical_memory_read(0x000D1110, b2__, sizeof(b2__));
      fprintf(stderr, "[r8] POOLDUMP2 head@0x000D1108:\n");
      for (k__ = 0; k__ < 8; k__++) {
        fprintf(stderr, "   +%d = 0x%08x\n", k__ * 4, b1__[k__]);
      }
      fprintf(stderr, "[r8] POOLDUMP2 head@0x000D1110:\n");
      for (k__ = 0; k__ < 8; k__++) {
        fprintf(stderr, "   +%d = 0x%08x\n", k__ * 4, b2__[k__]);
      }
    }
  }

  /* POOLDUMP: xem struct pool cua allocator 0xE055E5C0 (0x000F395C) */
  if (getenv("R8_POOLDUMP") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 1500) {
    static int pd__;

    if (!pd__) {
      uint32_t buf__[24];
      int k__;

      pd__ = 1;
      cpu_physical_memory_read(0x000F395C, buf__, sizeof(buf__));
      fprintf(stderr, "[r8] POOLDUMP @0x000F395C:\n");
      for (k__ = 0; k__ < 24; k__++) {
        fprintf(stderr, "   +0x%02X = 0x%08x\n", k__ * 4, buf__[k__]);
      }
    }
  }

  /* MEMCHK: xac minh patch ROM con nguyen luc runtime + trang thai MMU */
  if (getenv("R8_MEMCHK")) {
    static int mc__;

    if (mc__ < 12) {
      uint16_t w__[2] = {0, 0};
      CPUState *cs__ = qemu_get_cpu(0);

      mc__++;
      cpu_physical_memory_read(0xE0100562, w__, 4);
      fprintf(stderr,
              "[r8] MEMCHK t=%" PRId64 " [0xE0100562]=0x%04X 0x%04X "
              "pc=0x%08x\n",
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL), w__[0], w__[1],
              cs__ ? (unsigned)((ARMCPU *)cs__)->env.regs[15] : 0);
    }
  }

  /* TICKBASE: bmp_init() ghi de [0x1CAD94] sau SF_LATE -> ghi lai moi tick
   * de bmp_vram_indexed luon = 0x03400000 (vung DRAM sach). */
  if (getenv("R8_IDXFB") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 2000) {
    uint32_t b__ = 0x033F8F08u;
    /* BASEDBG: in gia tri [0x1CAD94] TRUOC khi ghi de */
    static int bd__;

    if (bd__ < 8) {
      uint32_t cur__ = 0;

      cpu_physical_memory_read(0x001CAD94, &cur__, 4);
      bd__++;
      fprintf(stderr, "[r8] BASEDBG [0x1CAD94]=0x%08x -> buffer=0x%08x\n",
              cur__, cur__ + 0x70F8);
    }
    cpu_physical_memory_write(0x001CAD94, &b__, 4);
  }

  /* MEMDIFF_V1: tim framebuffer that cua ML bang cach so sanh 2 thoi diem */
  if (getenv("R8_MEMDIFF")) {
    static uint8_t *snap__;
    static int done__;
    int64_t now__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);

    if (!snap__) {
      snap__ = g_malloc0(0x200000);
    }
    if (!done__ && now__ > 5000 && now__ < 8000) {
      cpu_physical_memory_read(0x00100000, snap__, 0x200000);
    } else if (!done__ && now__ > 8000) {
      uint8_t *cur__ = g_malloc0(0x200000);
      int b__;

      done__ = 1;
      cpu_physical_memory_read(0x00100000, cur__, 0x200000);
      for (b__ = 0; b__ < 32; b__++) {
        int off__ = b__ * 0x10000, k__, n__ = 0;

        for (k__ = 0; k__ < 0x10000; k__++) {
          if (cur__[off__ + k__] != snap__[off__ + k__]) {
            n__++;
          }
        }
        if (n__ > 16) {
          fprintf(stderr, "[r8] MEMDIFF band 0x%08x (%d KB) changed=%d bytes\n",
                  (unsigned)(0x00100000 + off__), 64, n__);
        }
      }
      g_free(cur__);
    }
  }

  /* R8_FLUSH_AFTER_PATCH: sau khi patch ROM (stub FIO/DebugMsg...) phai
   * tb_flush de TB cache khong chay code cu. */
  if (getenv("R8_STUB_DBG") || getenv("R8_STUB_FIO") ||
      getenv("R8_NOP_OWNER") || getenv("R8_STUB_ASSERT") ||
      getenv("R8_STUB_FONTS") || getenv("R8_CALLWS") || getenv("R8_SD_DIR") ||
      getenv("R8_ML_XCM")) {
    static int fl__;

    if (!fl__ && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 500) {
      fl__ = 1;
      /* SF_LATE: ML da duoc load vao RAM -> gio moi patch duoc */
      if (getenv("R8_STUB_FONTS")) {
        uint16_t bxlr2__ = 0x4770;

        if (getenv("R8_FONTS_REAL")) {
          fprintf(stderr, "[r8] SF_LATE: GIU _load_fonts (R8_FONTS_REAL)\n");
        } else if (!getenv("R8_SD_DIR") && !getenv("R8_ML_XCM")) {
          cpu_physical_memory_write(0x1A16E4, &bxlr2__, 2);
          fprintf(stderr, "[r8] SF_LATE: 0x1A16E4 -> bx lr (sau load)\n");
        }
        /* VRAMFIX: bmp_vram() 0x0019FCA6 -> return 0x03400000
         *   ldr r0,[pc,#0] ; .word 0x03400000 ; bx lr */
        if (!getenv("R8_ML_XCM")) {
          uint16_t code__[3] = {0x2034u, 0x0500u, 0x4770u};
          uint8_t fill__[4096];
          uint32_t off__;
          /* movs r0,#0x34 ; lsls r0,r0,#20 ; bx lr  -> 0x03400000 */

          cpu_physical_memory_write(0x0019FCA6, code__, 6);
          for (int i__ = 0; i__ < 4096; i__++) {
            fill__[i__] = 3;
          }
          for (off__ = 0; off__ < 0x100000u; off__ += 4096) {
            cpu_physical_memory_write(0x03400000u + off__, fill__, 4096);
          }
          fprintf(stderr, "[r8] VRAMFIX: bmp_vram -> 0x03400000, "
                          "memset 3 (1MB)\n");
        }
        /* SF_LATE_GUI_BOOT: nap stub GUI som (truoc khi idle) */
        if (getenv("R8_GUI_BOOT")) {
          cpu_physical_memory_write(0x0019A000, r8_gui_boot,
                                    sizeof(r8_gui_boot));
          fprintf(stderr, "[r8] SF_LATE_GUI_BOOT: stub %u byte\n",
                  (unsigned)sizeof(r8_gui_boot));
        }
        /* PATCH_V2 + FIX3 + PATCH_MLCARD: skip when R8_ML_XCM is set
         * so ZERO bytes inside any autoexec.bin are modified. */
        if (!getenv("R8_ML_XCM")) {
          uint16_t nop__ = 0xBF00;
          uint16_t bxlr2_p__ = 0x4770;
          uint16_t mv0__[2] = {0x2000, 0x4770}; /* movs r0,#0; bx lr */
          uint16_t pop4__ = 0xBD70;             /* pop {r4,r5,r6,pc} */
          uint32_t v2__;

          cpu_physical_memory_write(0x00197440, &nop__, 2);
          cpu_physical_memory_write(0x00197442, &nop__, 2);
          cpu_physical_memory_write(0x00197010, &bxlr2_p__, 2);
          fprintf(stderr, "[r8] PATCH_MLCARD: nop 197440/197442, "
                          "startup_warning 197010 -> bx lr\n");

          /* (1) bo qua compositor_layer_setup 0x0019F96C */
          cpu_physical_memory_write(0x0019F96C, mv0__, 4);
          /* (2) bo qua winsys_sem + XimrExe tai 0x0019FD9A */
          cpu_physical_memory_write(0x0019FD9A, &pop4__, 2);
          /* (3) pNewLayer = MARV */
          v2__ = 0x03010000u;
          cpu_physical_memory_write(0x001CA988, &v2__, 4);
          fprintf(stderr, "[r8] PATCH_V2: compositor 19F96C->0, "
                          "19FD9A->pop, pNewLayer=0x03010000\n");
          {
            /* FIX3: bmp_vram_indexed = [0x1CAD94] + 0x70F8
             * -> dat [0x1CAD94] = 0x033F8F08 de ket qua = 0x03400000
             * (vung DRAM sach, khong bi .bss/heap DryOS ghi de). */
            uint32_t base__ = 0x033F8F08u;
            uint8_t fill__[4096];
            uint32_t off__;

            cpu_physical_memory_write(0x001CAD94, &base__, 4);
            for (int i__ = 0; i__ < 4096; i__++) {
              fill__[i__] = 3;
            }
            for (off__ = 0; off__ < 0x7E900u; off__ += 4096) {
              cpu_physical_memory_write(0x03400000u + off__, fill__, 4096);
            }
            fprintf(stderr, "[r8] FIX3: bmp buffer -> 0x03400000, "
                            "memset 3, LUT 0x1CA990\n");
          }
        }
      }
      /* R8_SD_DIR: host-directory SD FIO via MMIO @ 0xD0090000
       * (takes precedence over legacy R8_FIO_EMU). */
      if (getenv("R8_SD_DIR")) {
        static const uint8_t sd_stub_tmpl__[32] = {
            0x10, 0xb5, 0x40, 0xf2, 0x00, 0x04, 0xcd, 0xf2, 0x09, 0x04, 0x60,
            0x60, 0xa1, 0x60, 0xe2, 0x60, 0x23, 0x61, 0x02, 0x98, 0x60, 0x61,
            0x00, 0x20, 0x20, 0x60, 0x20, 0x68, 0x61, 0x69, 0x10, 0xbd,
        };
        static const uint32_t sd_fn_addrs__[10] = {
            0xE08524F8u, /* 0: _FIO_OpenFile      */
            0xE0853A6Eu, /* 1: FIO_CloseFile      */
            0xE0852A60u, /* 2: _FIO_ReadFile      */
            0xE0852E4Eu, /* 3: FIO_SeekSkipFile   */
            0xE0853D20u, /* 4: _FIO_GetFileSize64 */
            0xE085521Cu, /* 5: _FIO_FindFirstEx   */
            0xE085532Eu, /* 6: FIO_FindNextEx     */
            0xE08553EEu, /* 7: FIO_FindClose      */
            0xE08526B0u, /* 8: _FIO_CreateFile    */
            0xE0852F14u, /* 9: _FIO_WriteFile     */
        };
        /* IBus FIO stubs live at 0xE0046180+ (op 11, 12) so 0xE0046140 (op 10)
         * stays reserved for R8_PF3_SIM's _prop_request_change trampoline. */
        static const struct {
          uint32_t op;
          uint32_t saddr;
          uint32_t faddr;
        } sd_ibus_fns__[2] = {
            {11u, 0xE0046180u, 0xE08530B8u}, /* FIO_WriteFileIBus */
            {12u, 0xE00461A0u, 0xE0852D40u}, /* FIO_ReadFileIBus  */
        };
        uint32_t op__;

        for (op__ = 0; op__ < 10u; op__++) {
          uint8_t stub__[32];
          uint32_t saddr__ = 0xE0046000u + op__ * 32u;
          uint32_t faddr__ = sd_fn_addrs__[op__];
          uint32_t tgt__ = saddr__ + 1u;
          uint8_t ven__[10];
          size_t vlen__ = 0;

          memcpy(stub__, sd_stub_tmpl__, sizeof(stub__));
          stub__[22] = (uint8_t)op__;
          cpu_physical_memory_write(saddr__, stub__, sizeof(stub__));
          if (faddr__ & 2u) {
            ven__[vlen__++] = 0x00;
            ven__[vlen__++] = 0xBF; /* nop to align 4 */
          }
          ven__[vlen__++] = 0xDF;
          ven__[vlen__++] = 0xF8;
          ven__[vlen__++] = 0x00;
          ven__[vlen__++] = 0xF0;
          stl_le_p(ven__ + vlen__, tgt__);
          vlen__ += 4;
          cpu_physical_memory_write(faddr__, ven__, vlen__);
        }
        for (op__ = 0; op__ < 2u; op__++) {
          uint8_t stub__[32];
          uint32_t saddr__ = sd_ibus_fns__[op__].saddr;
          uint32_t faddr__ = sd_ibus_fns__[op__].faddr;
          uint32_t tgt__ = saddr__ + 1u;
          uint8_t ven__[10];
          size_t vlen__ = 0;

          memcpy(stub__, sd_stub_tmpl__, sizeof(stub__));
          stub__[22] = (uint8_t)sd_ibus_fns__[op__].op;
          cpu_physical_memory_write(saddr__, stub__, sizeof(stub__));
          if (faddr__ & 2u) {
            ven__[vlen__++] = 0x00;
            ven__[vlen__++] = 0xBF;
          }
          ven__[vlen__++] = 0xDF;
          ven__[vlen__++] = 0xF8;
          ven__[vlen__++] = 0x00;
          ven__[vlen__++] = 0xF0;
          stl_le_p(ven__ + vlen__, tgt__);
          vlen__ += 4;
          cpu_physical_memory_write(faddr__, ven__, vlen__);
        }
        fprintf(stderr,
                "[r8] SD_DIR: %s -> 10 FIO + 2 IBus stubs @ 0xE0046000\n",
                getenv("R8_SD_DIR"));
      }
      if (getenv("R8_PF3_SIM")) {
        /* Non-invasive tap on _prop_request_change (0xE085AFDE): logs & parses
         * PROP_PC_FLAVOR1_PARAM (0x04010001) + PROP_WBS_BA/GM via op=10, then
         * executes original 10-byte prologue and resumes at 0xE085AFE9. */
        static const uint8_t pf3_tramp__[44] = {
            0x1f, 0xb5, 0x40, 0xf2, 0x00, 0x04, 0xcd, 0xf2, 0x09, 0x04, 0x60,
            0x60, 0xa1, 0x60, 0xe2, 0x60, 0x0a, 0x20, 0x20, 0x60, 0xbd, 0xe8,
            0x1f, 0x40, 0x2d, 0xe9, 0xf8, 0x43, 0x80, 0x46, 0x02, 0xf1, 0x0c,
            0x05, 0x00, 0xbf, 0xdf, 0xf8, 0x00, 0xf0, 0xe9, 0xaf, 0x85, 0xe0,
        };
        static const uint8_t pf3_ven__[10] = {
            0x00, 0xbf, 0xdf, 0xf8, 0x00, 0xf0, 0x41, 0x61, 0x04, 0xe0,
        };

        cpu_physical_memory_write(0xE0046140u, pf3_tramp__, sizeof(pf3_tramp__));
        cpu_physical_memory_write(0xE085AFDEu, pf3_ven__, sizeof(pf3_ven__));
        fprintf(stderr,
                "[PF3_SIM] installed non-invasive _prop_request_change tap @ "
                "0xE085AFDE -> 0xE0046140\n");
      }
          if (getenv("R8_XPAN_NATIVE")) {
        /* Patch GetMultishotCropInfo (0xE066CC86..0xE066CC8D) 16:9 multiplier
         * from *27/32 (0.84375) to *18/32 (0.5625, XPan 2.67:1) in ROM copy:
         *   0xE066CC86: add.w r0, r0, r0, lsl #3  (*9, unchanged)
         *   0xE066CC8A: lsls  r0, r0, #1; nop     (*2 -> *18 total!) */
        static const uint8_t xpan_mul__[4] = {0x40, 0x00, 0x00, 0xbf};

        cpu_physical_memory_write(0xE066CC8Au, xpan_mul__, sizeof(xpan_mul__));
        fprintf(stderr,
                "[XPAN_NATIVE] patched 16:9 ratio @ 0xE066CC8A (27/32 -> 18/32) "
                "+ native 2.71:1 sensor mask under XCM[0]\n");
      }
      if (!getenv("R8_SD_DIR") && getenv("R8_FIO_EMU")) {
        /* patch truc tiep 5 ham FIO cua firmware (co loc "FONT") */
        static const uint32_t fio_map__[5][3] = {
            {0xE08524F8u, 0x00u, 56u}, /* OpenFile  */
            {0xE0853A6Eu, 0x38u, 4u},  /* CloseFile */
            {0xE0853D20u, 0x3Cu, 56u}, /* GetSize64 */
            {0xE0852E4Eu, 0x74u, 4u},  /* SeekSkip  */
            {0xE0852A60u, 0x78u, 52u}, /* ReadFile  */
        };
        uint32_t zero__ = 0;
        int i__;

        cpu_physical_memory_write(0x00120000, r8_fio_code, sizeof(r8_fio_code));
        cpu_physical_memory_write(0x00130000, r8_mini_rbf, sizeof(r8_mini_rbf));
        cpu_physical_memory_write(0x00140000, &zero__, 4);
        for (i__ = 0; i__ < 5; i__++) {
          cpu_physical_memory_write(fio_map__[i__][0],
                                    r8_fio_code + fio_map__[i__][1],
                                    fio_map__[i__][2]);
        }
        fprintf(stderr,
                "[r8] FIO_EMU: font@0x130000 (%u B), 5 ham FIO "
                "patched (filter FONT)\n",
                (unsigned)sizeof(r8_mini_rbf));
      }
      if (getenv("R8_ML_XCM")) {
        static const uint8_t ximr_ret0__[4] = {
            0x00, 0x20, 0x70, 0x47, /* movs r0,#0; bx lr */
        };

        cpu_physical_memory_write(0xE01AC2C8u, ximr_ret0__,
                                  sizeof(ximr_ret0__));
        fprintf(stderr, "[r8] ML_XCM: zero ML binary patches; "
                        "stubbed Canon XimrExe @ 0xE01AC2C8 -> 0\n");
      }
      tb_flush(first_cpu);
      fprintf(stderr, "[r8] FLUSH_AFTER_PATCH: tb_flush da goi\n");
    }
  }

  /* R8_SEED_XCM: cap XCM + MARV de rgb_vram_preinit() thay VRAM */
  if (getenv("R8_SEED_XCM") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 2000) {
    /* RESEED_IF_ZERO: firmware co the xoa cac global nay sau khi ta seed
     * -> seed lai neu [_rgb_vram_info] == 0 (an toan, khong de len gia tri
     * that). */
    static int rsz__;
    {
      uint32_t chk__ = 0;

      cpu_physical_memory_read(0x18AF8, &chk__, 4);
      if (chk__ == 0) {
        r8_seeded__ = 0;
        if (!rsz__) {
          rsz__ = 1;
          fprintf(stderr, "[r8] RESEED_IF_ZERO: [0x18AF8]==0 -> seed lai\n");
        }
      }
    }
  }
  if (getenv("R8_SEED_XCM") && !r8_seeded__ &&
      qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 2000) {
    r8_seeded__ = 1;
    uint32_t xcm = 0x03000000u, marv = 0x03010000u, bmp = 0x03100000u, v;

    v = marv;
    cpu_physical_memory_write(0x18AF8, &v, 4);
    v = xcm;
    cpu_physical_memory_write(0x145950, &v, 4);
    v = marv;
    cpu_physical_memory_write(xcm + 0x1658, &v, 4);
    v = 1;
    cpu_physical_memory_write(0x10340, &v, 4);
    v = 0x5652414Du;
    cpu_physical_memory_write(marv + 0x00, &v, 4);
    v = bmp;
    cpu_physical_memory_write(marv + 0x04, &v, 4);
    v = 900;
    cpu_physical_memory_write(marv + 0x1C, &v, 4);
    v = 600;
    cpu_physical_memory_write(marv + 0x20, &v, 4);
    /* LEDDRV_INIT: LEDDrv.c:843 assert tru khi [0x4804]==1 */
    v = 1;
    cpu_physical_memory_write(0x4804, &v, 4);
    /* KRL_ID: LEDDrv goi KerRLock([0x4804+0x2C]=[0x4830]) -> phai nonzero &
     * even */
    v = getenv("R8_KRL_ID") ? (uint32_t)strtoul(getenv("R8_KRL_ID"), NULL, 0)
                            : 0x00160006u;
    cpu_physical_memory_write(0x4830, &v, 4);
    /* LEDTAB: [0x482C] = con tro bang hash cua LEDDrv (dang NULL) */
    {
      uint32_t tab__ = 0x03300000u, z__[64] = {0};
      uint32_t ent__ = 0x00160006u;

      /* ENT1: count = 0, slot 0 co field +4 = handle lock that */
      cpu_physical_memory_write(0x03300000, z__, sizeof(z__));
      cpu_physical_memory_write(0x03300000 + 4, &ent__, 4);
      cpu_physical_memory_write(0x482C, &tab__, 4);
    }
    /* RESTAB da TAT: DryOS tu khoi tao bang that 81 entry */
    if (0) {
      uint32_t z__[8] = {0};
      uint32_t cnt__ = 1, bas__ = 0x03200000u;

      cpu_physical_memory_write(0x03200000, z__, sizeof(z__));
      cpu_physical_memory_write(0x4498, &cnt__, 4);
      cpu_physical_memory_write(0x5A98, &bas__, 4);
      /* OWNER: entry[+0x10] phai == [0x1028] (task hien tai) */
      {
        uint32_t own__ = 0;

        cpu_physical_memory_read(0x1028, &own__, 4);
        cpu_physical_memory_write(0x03200010, &own__, 4);
      }
    }
  }

  /* R8_INTC_IRQ_GEN: sau boot, bao IRQ dinh ky cho Marius INTC
   * (firmware ACK roi cho IRQ that -> phai sinh lai moi vong). */
  if (getenv("R8_INTC_IRQ_GEN")) {
    static int64_t gt__;

    if (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 3000 &&
        qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) - gt__ > 50) {
      gt__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
      r8_intc_pending = (uint32_t)strtoul(getenv("R8_INTC_IRQ_GEN"), NULL, 0);
      {
        static int gl__;

        if (gl__ < 6) {
          gl__++;
          fprintf(stderr, "[r8] IRQ_GEN#%d: pending=0x%08x\n", gl__,
                  (unsigned)r8_intc_pending);
        }
      }
    }
  }

  /* R8_PATCH_CHECK: doc 4 byte tai cho da patch khi guest dang chay */
  if (getenv("R8_ML_LATE")) {
    static int pc__;

    if (!pc__) {
      static const uint8_t stub2__[10] = {
          0xdf, 0xf8, 0x02, 0xf0, 0x00, 0xbf, 0x01, 0x00, 0x80, 0x00,
      };
      uint8_t chk__[4] = {0};

      pc__ = 1;
      /* R8_LATE_WRITE: ghi stub SAU khi ROM da nap (truoc day bi ghi de) */
      cpu_physical_memory_write(0xE013FED4, stub2__, sizeof(stub2__));
      /* R8_LATE_FLUSH: xoa TB cache de stub duoc dich lai */
      tb_flush(qemu_get_cpu(0));
      cpu_physical_memory_read(0xE013FED4, chk__, 4);
      fprintf(stderr, "[r8] PATCH_CHECK 0xE013FED4: %02x %02x %02x %02x\n",
              chk__[0], chk__[1], chk__[2], chk__[3]);
    }
  }

  /* R8_MMU_LOG: in trang thai MMU cua CPU0 moi 2.5s */
  if (getenv("R8_MMU_LOG")) {
    static int64_t mt__;

    if (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) - mt__ > 2500) {
      CPUState *c__ = qemu_get_cpu(0);

      mt__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
      if (c__) {
        CPUARMState *e__ = &ARM_CPU(c__)->env;

        fprintf(stderr,
                "[r8] MMU: M=%d TTBR0=0x%08x TTBCR=0x%08x cpsr=0x%08x\n",
                (int)((e__->cp15.sctlr_el[1] >> 0) & 1),
                (unsigned)e__->cp15.ttbr0_el[1],
                (unsigned)e__->cp15.tcr_el[1].raw_tcr,
                (unsigned)e__->uncached_cpsr);
      }
    }
  }

  /* R8_CORE_SUM: checksum vung ML core 0x1905D0..+0x1000 luc 5s */
  if (getenv("R8_CORE_SUM")) {
    static int cs__;

    if (!cs__ && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 5000) {
      uint32_t b__[1024];
      uint32_t s__ = 0;
      int i__;

      cs__ = 1;
      cpu_physical_memory_read(0x1905D0, b__, sizeof(b__));
      for (i__ = 0; i__ < 1024; i__++) {
        s__ = s__ * 31u + b__[i__];
      }
      fprintf(stderr, "[r8] CORE_SUM 0x1905D0..+0x1000 = 0x%08x\n", s__);
    }
  }

  /* R8_ML_JUMP_MS: boot firmware xong roi moi nhay vao ML */
  {
    const char *jm__ = getenv("R8_ML_JUMP_MS");

    if (jm__) {
      static int mj__;
      int64_t at__ = atoi(jm__);

      if (!mj__ && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > at__) {
        CPUState *c0__ = qemu_get_cpu(0);

        mj__ = 1;
        if (c0__) {
          c0__->halted = 0; /* danh thuc CPU khoi WFI */
          cpu_set_pc(c0__, 0x800001u);
          cpu_interrupt(c0__, CPU_INTERRUPT_HARD);
          qemu_cpu_kick(c0__);
          fprintf(stderr, "[r8] ML JUMP tai %lld ms -> PC=0x800001\n",
                  (long long)qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL));
        }
      }
    }
  }

  /* R8_ROM_SUM: checksum vung ROM 0xE0100000..+0x1000 luc 8s */
  if (getenv("R8_ROM_SUM")) {
    static int rs__;

    if (!rs__ && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 8000) {
      uint32_t buf__[1024];
      uint32_t sum__ = 0;
      int i__;

      rs__ = 1;
      cpu_physical_memory_read(0xE0100000, buf__, sizeof(buf__));
      for (i__ = 0; i__ < 1024; i__++) {
        sum__ = sum__ * 31u + buf__[i__];
      }
      fprintf(stderr, "[r8] ROM_SUM 0xE0100000..+0x1000 = 0x%08x\n", sum__);
    }
  }
  /* R8_KEEP_BXLR: khoi phuc "bx lr" trong vung pwrsleep de _request_RPC tra ve
   * ngay */
  if (getenv("R8_KEEP_BXLR")) {
    static uint8_t *buf__;
    int k__;

    if (!buf__) {
      buf__ = g_malloc(0x1000);
      for (k__ = 0; k__ < 0x1000; k__ += 2) {
        buf__[k__] = 0x70;
        buf__[k__ + 1] = 0x47;
      }
    }
    for (k__ = 0; k__ < 0x2000; k__ += 0x1000) {
      cpu_physical_memory_write(0xDFFC7000 + k__, buf__, 0x1000);
    }
  }

  /* R8_FAKE_FRAME: tao khung hinh TONG HOP de kiem chung duong hien thi */
  if (getenv("R8_FAKE_FRAME")) {
    static int ff__;

    if (!ff__ && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 1000) {
      const uint32_t W = 640, H = 480;
      const uint32_t FB = 0x02000000, DESC = 0x02040000;
      uint32_t *px = g_new0(uint32_t, W *H);
      uint32_t i;
      uint32_t d[16];

      for (i = 0; i < W * H; i++) {
        uint32_t x = i % W, y = i / W;

        px[i] = ((x >> 5) + (y >> 5)) & 1 ? 0x00FF8000 : 0x000040C0;
      }
      cpu_physical_memory_write(FB, px, W * H * 4);
      g_free(px);

      memset(d, 0, sizeof(d));
      d[0] = 0x5652414D; /* signature 'MARV' */
      d[1] = FB;         /* bitmap */
      d[7] = W;          /* +0x1C width */
      d[8] = H;          /* +0x20 height */
      cpu_physical_memory_write(DESC, d, sizeof(d));

      {
        uint32_t ptr = DESC;

        cpu_physical_memory_write(0x18AF8, &ptr, 4);
      }
      fprintf(stderr, "[r8] R8_FAKE_FRAME: desc=0x%08x fb=0x%08x %ux%u\n", DESC,
              FB, W, H);
      ff__ = 1;
    }
    /* R8_FB_KEEP: ghi lai con tro MOI tick (firmware xoa _rgb_vram_info) */
    {
      uint32_t ptr2__ = 0x02040000;

      cpu_physical_memory_write(0x18AF8, &ptr2__, 4);
    }
  }

  /* R8_WATCH4000: bao lan dau [0x4000] tro thanh khac 0 */
  {
    static int w4__;
    uint32_t v4__ = 0;

    cpu_physical_memory_read(0x4000, &v4__, 4);
    if (!w4__ && v4__ != 0) {
      fprintf(stderr, "[r8] WATCH4000: [0x4000]=0x%08x tai %lld ms\n", v4__,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL));
      w4__ = 1;
    }
  }

  /* R8_R4DUMP: do r4 khi core-1 chay toi vung RPC 0xDFFC7340 */
  if (getenv("R8_R4DUMP")) {
    static int r4done__;

    if (!r4done__) {
      CPUState *c1__ = qemu_get_cpu(1);

      if (c1__ && ARM_CPU(c1__)->env.regs[15] == 0xDFFC7340) {
        ARMCPU *a1__ = ARM_CPU(c1__);

        fprintf(stderr,
                "[r8] R4DUMP: r4=0x%08x r0=0x%08x r1=0x%08x r2=0x%08x "
                "r3=0x%08x lr=0x%08x\n",
                a1__->env.regs[4], a1__->env.regs[0], a1__->env.regs[1],
                a1__->env.regs[2], a1__->env.regs[3], a1__->env.regs[14]);
        r4done__ = 1;
      }
    }
  }

  /* R8_START_CORE1: khoi dong core-1 (thu nghiem xem co ghi 0x4000 khong) */
  if (getenv("R8_START_CORE1")) {
    static int started1__;

    if (!started1__ && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 500) {
      CPUState *c1__ = qemu_get_cpu(1);

      if (c1__) {
        ARM_CPU(c1__)->env.cp15.sctlr_el[1] |= (1u << 30);
        cpu_set_pc(c1__, 0xE0100001);
        fprintf(stderr, "[r8] R8_START_CORE1 -> pc1 = 0xE0100001\n");
      }
      started1__ = 1;
    }
  }

  /* R8_HANDLER4000: dat handler gia tai RAM 0x4000 (bx lr tai 0x3000) */
  if (getenv("R8_HANDLER4000")) {
    static int done4000;

    if (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) >= 0) {
      uint8_t ret[] = {0x70, 0x47}; /* bx lr (Thumb) */
      uint32_t ptr = 0x3001;
      uint32_t v = 0;

      cpu_physical_memory_write(0x3000, ret, sizeof(ret));
      cpu_physical_memory_read(0x4000, &v, 4);
      if (v == 0) {
        cpu_physical_memory_write(0x4000, &ptr, 4);
        if (!done4000) {
          fprintf(stderr, "[r8] R8_HANDLER4000 -> [0x4000]=0x3001\n");
          done4000 = 1;
        }
      }
    }
  }

  /* R8_TE_TICK: bang vector la Thumb -> phai giu SCTLR.TE=1 moi tick */
  for (int ci__ = 0; ci__ < 2; ci__++) {
    CPUState *c__ = qemu_get_cpu(ci__);

    if (c__) {
      ARM_CPU(c__)->env.cp15.sctlr_el[1] |= (1u << 30);
    }
  }

  static int scanned;
  static int panic_logged;
  CPUState *c0 = qemu_get_cpu(0);
  CPUState *c1 = qemu_get_cpu(1);

  /* Probe panic doc lap (khong nam trong r8_intc_tick de khong bi tat theo) */
  if (c0 && !panic_logged) {
    uint32_t pc = (uint32_t)ARM_CPU(c0)->env.regs[15];

    if (pc >= 0xE0258F70 && pc <= 0xE0258F80) {
      panic_logged = 1;
      uint32_t cpsr0 = cpsr_read(&ARM_CPU(c0)->env);

      fprintf(stderr,
              "[r8] PANIC_TIME: pc0=0x%08x tai %lld ms cpsr=0x%08x "
              "mode=%u lr=0x%08x sp=0x%08x\n",
              pc, (long long)qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL),
              (unsigned)cpsr0, (unsigned)(cpsr0 & 0x1F),
              (unsigned)ARM_CPU(c0)->env.regs[14],
              (unsigned)ARM_CPU(c0)->env.regs[13]);
    }
  }

  if (getenv("R8_FORCE_CORE1") && r8_gic_global &&
      !r8_gic_global->core1_released &&
      qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 800) {
    fprintf(stderr, "[r8] R8_FORCE_CORE1 -> release core1\n");
    r8_release_core1(r8_gic_global);
  }

  if (!scanned && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 4000) {
    scanned = 1;
    r8_scan_marv();
  }

  if (c0) {
    uint32_t cs = cpsr_read(&ARM_CPU(c0)->env);

    {
      static int hp__;
      uint32_t p__ = ARM_CPU(qemu_get_cpu(0))->env.regs[15];

      if (!hp__ && p__ == 0xE086C648) {
        uint32_t a__ = 0, b__ = 0;

        hp__ = 1;
        cpu_physical_memory_read(0x4000, &a__, 4);
        cpu_physical_memory_read(0x4004, &b__, 4);
        fprintf(stderr, "[r8] HALT4000: [0x4000]=0x%08x [0x4004]=0x%08x\n", a__,
                b__);
        {
          int k__;
          uint32_t w__[8];

          cpu_physical_memory_read(0xDFFC7340, w__, sizeof(w__));
          fprintf(stderr, "[r8] RPC7340:");
          for (k__ = 0; k__ < 8; k__++) {
            fprintf(stderr, " %08x", w__[k__]);
          }
          fprintf(stderr, "\n");
          cpu_physical_memory_read(0xDFFC7520, w__, sizeof(w__));
          fprintf(stderr, "[r8] RPC7520:");
          for (k__ = 0; k__ < 8; k__++) {
            fprintf(stderr, " %08x", w__[k__]);
          }
          fprintf(stderr, "\n");
        }
      }
    }

    fprintf(stderr, "[r8] pc0=0x%08x cpsr=0x%08x I=%u T=%u%s",
            (unsigned)ARM_CPU(c0)->env.regs[15], (unsigned)cs,
            (unsigned)((cs >> 7) & 1), (unsigned)((cs >> 5) & 1),
            c0->halted ? "(halt)" : "");
  }
  /* Phat hien CPU0 nhay vao RAM (chay NOP qua vung 0) */
  if (c0) {
    static int badjump_logged;
    uint32_t p0 = (uint32_t)ARM_CPU(c0)->env.regs[15];

    if (!badjump_logged && p0 >= 0x00100000 && p0 < 0x40000000) {
      badjump_logged = 1;
      uint32_t mem[8];

      cpu_physical_memory_read(p0, mem, sizeof(mem));
      fprintf(stderr,
              "[r8] BADJUMP: pc0=0x%08x vbar=0x%08x lr=0x%08x cpsr=0x%08x\n"
              "[r8] MEM@pc0: %08x %08x %08x %08x  %08x %08x %08x %08x\n",
              p0, (unsigned)ARM_CPU(c0)->env.cp15.vbar_el[1],
              (unsigned)ARM_CPU(c0)->env.regs[14],
              (unsigned)cpsr_read(&ARM_CPU(c0)->env), (unsigned)mem[0],
              (unsigned)mem[1], (unsigned)mem[2], (unsigned)mem[3],
              (unsigned)mem[4], (unsigned)mem[5], (unsigned)mem[6],
              (unsigned)mem[7]);
    }
  }

  if (c1) {
    uint32_t pc1 = (uint32_t)ARM_CPU(c1)->env.regs[15];
    fprintf(stderr, " pc1=0x%08x%s", pc1, c1->halted ? "(halt)" : "");
    if (pc1 >= 0xE034D6A0 && pc1 < 0xE034D6E0) {
      /* CPU1 dang o bang vector -> in LR (dia chi fault) + CPSR */
      fprintf(stderr, "\n[r8] CPU1 in vector: lr=0x%08x sp=0x%08x cpsr=0x%08x",
              (unsigned)ARM_CPU(c1)->env.regs[14],
              (unsigned)ARM_CPU(c1)->env.regs[13],
              (unsigned)cpsr_read(&ARM_CPU(c1)->env));
    } else if (pc1 >= 0x49235000 && pc1 < 0x49235100) {
      /* CPU1 da vao safe-loop cua vector -> cho biet exception nao */
      uint32_t cpsr1 = cpsr_read(&ARM_CPU(c1)->env);
      fprintf(
          stderr,
          "\n[r8] CPU1 in safe-loop: lr=0x%08x sp=0x%08x cpsr=0x%08x mode=%u",
          (unsigned)ARM_CPU(c1)->env.regs[14],
          (unsigned)ARM_CPU(c1)->env.regs[13], (unsigned)cpsr1,
          (unsigned)(cpsr1 & 0x1F));
    }
  }
  fprintf(stderr, "\n");
  timer_mod(r8_pc_timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 2000);
}

static uint64_t r8_dbguart_read(void *opaque, hwaddr addr, unsigned size) {
  (void)opaque;
  (void)size;
  switch (addr & 0xFFF) {
  case 0x08:
    return r8_dbguart_cfg08;
  case 0x10:
    return r8_dbguart_div10;
  case 0x14:
    return 2; /* bit1 = TX san sang */
  case 0x18:
    return r8_dbguart_ctl18;
  default:
    return 0;
  }
}

static void r8_dbguart_write(void *opaque, hwaddr addr, uint64_t val,
                             unsigned size) {
  (void)opaque;
  (void)size;
  switch (addr & 0xFFF) {
  case 0x00: {
    uint8_t ch = val & 0xFF;
    if (ch) {
      fputc(ch, stderr);
      fflush(stderr);
    }
    break;
  }
  case 0x08:
    r8_dbguart_cfg08 = (uint32_t)val;
    break;
  case 0x10:
    r8_dbguart_div10 = (uint32_t)val;
    break;
  case 0x18:
    r8_dbguart_ctl18 = (uint32_t)val;
    break;
  default:
    break;
  }
}

static const MemoryRegionOps r8_dbguart_ops = {
    .read = r8_dbguart_read,
    .write = r8_dbguart_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/*
 * =========================================================================
 * R8 INTC phu @ 0xD2310000 (va 0xD2330000) — do tu code 0xE01706E4..0xE0170738
 *
 * Vong lap khoi tao cua firmware:
 *     for (i = 0; i < 2; i++) {
 *         b = table[i];              // 0xD2310000 va 0xD2330000
 *         *(b + 0xF0C0) = 1;
 *         *(b + 0xA200) = 1;         // control/pending
 *         *(b + 0xB074) = 8;
 *         r = *(b + 0xA200);         // doc lai
 *     }
 * va luc gui message:  *(b + 0xA010) = id;
 *
 * Model: vung 0x10000 tai R8_INTC_BASE, xu ly 4 offset tren.
 * TODO(R8): y nghia that cua +0xB074 / +0xF0C0 chua ro.
 * =========================================================================
 */
static MemoryRegion r8_intc_mr;
static MemoryRegion r8_intc2_mr; /* R8_INTC_AFTER_STUB3 */
static MemoryRegion r8_intc3_mr;
static uint32_t r8_intc_msg;
static uint32_t r8_intc_pending;
static uint32_t r8_intc_b074;
static uint32_t r8_intc_f0c0;

static uint64_t r8_intc_read(void *opaque, hwaddr addr, unsigned size) {
  (void)opaque;
  (void)size;
  {
    static int rdl__;

    if (rdl__ < 30) {
      rdl__++;
      {
        uint32_t pc__ = 0;

        if (current_cpu) {
          pc__ = (uint32_t)((CPUARMState *)current_cpu->env_ptr)->regs[15];
        }
        fprintf(stderr, "[r8] INTRD PC=0x%08x +0x%04x\n", pc__,
                (unsigned)(addr & 0xFFFF));
      }
    }
  }
  switch (addr & 0xFFFF) {
  case 0xA000:
    /* R8_A000_ID: Marius INTC tra sub_intid (14 = timer ch0) */
    if (getenv("R8_A000_ID")) {
      return (uint32_t)strtoul(getenv("R8_A000_ID"), NULL, 0);
    }
    return 0;
  case 0xA010:
    return r8_intc_msg;
  case 0xA200:
    /* R8_PEND_READ: ep tra ve 1 de vong poll thoat */
    if (getenv("R8_PEND_READ")) {
      static int pr__;

      if (!pr__) {
        pr__ = 1;
        fprintf(stderr, "[r8] PEND_READ: tra 1 cho 0xA200\n");
      }
      return 1;
    }
    return r8_intc_pending;
  case 0xB074:
    return r8_intc_b074;
  case 0xF0C0:
    return r8_intc_f0c0;
  default:
    return 0;
  }
}

static void r8_intc_write(void *opaque, hwaddr addr, uint64_t val,
                          unsigned size) {
  (void)opaque;
  (void)size;
  {
    static int wrl__;

    if (wrl__ < 25) {
      wrl__++;
      fprintf(stderr, "[r8] INTRWLOG: +0x%04x <= 0x%08x\n",
              (unsigned)(addr & 0xFFFF), (unsigned)val);
    }
  }
  switch (addr & 0xFFFF) {
  case 0xA010:
    r8_intc_msg = (uint32_t)val;
    r8_intc_pending = 1;
    break;
  case 0xA200:
    /* R8_A200_LATCH: ghi gia tri nao thi doc tra lai gia tri do */
    r8_intc_pending = (uint32_t)val;
    break;
    if (val) {
      r8_intc_pending = 0;
    }
    break;
  case 0xB074:
    r8_intc_b074 = (uint32_t)val;
    break;
  case 0xF0C0:
    r8_intc_f0c0 = (uint32_t)val;
    break;
  default:
    break;
  }
}

/*
 * Marius timer tick: r6-bionic ket luan OS tick den tu day (SPI 32/33).
 * Khong co tick -> scheduler khong chay -> spinlock timeout -> panic(64,6).
 */
static R8GicState *r8_intc_gic;
static QEMUTimer *r8_intc_tick_timer;
static int r8_intc_tick_irq = 32;
static int64_t r8_intc_tick_start; /* chi bom IRQ sau moc nay (ms) */
static int r8_intc_tick_ms = 1;    /* chu ky tick (ms) */

static void r8_intc_tick(void *opaque) {
  CPUState *c0 = qemu_get_cpu(0);

  (void)opaque;

  if (r8_intc_gic &&
      qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) >= r8_intc_tick_start) {
    r8_gic_raise(r8_intc_gic, r8_intc_tick_irq);
  }
  /* WAKE_SCAN: thu lan luot cac IRQ de tim nguon danh thuc CPU */
  if (getenv("R8_WAKE_SCAN") && r8_intc_gic) {
    static int ws__;

    r8_gic_raise(r8_intc_gic, ws__ % 96);
    if (ws__ < 96 * 3) {
      fprintf(stderr, "[r8] WAKE irq=%d\n", ws__ % 96);
    }
    ws__++;
  }
  /* KICK: danh thuc CPU dang ngu trong wfi (firmware da mask IRQ) */
  if (getenv("R8_KICK") && c0 && c0->halted) {
    static int kc__;

    c0->halted = 0;
    c0->interrupt_request |= CPU_INTERRUPT_HARD;
    cpu_interrupt(c0, CPU_INTERRUPT_HARD);
    kc__++;
    if (kc__ <= 5 || (kc__ % 100) == 0) {
      fprintf(stderr, "[r8] KICK %d\n", kc__);
    }
  }
  timer_mod(r8_intc_tick_timer,
            qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + r8_intc_tick_ms);
}

static const MemoryRegionOps r8_intc_ops = {
    .read = r8_intc_read,
    .write = r8_intc_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/*
 * =========================================================================
 * R8 timer block @ 0xC0210000 — cung layout voi DIGIC 4
 * (hw/arm/digic.c: DIGIC4_TIMER_BASE(n) = 0xc0210000 + n*0x100)
 *
 * Firmware (0xE010DA00..0xE010DA08):
 *     ldr r0,[0xE010DA9C]      ; = 0xC0210000
 *     add r0, r2               ; + (kenh << 8)
 *     str 0x80000000,[r0,#0]   ; bat dau
 *     ldr r1,[r0,#0]
 *     cmp r1,#0
 *     blt  <lap>               ; cho bit31 CLEAR
 *
 * Model: ghi bit31 -> coi nhu timer xong ngay, bit31 bi xoa.
 * (Trong harness Unicorn ta da phai poke dung cho nay de boot di tiep.)
 * =========================================================================
 */
#define R8_TIMER2_CHANS 16
#define R8_TIMER2_STRIDE 0x100

static MemoryRegion r8_timer2_mr;
static uint32_t r8_timer2_ctl[R8_TIMER2_CHANS];
static uint32_t r8_timer2_rel[R8_TIMER2_CHANS];

static QEMUTimer *r8_t2_timer[R8_TIMER2_CHANS];
static uint32_t r8_t2_period[R8_TIMER2_CHANS]; /* us */
static int r8_t2_active[R8_TIMER2_CHANS];
static uint32_t r8_t2_pending[R8_TIMER2_CHANS];
static int r8_t2_irq_base = -1;

static uint64_t r8_timer2_read(void *opaque, hwaddr addr, unsigned size) {
  {
    static int logged;
    if (getenv("R8_T2LOG") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 150 &&
        logged < 40) {
      logged++;
      fprintf(stderr, "[r8] TIMER read  0x%08x t=%lld\n",
              (unsigned)(R8_TIMER_BASE + addr),
              (long long)qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL));
    }
  }

  unsigned ch = (addr / R8_TIMER2_STRIDE) & (R8_TIMER2_CHANS - 1);
  unsigned off = addr & (R8_TIMER2_STRIDE - 1);

  (void)opaque;
  (void)size;
  switch (off) {
  case 0x00:
    /* R8_TMR31: firmware ghi bit31 de bat dau, roi poll cho bit31 CLEAR.
     * Tra ve bit31 = 0 (da xong) va xoa trong trang thai -> tranh poll vo han.
     */
    r8_timer2_ctl[ch] &= ~0x80000000u;
    return r8_timer2_ctl[ch];
  case 0x04:
    return r8_timer2_rel[ch];
  case 0x0C: {
    /* status: bit0 = timer da het gio (clear-on-read) */
    uint32_t v__ = r8_t2_pending[ch];

    r8_t2_pending[ch] = 0;
    return v__;
  }
  case 0x08:
    return 0; /* dem = 0: da het gio */
  default:
    return 0;
  }
}

static void r8_t2_fire(void *opaque) {
  int ch = (int)(intptr_t)opaque;

  r8_t2_pending[ch] = 1;
  if (getenv("R8_T2LOG")) {
    static int fl__;

    if (fl__ < 12) {
      fl__++;
      fprintf(stderr, "[r8] T2 FIRE ch=%d t=%lld\n", ch,
              (long long)qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL));
    }
  }
  if (r8_t2_irq_base >= 0 && r8_gic_global) {
    r8_gic_raise(r8_gic_global, r8_t2_irq_base + ch);
  }
  if (r8_t2_timer[ch] && r8_t2_period[ch] > 0) {
    int64_t ns__ = (int64_t)r8_t2_period[ch] * 1000;

    if (ns__ < 100000) {
      ns__ = 100000; /* toi thieu 0.1 ms */
    }
    timer_mod_ns(r8_t2_timer[ch], qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + ns__);
  }
}

static void r8_timer2_write(void *opaque, hwaddr addr, uint64_t val,
                            unsigned size) {
  {
    static int logged;
    if (logged < 24) {
      logged++;
      fprintf(stderr, "[r8] TIMER write 0x%08x <= 0x%08x\n",
              (unsigned)(R8_TIMER_BASE + addr), (unsigned)val);
    }
  }

  unsigned ch = (addr / R8_TIMER2_STRIDE) & (R8_TIMER2_CHANS - 1);
  unsigned off = addr & (R8_TIMER2_STRIDE - 1);

  (void)opaque;
  (void)size;
  switch (off) {
  case 0x00:
    /* bit31 = "dang chay"; xoa ngay de vong poll cua firmware thoat */
    r8_timer2_ctl[ch] = (uint32_t)val & ~0x80000000u;
    if (!r8_t2_timer[ch]) {
      r8_t2_timer[ch] =
          timer_new_ns(QEMU_CLOCK_VIRTUAL, r8_t2_fire, (void *)(intptr_t)ch);
    }
    /* bit31 = start; cac gia tri khac 0 (vd 1) = van dang chay.
     * Chi val == 0 moi la stop. */
    if ((uint32_t)val == 0) {
      r8_t2_active[ch] = 0;
      timer_del(r8_t2_timer[ch]);
    } else {
      int64_t ns__ = (int64_t)r8_t2_period[ch] * 1000;

      r8_t2_active[ch] = 1;
      if (ns__ < 100000) {
        ns__ = 100000;
      }
      timer_mod_ns(r8_t2_timer[ch],
                   qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + ns__);
    }
    break;
  case 0x08:
    r8_t2_period[ch] = (uint32_t)val;
    if (r8_t2_active[ch] && r8_t2_timer[ch]) {
      int64_t ns__ = (int64_t)r8_t2_period[ch] * 1000;

      if (ns__ < 100000) {
        ns__ = 100000;
      }
      timer_mod_ns(r8_t2_timer[ch],
                   qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + ns__);
    }
    break;
  case 0x04:
    r8_timer2_rel[ch] = (uint32_t)val & 0xFFFF;
    break;
  default:
    break;
  }
}

static const MemoryRegionOps r8_timer2_ops = {
    .read = r8_timer2_read,
    .write = r8_timer2_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/*
 * =========================================================================
 * R8 MPU mailbox @ 0xDEF00000 — THAY THE 5 POKE trong harness
 *
 * Bang chung (harness Unicorn): chi can 1 poke (timer) + device nay la
 * firmware boot toi idle va in "K487 READY" (1.539.846 lenh, so voi
 * 1.539.834 khi dung ca 6 poke).
 *
 * Cac diem poll quan sat duoc:
 *  0x000890EC: cho [0xDEF00000] bit4 == 0   (ready)
 *  0x000890BC: cho [0xDEF00000] bit4 == 1   (ack)
 *  0x00089334: cho [0xDEF00014] bit1 == 1
 *  0x00089486: cho [0xDEF00020] bit5|6
 *  0x000894E4: cho [0xDEF00020] bit6
 *
 * Model: bit4 dao sau MOI lan doc (read handler tra gia tri roi moi dao),
 * dung nhu cache ma harness da dung de thay poke.
 * =========================================================================
 */
#define R8_MPU_BASE 0xDEF00000

static MemoryRegion r8_mpu_mr;
static uint32_t r8_mpu_phase;
static uint32_t r8_mpu_reg14;
static uint32_t r8_mpu_reg20;

static uint64_t r8_mpu_read(void *opaque, hwaddr addr, unsigned size) {
  (void)opaque;
  (void)size;
  switch (addr & 0xFF) {
  case 0x00: {
    uint32_t v = r8_mpu_phase;
    r8_mpu_phase ^= 0x10; /* lan doc sau dao bit4 */
    return v;
  }
  case 0x14:
    return r8_mpu_reg14 | 0x02;
  case 0x20:
    return r8_mpu_reg20 | 0x60;
  default:
    return 0;
  }
}

static void r8_mpu_write(void *opaque, hwaddr addr, uint64_t val,
                         unsigned size) {
  (void)opaque;
  (void)size;
  switch (addr & 0xFF) {
  case 0x00:
    r8_mpu_phase = ((uint32_t)val & ~0x10u) | 0x10; /* ack */
    break;
  case 0x14:
    r8_mpu_reg14 = (uint32_t)val;
    break;
  case 0x20:
    r8_mpu_reg20 = (uint32_t)val;
    break;
  default:
    break;
  }
}

static const MemoryRegionOps r8_mpu_ops = {
    .read = r8_mpu_read,
    .write = r8_mpu_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

static int r8_extra_irqs[8];
static int r8_extra_n;
static QEMUTimer *r8_extra_timer__;

static void r8_extra_tick(void *opaque) {
  R8GicState *g = opaque;
  int i;

  for (i = 0; i < r8_extra_n; i++) {
    r8_gic_raise(g, r8_extra_irqs[i]);
  }
  if (r8_extra_timer__) {
    timer_mod(r8_extra_timer__, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 10);
  }
}

static void r8_dump_en(void *opaque) {
  R8GicState *g = opaque;
  int i;

  if (!g) {
    return;
  }
  for (i = 0; i < 4; i++) {
    fprintf(stderr, "[r8] EN[%d]=%08x PEND[%d]=%08x\n", i,
            (unsigned)g->enabled[i], i, (unsigned)g->pending[i]);
  }
}

static void r8_reset(MachineState *mc) {
  R8MachineState *s = CANON_R8(mc);
  CPUState *cs = qemu_get_cpu(0);

  qemu_devices_reset();

  r8_preload_boot(s);

  /* Under R8_ML_XCM, keep PA 0x0000..0x1FFF clean (no tramp) because
   * Canon's boot1 MMU maps VA 0x1000 -> PA 0x0000 for CPU0's private page. */
  if (getenv("R8_ML_XCM")) {
    static const uint8_t z__[4096];

    cpu_physical_memory_write(0x0000u, z__, sizeof(z__));
    cpu_physical_memory_write(0x1000u, z__, sizeof(z__));
  } else {
    uint32_t tramp[4] = {0xE59F0004u, 0xE12FFF10u, 0xE1A00000u,
                         (uint32_t)R8_ENTRY};
    cpu_physical_memory_write(0, tramp, sizeof(tramp));
  }

  {
    const char *ml = getenv("R8_ML_BIN");

    if (ml) {
      gchar *buf = NULL;
      gsize len = 0;

      if (g_file_get_contents(ml, &buf, &len, NULL)) {
        if (len > 0 && len <= 16 * 1024 * 1024) {
          cpu_physical_memory_write(0x800000, buf, len);
          fprintf(stderr, "[r8] ML loaded: %s (%zu bytes) @ 0x00800000\n", ml,
                  (size_t)len);
        } else {
          fprintf(stderr, "[r8] ML load FAIL: %s (size %zu)\n", ml,
                  (size_t)len);
        }
        g_free(buf);
      } else {
        fprintf(stderr, "[r8] ML load FAIL: %s\n", ml);
      }
    }
  }

  if (cs) {
    /* R8_ML_SP: dat SP cho cpu0 truoc khi nhay vao ML.
     * Tren may that Canon bootloader da set SP; QEMU thi chua ->
     * autoexec.bin chay voi SP=0, push xuong 0xFFFFFFxx (khong phai RAM),
     * pop {..,pc} lay rac -> pc=0. */
    if (getenv("R8_ML_BIN")) {
      ARM_CPU(cs)->env.regs[13] = 0x007F0000u;
      if (getenv("R8_ML_SP")) {
        ARM_CPU(cs)->env.regs[13] = strtoul(getenv("R8_ML_SP"), NULL, 0);
      }
      fprintf(stderr, "[r8] ML SP = 0x%08x\n",
              (unsigned)ARM_CPU(cs)->env.regs[13]);
    }
    {
      /* autoexec_new.bin enters in ARM state (its first words are an ARM
       * "b" plus an ARM literal pool), so the default ML entry is 0x800000.
       * R8_ML_THUMB=1 keeps the old Thumb entry for binaries that need it. */
      uint32_t ml_entry__ = getenv("R8_ML_THUMB") ? 0x800001u : 0x800000u;
      uint32_t entry__ = (getenv("R8_ML_BIN") && !getenv("R8_ML_JUMP_MS") &&
                          !getenv("R8_ML_LATE"))
                             ? ml_entry__
                             : R8_ENTRY;

      /* arm_cpu_set_pc tach bit0 thanh env->thumb, nen 0x800001 la dung
       * cho ML (Thumb). */
      cpu_set_pc(cs, entry__);
      if (getenv("R8_BOOT_R0")) {
        ARM_CPU(cs)->env.regs[0] =
            (uint32_t)strtoul(getenv("R8_BOOT_R0"), NULL, 0);
      }
      if (getenv("R8_BOOT_R1")) {
        ARM_CPU(cs)->env.regs[1] =
            (uint32_t)strtoul(getenv("R8_BOOT_R1"), NULL, 0);
      }
      if (getenv("R8_BOOT_R2")) {
        ARM_CPU(cs)->env.regs[2] =
            (uint32_t)strtoul(getenv("R8_BOOT_R2"), NULL, 0);
      }
      fprintf(stderr, "[r8] cpu0 -> 0x%08x (thumb=%d) r0=%u r1=%u\n",
              (unsigned)(entry__ & ~1u), (int)(entry__ & 1u),
              (unsigned)ARM_CPU(cs)->env.regs[0],
              (unsigned)ARM_CPU(cs)->env.regs[1]);
    }
    /* SCTLR.TE=1: vector ngoai le chay Thumb (bang vector R8 la Thumb-2).
     * TE=0 -> CPU doc 4 byte vector thanh 1 lenh ARM -> UNDEF loop. */
    ARM_CPU(cs)->env.cp15.sctlr_el[1] |= (1u << 30);
    if (getenv("R8_ML_XCM")) {
      static const uint8_t zero4k__[4096] = {0};
      uint32_t null_pte__ = 0x3FFFE517u; /* PA 0x3FFFE000, RW Normal, XN=1 */

      cpu_physical_memory_write(0x3FFFE000u, zero4k__, sizeof(zero4k__));
      cpu_physical_memory_write(0xE0004000u, &null_pte__, 4);
      cpu_physical_memory_write(0xE0004400u, &null_pte__, 4);
      r8_init_canon_mmu(cs, 0xE0004800u);
      fprintf(stderr,
              "[r8] MMU: Canon boot1 MMU enabled on cpu0 "
              "(TTBR0=0xE0004800 TTBR1=0xE0000000 L2[0]->0x3FFFE000)\n");
    }
  }
  /*
   * CPU1: dat san PC/SP SAU qemu_devices_reset (neu dat truoc se bi xoa ve 0,
   * khien CPU1 chay RAM rong 0x0.. roi vao vector ARM -> UNDEF loop).
   * Giu halted=1 cho toi khi firmware ban SGI 12.
   */
  {
    CPUState *c1 = qemu_get_cpu(1);
    if (c1) {
      cpu_set_pc(c1, r8_entry);
      ARM_CPU(c1)->env.cp15.sctlr_el[1] |= (1u << 30);
      ARM_CPU(c1)->env.regs[13] = 0x2000;
      /* R8_CPU1_RUN: cho core1 chay ngay tu 0xE0100000 nhu phan cung
       * that. Entry ROM tu doc MPIDR va re nhanh: core0 -> 0xE010002C,
       * core1 -> 0xE01000F0 (secondary boot). Truoc day model giu
       * core1 halt cho SGI12, nhung firmware chi ban SGI 10 -> core1
       * khong bao gio chay, keo theo CameraConductor init (semaphore
       * "CCInit") khong bao gio hoan tat. */
      if (getenv("R8_CPU1_RUN")) {
        c1->halted = 0;
        fprintf(stderr, "[r8] cpu1 prepared -> 0x%08x (RUNNING)\n",
                (unsigned)r8_entry);
      } else {
        c1->halted = 1;
        fprintf(stderr, "[r8] cpu1 prepared -> 0x%08x (halted)\n",
                (unsigned)r8_entry);
      }
    }
    fprintf(stderr, "[r8] MPIDR: cpu0=0x%08x cpu1=0x%08x  idx0=%d idx1=%d\n",
            cs ? (unsigned)ARM_CPU(cs)->mp_affinity : 0,
            c1 ? (unsigned)ARM_CPU(c1)->mp_affinity : 0,
            cs ? (int)cs->cpu_index : -1, c1 ? (int)c1->cpu_index : -1);
  }
}

/*
 * =========================================================================
 * Display: MARV / XIMR framebuffer reader
 * =========================================================================
 */
#define R8_MARV_LAYER0                                                         \
  0x18AF8 /* _rgb_vram_info (ML R8 1.5.0): con tro struct MARV */
#define R8_MARV_SIGNATURE 0x5652414D
#define R8_FB_REFRESH_MS 33 /* ~30 Hz poll */

static uint32_t r8_ldl(hwaddr addr) {
  return address_space_ldl(&address_space_memory, addr, MEMTXATTRS_UNSPECIFIED,
                           NULL);
}

static uint32_t r8_gfx_stride(uint32_t w) {
  const char *env = g_getenv("R8_FB_STRIDE_WORDS");

  if (env) {
    return (uint32_t)atoi(env) * 4;
  }
  if (w <= 1024) {
    return 1024 * 4;
  }
  if (w <= 2048) {
    return 2048 * 4;
  }
  return w * 4;
}

static uint32_t r8_zico_ops_cnt;
static uint32_t r8_zico_last_marv;

static void r8_dump_marv_ppm(uint32_t marv, const char *path);
/* Fast FNV-1a signature over a MARV surface (8x8 sampling). */
static uint32_t r8_marv_sig(uint32_t marv) {
  static uint32_t row[2048];
  uint32_t hdr[9] = {0};
  uint32_t mw, mh, str, x, y, h = 2166136261u;

  if (marv < 0x1000) {
    return 0;
  }
  cpu_physical_memory_read(marv, hdr, sizeof(hdr));
  if (hdr[0] != 0x5652414Du || hdr[1] < 0x01000000u) {
    return 0;
  }
  mw = hdr[7];
  mh = hdr[8];
  if (!mw || !mh || mw > 2048u || mh > 1080u) {
    return 0;
  }
  str = (mw <= 1024u) ? 4096u : 8192u;
  for (y = 0; y < mh; y += 8) {
    cpu_physical_memory_read(hdr[1] + (uint64_t)y * str, row, (size_t)mw * 4u);
    for (x = 0; x < mw; x += 8) {
      h = (h ^ row[x]) * 16777619u;
    }
  }
  return h;
}

static uint32_t r8_best_marv(void);

static int r8_kb_want_tab = -1;
static int64_t r8_kb_sig_at;
static int r8_kb_last_tab = -1;
static int r8_kb_last_cmd = -1;

/* 16-entry command queue: a single slot dropped keys whenever two presses
 * arrived between two 30 Hz service ticks. */
#define R8_KB_QN 16
static uint8_t r8_kb_cq[R8_KB_QN];
static int r8_kb_qh, r8_kb_qt;

static void r8_kb_push(uint8_t cmd) {
  int nx = (r8_kb_qt + 1) % R8_KB_QN;

  if (nx == r8_kb_qh) {
    return; /* full: drop newest */
  }
  r8_kb_cq[r8_kb_qt] = cmd;
  r8_kb_qt = nx;
}

static int r8_kb_pop(uint8_t *out) {
  if (r8_kb_qh == r8_kb_qt) {
    return 0;
  }
  *out = r8_kb_cq[r8_kb_qh];
  r8_kb_qh = (r8_kb_qh + 1) % R8_KB_QN;
  return 1;
}

/* Write the live MARV surface to PPM so a keyboard-driven frame can be
 * inspected visually, the same way the R8_KEYSWEEP driver does. */
static void r8_kb_dump(uint32_t tag) {
  uint32_t marv = r8_best_marv();
  uint32_t d[9] = {0}, bmp, w, h, stride, y, x;
  char path[96];
  FILE *f;

  if (!marv) {
    return;
  }
  cpu_physical_memory_read(marv, d, sizeof(d));
  if (d[0] != R8_MARV_SIGNATURE) {
    return;
  }
  bmp = d[1];
  w = d[7];
  h = d[8];
  if (!bmp || !w || !h || w > 4096u || h > 2160u) {
    return;
  }
  stride = (w <= 1024u) ? 4096u : 8192u;
  {
    static int seq__;

    seq__++;
    snprintf(path, sizeof(path), "/tmp/r8_shot_%03d_0x%02x.ppm", seq__,
             tag & 0xFFu);
  }
  f = fopen(path, "wb");
  if (!f) {
    return;
  }
  fprintf(f, "P6\n%u %u\n255\n", w, h);
  for (y = 0; y < h; y++) {
    for (x = 0; x < w; x++) {
      uint32_t px = r8_ldl(bmp + y * stride + x * 4u);
      uint8_t rgb[3] = {(uint8_t)(px >> 16), (uint8_t)(px >> 8), (uint8_t)px};

      fwrite(rgb, 1, 3, f);
    }
  }
  fclose(f);
  fprintf(stderr, "[r8] KB: frame -> %s\n", path);
}

/*
 * Build one 720x480 sensor frame.
 *
 * Priority: R8_SENSOR_IMG=<file.ppm> (a still loaded once, scaled to fit),
 * otherwise a procedural test scene: sky/ground gradient, a focus-target
 * crosshair in the middle, an 11-step grey ramp along the bottom for exposure
 * checks, and a bar sweeping left to right so the picture is visibly live.
 */
static uint32_t *r8_sensor_img;
static uint32_t r8_sensor_img_w, r8_sensor_img_h;
static int r8_sensor_img_tried;

static void r8_sensor_load(void) {
  const char *p = getenv("R8_SENSOR_IMG");
  FILE *f;
  char magic[3] = {0};
  unsigned vw, vh, mv;

  r8_sensor_img_tried = 1;
  if (!p || !p[0]) {
    fprintf(stderr, "[r8] SENSOR: procedural live scene\n");
    return;
  }
  f = fopen(p, "rb");
  if (!f) {
    fprintf(stderr, "[r8] SENSOR: cannot open %s, using procedural\n", p);
    return;
  }
  if (fscanf(f, "%2s %u %u %u", magic, &vw, &vh, &mv) != 4 || magic[0] != 'P' ||
      !vw || !vh || vw > 8192 || vh > 8192) {
    fprintf(stderr, "[r8] SENSOR: %s is not a PPM, using procedural\n", p);
    fclose(f);
    return;
  }
  {
    size_t np = (size_t)vw * vh;
    uint8_t *rgb = g_malloc(np * 3);
    uint32_t *img = g_malloc(np * 4);

    if (rgb && img && fread(rgb, 1, np * 3, f) == np * 3) {
      size_t i;

      for (i = 0; i < np; i++) {
        img[i] = 0xFF000000u | ((uint32_t)rgb[i * 3] << 16) |
                 ((uint32_t)rgb[i * 3 + 1] << 8) | (uint32_t)rgb[i * 3 + 2];
      }
      r8_sensor_img = img;
      r8_sensor_img_w = vw;
      r8_sensor_img_h = vh;
      fprintf(stderr, "[r8] SENSOR: loaded %s (%ux%u)\n", p, vw, vh);
    } else {
      g_free(img);
    }
    g_free(rgb);
  }
  fclose(f);
}

static void r8_sensor_frame(uint32_t *out, uint32_t w, uint32_t h, uint32_t n) {
  uint32_t x, y;

  if (!r8_sensor_img_tried) {
    r8_sensor_load();
  }
  if (r8_sensor_img) {
    /* nearest-neighbour fit of the loaded still */
    for (y = 0; y < h; y++) {
      uint32_t sy = (uint32_t)((uint64_t)y * r8_sensor_img_h / h);

      if (sy >= r8_sensor_img_h) {
        sy = r8_sensor_img_h - 1;
      }
      for (x = 0; x < w; x++) {
        uint32_t sx = (uint32_t)((uint64_t)x * r8_sensor_img_w / w);

        if (sx >= r8_sensor_img_w) {
          sx = r8_sensor_img_w - 1;
        }
        out[(size_t)y * w + x] =
            r8_sensor_img[(size_t)sy * r8_sensor_img_w + sx];
      }
    }
    return;
  }

  for (y = 0; y < h; y++) {
    uint32_t r, g, b;

    if (y > (h * 2) / 3) {
      uint32_t t = h - (h * 2) / 3;

      r = 78u + ((y - (h * 2) / 3) * 46u) / (t ? t : 1);
      g = 58u + ((y - (h * 2) / 3) * 34u) / (t ? t : 1);
      b = 34u;
    } else {
      r = 34u + (y * 96u) / h;
      g = 86u + (y * 96u) / h;
      b = 150u + (y * 60u) / h;
    }
    for (x = 0; x < w; x++) {
      uint32_t px_r = r, px_g = g, px_b = b;
      int32_t dx = (int32_t)x - (int32_t)w / 2;
      int32_t dy = (int32_t)y - (int32_t)h / 2;

      /* focus target: crosshair + ring in the middle */
      if ((dx * dx + dy * dy) < 40 * 40) {
        if ((dx * dx > 26 * 26 && dx * dx < 40 * 40 && dy * dy < 40 * 40) ||
            (dx > -3 && dx < 3) || (dy > -3 && dy < 3)) {
          px_r = 235u;
          px_g = 235u;
          px_b = 225u;
        }
      }
      /* 11-step grey ramp along the bottom 40 rows */
      if (y >= h - 40u) {
        uint32_t step = (x * 11u) / w;

        px_r = px_g = px_b = (step * 255u) / 10u;
      }
      /* sweeping bar proves the picture is live */
      {
        uint32_t bar = (n * 6u) % (w + 120u);

        if (x >= bar && x < bar + 60u && y < h - 40u) {
          px_r = (px_r + 235u) / 2u;
          px_g = (px_g + 200u) / 2u;
          px_b = (px_b + 90u) / 2u;
        }
      }
      out[(size_t)y * w + x] = 0xFF000000u | (px_r << 16) | (px_g << 8) | px_b;
    }
  }
}

/*
 * R8_SENSOR: virtual sensor for LiveView.
 *
 * QEMU has no camera pipeline, so the firmware's image layer stays black and
 * the HUD floats on nothing. Generate a 720x480 frame here (or load a still
 * from R8_SENSOR_IMG=<file.ppm>) and composite it *under* the Canon OSD
 * (MARV, ARGB) exactly the way VMIX blends the OSD and image layers on real
 * hardware. The procedural scene animates so it is obvious the screen is live.
 */
static void r8_sensor_frame(uint32_t *out, uint32_t w, uint32_t h, uint32_t n);

static bool r8_write_surface_ppm(const char *path, DisplaySurface *ds,
                                 uint32_t dw, uint32_t dh) {
  FILE *ff = fopen(path, "wb");
  uint8_t *fdst;
  int fstride;
  uint32_t fy, fx;

  if (!ff) {
    return false;
  }
  fdst = (uint8_t *)surface_data(ds);
  fstride = surface_stride(ds);
  fprintf(ff, "P6\n%u %u\n255\n", dw, dh);
  for (fy = 0; fy < dh; fy++) {
    const uint32_t *fr = (const uint32_t *)(fdst + (size_t)fy * fstride);

    for (fx = 0; fx < dw; fx++) {
      uint32_t fp = fr[fx];
      uint8_t frgb[3] = {
          (uint8_t)((fp >> 16) & 0xFF),
          (uint8_t)((fp >> 8) & 0xFF),
          (uint8_t)(fp & 0xFF),
      };

      fwrite(frgb, 1, 3, ff);
    }
  }
  fclose(ff);
  return true;
}

static void r8_video_write_frame(DisplaySurface *ds, uint32_t dw, uint32_t dh)
{
    static const char *vpath;
    static int vinit;
    static int vfd = -1;
    static int64_t next_ms;
    static uint8_t vbuf[720 * 480 * 3];
    int64_t vnow;
    int emits = 0;

    if (!vinit) {
        vinit = 1;
        vpath = getenv("R8_VIDEO_RAW");
        if (vpath && *vpath) {
            vfd = open(vpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (vfd < 0) {
                fprintf(stderr, "[r8] VIDEO: failed to open %s: %s\n",
                        vpath, strerror(errno));
            } else {
                fprintf(stderr, "[r8] VIDEO: recording raw 720x480@25fps RGB24 to %s\n",
                        vpath);
            }
        }
    }
    if (vfd < 0) {
        return;
    }

    vnow = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
    if (vnow < next_ms) {
        return;
    }

    if (!ds) {
        memset(vbuf, 0, sizeof(vbuf));
    } else if (dw == 720 && dh == 480) {
        uint8_t *fdst = (uint8_t *)surface_data(ds);
        int fstride = surface_stride(ds);
        uint32_t fy, fx;
        size_t out_off = 0;

        for (fy = 0; fy < dh; fy++) {
            const uint32_t *fr = (const uint32_t *)(fdst + (size_t)fy * fstride);

            for (fx = 0; fx < dw; fx++) {
                uint32_t fp = fr[fx];

                vbuf[out_off++] = (uint8_t)((fp >> 16) & 0xFF);
                vbuf[out_off++] = (uint8_t)((fp >> 8) & 0xFF);
                vbuf[out_off++] = (uint8_t)(fp & 0xFF);
            }
        }
    } else {
        return;
    }

    if (next_ms + 400 < vnow) {
        next_ms = vnow;
    }
    while (next_ms <= vnow && emits < 10) {
        size_t off = 0;

        while (off < sizeof(vbuf)) {
            ssize_t nw = write(vfd, vbuf + off, sizeof(vbuf) - off);

            if (nw < 0) {
                if (errno == EINTR) {
                    continue;
                }
                close(vfd);
                vfd = -1;
                return;
            }
            off += (size_t)nw;
        }
        next_ms += 40;
        emits++;
    }
}

static void r8_gfx_refresh(void *opaque) {
  /* PXCOUNT_V1: dem pixel != 0 trong MARV->bitmap @0x03100000 (720x480x4) */
  {
    static int pc__;

    pc__++;
    /* IDXFB_V1: chuyen buffer indexed 720x480 @0x001D1EA4 -> ARGB @0x03100000
     * (ML ve that vao indexed nhung khong tao redraw_task de convert). */
    if (getenv("R8_IDXFB")) {
      /* IDXFB_V2: doc tung dong 720 byte, LUT cache 80 mau (clamp) */
      static uint32_t lut__[80];
      static int lut_ok__;
      uint8_t row__[720];
      int y__;

      if (!lut_ok__) {
        cpu_physical_memory_read(0x001B7F4C, lut__, sizeof(lut__));
        lut_ok__ = 1;
      }
      for (y__ = 0; y__ < 480; y__++) {
        uint32_t argb__[720];
        int x__;

        cpu_physical_memory_read(0x03400000u + y__ * 960, row__, sizeof(row__));
        for (x__ = 0; x__ < 720; x__++) {
          uint32_t i__ = row__[x__];

          argb__[x__] = lut__[i__ < 80 ? i__ : 4];
        }
        /* Ghi ca dong mot lan thay vi 720 lan 4 byte: cung ket qua,
         * giam overhead tra cuu MemoryRegion moi pixel. */
        cpu_physical_memory_write(0x03100000u + (uint32_t)y__ * 900u * 4u,
                                  argb__, sizeof(argb__));
      }
    }

    /* DUMPFB_V1: xuat framebuffer 900x600 ra PPM mot lan */
    if (getenv("R8_DUMPFB") && pc__ == 700) {
      const char *outdir__ = getenv("R8_OUT_DIR");
      char path__[1024];
      FILE *f__ = NULL;

      if (!outdir__) {
        outdir__ = ".";
      }
      if ((size_t)snprintf(path__, sizeof(path__), "%s/frame_ml.ppm",
                           outdir__) >= sizeof(path__)) {
        fprintf(stderr, "[r8] DUMPFB: duong dan qua dai (%s/...)\n", outdir__);
      } else {
        f__ = fopen(path__, "wb");
        if (!f__) {
          fprintf(stderr, "[r8] DUMPFB: khong mo duoc %s: %s\n", path__,
                  strerror(errno));
        }
      }

      if (f__) {
        int y__;

        fprintf(f__, "P6\n900 600\n255\n");
        for (y__ = 0; y__ < 600; y__++) {
          int x__;

          for (x__ = 0; x__ < 900; x__++) {
            uint32_t v__ = 0;
            uint8_t rgb__[3];

            cpu_physical_memory_read(0x03100000 + (y__ * 900 + x__) * 4, &v__,
                                     4);
            rgb__[0] = (v__ >> 16) & 0xff;
            rgb__[1] = (v__ >> 8) & 0xff;
            rgb__[2] = v__ & 0xff;
            fwrite(rgb__, 1, 3, f__);
          }
        }
        fclose(f__);
        {
          /* RAWIDX_V1: dump 4KB dau cua buffer indexed de xem dinh dang */
          char path2__[1024];
          FILE *g__;

          snprintf(path2__, sizeof(path2__), "%s/idx_raw.bin", outdir__);
          g__ = fopen(path2__, "wb");

          if (g__) {
            /* Chi doc/dump dung 720 byte cua mot dong indexed;
             * truoc day buffer 4096 khong khoi tao va fwrite
             * sizeof() lam ro ri 3376 byte stack ra file. */
            uint8_t raw__[720];

            cpu_physical_memory_read(0x001D1EA4 + 240 * 960, raw__,
                                     sizeof(raw__));
            fwrite(raw__, 1, sizeof(raw__), g__);
            fclose(g__);
          }
        }
        {
          /* EDGEDBG: so sanh byte vien vs giua trong buffer ML */
          uint8_t e0__ = 0, e1__ = 0, e2__ = 0, e3__ = 0, mid__ = 0;
          uint8_t row0__[720];

          cpu_physical_memory_read(0x03400000, &e0__, 1);
          cpu_physical_memory_read(0x03400000 + 719, &e1__, 1);
          cpu_physical_memory_read(0x03400000 + 479 * 960, &e2__, 1);
          cpu_physical_memory_read(0x03400000 + 479 * 960 + 719, &e3__, 1);
          cpu_physical_memory_read(0x03400000 + 240 * 960 + 360, &mid__, 1);
          cpu_physical_memory_read(0x03400000, row0__, 16);
          fprintf(stderr,
                  "[r8] EDGEDBG (0,0)=%u (719,0)=%u (0,479)=%u (719,479)=%u "
                  "mid=%u row0=%02x %02x %02x %02x\n",
                  e0__, e1__, e2__, e3__, mid__, row0__[0], row0__[1],
                  row0__[2], row0__[3]);
          {
            /* so sanh voi buffer CU 0x1D1EA4 (pitch 960) */
            uint8_t o0__ = 0, o1__ = 0, om__ = 0;

            cpu_physical_memory_read(0x001D1EA4, &o0__, 1);
            cpu_physical_memory_read(0x001D1EA4 + 719, &o1__, 1);
            cpu_physical_memory_read(0x001D1EA4 + 240 * 960 + 360, &om__, 1);
            fprintf(stderr, "[r8] EDGEDBG cu (0,0)=%u (719,0)=%u mid=%u\n",
                    o0__, o1__, om__);
          }
        }
        fprintf(stderr, "[r8] DUMPFB: ghi frame_ml.ppm + idx_raw.bin xong\n");
      }
    }

    if (pc__ % 30 == 1) {
      uint32_t nz__ = 0;

      /* Quet dung 720x480 pixel theo stride 900 (truoc day quet lien
       * 345600 pixel nen chi phu 384 dong dau). */
      for (uint32_t y__ = 0; y__ < 480u; y__++) {
        uint32_t rowv__[720];
        uint32_t x__;

        cpu_physical_memory_read(0x03100000u + y__ * 900u * 4u, rowv__,
                                 sizeof(rowv__));
        for (x__ = 0; x__ < 720u; x__++) {
          if ((rowv__[x__] & 0x00FFFFFFu) != 0) {
            nz__++;
          }
        }
      }
      fprintf(stderr, "[r8] PXCOUNT frame=%d nonzero=%u / %u\n", pc__, nz__,
              720u * 480u);
      if ((pc__ == 61 || pc__ == 181) && getenv("R8_ZICO_DUMP")) {
        fprintf(stderr,
                "[r8] LV_STATE(%d) 373F0=%08x/%08x/%08x/%08x "
                "153EC(+04=%08x +14=%x +18=%x +20=%x +40=%x) "
                "1EAA0=%x/%x VPM=%x/%x dlgs=(%08x,%08x,%08x,%08x)\n",
                pc__, r8_ldl(0x373F0u), r8_ldl(0x373F4u), r8_ldl(0x373F8u),
                r8_ldl(0x373FCu), r8_ldl(0x153F0u), r8_ldl(0x15400u),
                r8_ldl(0x15404u), r8_ldl(0x1540Cu), r8_ldl(0x1542Cu),
                r8_ldl(0x1EAA0u), r8_ldl(0x1EAA4u), r8_ldl(0x30C44u),
                r8_ldl(0x30C48u), r8_ldl(0x30AE0u), r8_ldl(0x30BB8u),
                r8_ldl(0x30BACu), r8_ldl(0x155D8u));
      }
    }
  }

  R8GfxState *s = opaque;
  uint32_t marv, bitmap, w, h;
  {
    static int ptrs_done;

    /* R8_PTRS_PERIODIC: in moi 5s de thay dien bien cua _pXCM */
    {
      static int64_t last__;

      if (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) - last__ > 5000) {
        last__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
        ptrs_done = 0;
      }
    }
    if (getenv("R8_ML_XCM")) {
      uint32_t pXCM = r8_ldl(0x145950);
      uint32_t vram = r8_ldl(0x18AF8);

      if (pXCM >= 0x1000u && vram >= 0x1000u && r8_ldl(0x10340) == 0u) {
        uint32_t one__ = 1u;

        cpu_physical_memory_write(0x10340u, &one__, 4);
        fprintf(stderr,
                "[r8] ML_XCM: set DISPLAY_IS_ON (0x10340) = 1 "
                "(_pXCM=0x%08x vram=0x%08x)\n",
                (unsigned)pXCM, (unsigned)vram);
      }
    }
    if (!ptrs_done && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 2500) {
      uint32_t pXCM = r8_ldl(0x145950);
      uint32_t vram = r8_ldl(0x18AF8);
      uint32_t l0 = pXCM ? r8_ldl(pXCM + 0x1658) : 0;
      uint32_t l2 = pXCM ? r8_ldl(pXCM + 0x1658 + 2u * 0x24u) : 0;

      ptrs_done = 1;
      fprintf(stderr,
              "[r8] PTRS: _pXCM=0x%08x _rgb_vram_info=0x%08x "
              "DISPLAY_IS_ON=0x%08x layer0=0x%08x layer2=0x%08x\n",
              (unsigned)pXCM, (unsigned)vram, (unsigned)r8_ldl(0x10340),
              (unsigned)l0, (unsigned)l2);
    }
  }
  {
    static int64_t last;
    int64_t now = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);

    if (now - last > 2000) {
      last = now;
      fprintf(stderr, "[r8] gfxprobe t=%lld con=%p slot=0x%08x desc=0x%08x\n",
              (long long)now, (void *)s->con, (unsigned)r8_ldl(R8_MARV_LAYER0),
              (unsigned)r8_ldl(0x52D424));
    }
  }

  if (!s->con) {
    return;
  }

  marv = r8_ldl(R8_MARV_LAYER0);
  if (r8_zico_ops_cnt > 0 && r8_zico_last_marv >= 0x1000) {
    marv = r8_zico_last_marv;
  }
  /*
   * 0x14B000 la O CHUA CON TRO (r6 doan). Tren R8, descriptor that nam o
   * 0x0052D424 (tim thay bang quet RAM, xem R8_QEMU_BUILD_LOG.md muc 46).
   * Neu o con tro khong hop le thi dung truc tiep descriptor do.
   */
  if (!marv || r8_ldl(marv) != R8_MARV_SIGNATURE) {
    static int fallback = -1;

    if (fallback < 0) {
      const char *e = getenv("R8_MARV_ADDR");

      fallback = e ? (int)strtoul(e, NULL, 0)
                   : 0; /* 0x52D424 la SAI (bang format string) */
    }
    if (fallback && r8_ldl(fallback) == R8_MARV_SIGNATURE) {
      marv = fallback;
    }
  }
  if (!marv || r8_ldl(marv) != R8_MARV_SIGNATURE) {
    static int dbg;
    if (dbg < 6 && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 5000) {
      dbg++;
      fprintf(stderr,
              "[r8] gfx: slot(0x14b000)=0x%08x  desc(0x52d424)=0x%08x "
              "w1=0x%08x w2=0x%08x\n",
              (unsigned)r8_ldl(R8_MARV_LAYER0), (unsigned)r8_ldl(0x52D424),
              (unsigned)r8_ldl(0x52D428), (unsigned)r8_ldl(0x52D42C));
    }
    /* Keep feeding the RAW video recorder while the MARV is not up yet,
     * otherwise the first ~2.5 s of boot is missing from R8_VIDEO_RAW /
     * demo_xpan_walkthrough.sh output. */
    r8_video_write_frame(NULL, 720, 480);
    return;
  }

  bitmap = r8_ldl(marv + 0x04);
  w = r8_ldl(marv + 0x1C);
  h = r8_ldl(marv + 0x20);
  if (!bitmap || w < 64 || h < 32 || w > 8192 || h > 8192) {
    static int dumped;
    if (!dumped) {
      uint32_t d[16];
      int i;

            dumped = 1;
            cpu_physical_memory_read(marv, d, sizeof(d));
            fprintf(stderr, "[r8] MARVDESC @0x%08x:", (unsigned)marv);
            for (i = 0; i < 16; i++) {
                fprintf(stderr, " %08x", (unsigned)d[i]);
            }
            fprintf(stderr, "\n");
        }
        r8_video_write_frame(NULL, 720, 480);
        return;
    }

  {
    uint32_t stride = r8_gfx_stride(w);
    uint64_t size = (uint64_t)stride * (h - 1) + (uint64_t)w * 4;
    uint64_t mapsize = size;
    void *data = cpu_physical_memory_map(bitmap, &mapsize, false);
    DisplaySurface *ds;

    if (mapsize < size) {
      cpu_physical_memory_unmap(data, mapsize, 0, 0);
      return;
    }

    /*
     * Canon EOS R8 logical LCD viewport is 720x480 (exact 3:2) centered at
     * (x=152, y=30) inside the top-left 1024x540 area of the 2048x1080 MARV
     * buffer. Copy that exact 720x480 3:2 rectangle into a QEMU-owned
     * DisplaySurface so the live window has true 3:2 proportions with no
     * black sidebars (set R8_GFX_CROP=0 to view the full 2048x1080 buffer).
     */
    {
      static int crop__ = -1;
      uint32_t cx__ = 0, cy__ = 0, dw__ = w, dh__ = h;

      if (crop__ < 0) {
        const char *c__ = getenv("R8_GFX_CROP");

        crop__ = !(c__ && c__[0] == '0');
      }
      if (crop__ && w >= 152u + 720u && h >= 30u + 480u) {
        cx__ = 152u;
        cy__ = 30u;
        dw__ = 720u;
        dh__ = 480u;
      }
      if (s->last_bitmap != bitmap || s->last_w != dw__ || s->last_h != dh__) {
        fprintf(stderr,
                "[r8] display: MARV@0x%08x bitmap=0x%08x %ux%u "
                "stride=%u B -> viewport (%u,%u) %ux%u%s\n",
                (unsigned)marv, (unsigned)bitmap, w, h, stride, cx__, cy__,
                dw__, dh__, crop__ ? " [3:2]" : " [full]");
        s->last_bitmap = bitmap;
        s->last_w = dw__;
        s->last_h = dh__;
      }
      ds = qemu_create_displaysurface(dw__, dh__);
      if (!ds) {
        cpu_physical_memory_unmap(data, mapsize, 0, 0);
        return;
      }
      {
        uint8_t *dst__ = (uint8_t *)surface_data(ds);
        int dst_stride__ = surface_stride(ds);
        uint32_t y__;

        for (y__ = 0; y__ < dh__; y__++) {
          memcpy(dst__ + (size_t)y__ * dst_stride__,
                 (const uint8_t *)data + (size_t)(cy__ + y__) * stride +
                     (size_t)cx__ * 4u,
                 (size_t)dw__ * 4u);
        }

        /*
         * R8_LV_BG=1: the shooting screen (Quick Control HUD) is drawn
         * over a flat #595959 background because QEMU has no camera
         * pipeline, so the screen looks "empty". Replace only those
         * flat background pixels inside the QEMU DisplaySurface copy
         * with a synthetic gradient so guest MARV VRAM stays untouched.
         * This is a TEST PATTERN, not sensor data: HUD pixels
         * (white/orange) are never touched.
         */
        /*
         * R8_SENSOR=1: composite the virtual sensor image *under* the
         * Canon OSD, the way VMIX blends the image and OSD layers on
         * real hardware. MARV is ARGB and Canon clears it to
         * 0x00994499 (alpha 0), so alpha 0 == "show the image here".
         * Everything is written into the QEMU DisplaySurface copy, so
         * guest VRAM is never modified.
         */
        if (getenv("R8_SENSOR")) {
          static uint32_t *simg__;
          static uint32_t sgen__;
          static uint32_t sframe__;
          uint32_t need__ = dw__ * dh__;

          if (sgen__ != need__) {
            g_free(simg__);
            simg__ = g_malloc((size_t)need__ * 4u);
            sgen__ = simg__ ? need__ : 0u;
            sframe__ = 0;
            if (simg__) {
              fprintf(stderr, "[r8] SENSOR: composite enabled %ux%u\n", dw__,
                      dh__);
            }
          }
          if (simg__) {
            r8_sensor_frame(simg__, dw__, dh__, sframe__++);
            r8_pf3_apply_to_simg(simg__, dw__, dh__);
            if (getenv("R8_ASPECT_TRACE")) {
              static int asp_dumped__;
              if (!asp_dumped__ &&
                  qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 5500) {
                uint32_t asp_ram__[32] = {0};

                asp_dumped__ = 1;
                cpu_physical_memory_read(0x00008F20u, asp_ram__,
                                         sizeof(asp_ram__));
                fprintf(stderr,
                        "[ASPECT_TRACE] RAM 0x00008F20 (+0x00..+0x3F): "
                        "00=%08x 04=%08x 08=%08x 0c=%08x "
                        "10=%08x 14=%08x 18=%08x 1c=%08x "
                        "20=%08x 24=%08x 28=%08x 2c=%08x "
                        "30=%08x 34=%08x 38=%08x 3c=%08x\n",
                        asp_ram__[0], asp_ram__[1], asp_ram__[2], asp_ram__[3],
                        asp_ram__[4], asp_ram__[5], asp_ram__[6], asp_ram__[7],
                        asp_ram__[8], asp_ram__[9], asp_ram__[10],
                        asp_ram__[11], asp_ram__[12], asp_ram__[13],
                        asp_ram__[14], asp_ram__[15]);
              }
            }
            for (y__ = 0; y__ < dh__; y__++) {
              uint32_t *row__ =
                  (uint32_t *)(dst__ + (size_t)y__ * dst_stride__);
              uint32_t x__;

              for (x__ = 0; x__ < dw__; x__++) {
                uint32_t hud__ = row__[x__];
                uint32_t a__ = hud__ >> 24;
                uint32_t s__ = simg__[(size_t)y__ * dw__ + x__];

                if (a__ == 0u) {
                  row__[x__] = s__;
                } else if (a__ < 0xFFu) {
                  uint32_t ia__ = 255u - a__;
                  uint32_t hr__ = (hud__ >> 16) & 0xFFu;
                  uint32_t hg__ = (hud__ >> 8) & 0xFFu;
                  uint32_t hb__ = hud__ & 0xFFu;
                  uint32_t sr__ = (s__ >> 16) & 0xFFu;
                  uint32_t sg__ = (s__ >> 8) & 0xFFu;
                  uint32_t sb__ = s__ & 0xFFu;

                  row__[x__] = 0xFF000000u |
                               ((((hr__ * a__) + (sr__ * ia__)) / 255u) << 16) |
                               ((((hg__ * a__) + (sg__ * ia__)) / 255u) << 8) |
                               (((hb__ * a__) + (sb__ * ia__)) / 255u);
                }
              }
            }
          }
          /*
           * R8_SENSOR_RAM=1: also push the frame into the firmware's
           * real image layer bitmap (XCM[1]), so the guest itself
           * - and Magic Lantern, which walks the same XCM/VMIX
           * tables - sees a live sensor picture rather than zeros.
           * The layer is resolved at runtime; nothing is hardcoded.
           */
          if (simg__ && getenv("R8_SENSOR_RAM")) {
            static int ram_warned__;
            uint32_t pxcm__ = r8_ldl(0x145950);
            uint32_t lmarv__ = 0, lhdr__[9] = {0};

            if (pxcm__ >= 0x1000u) {
              lmarv__ = r8_ldl(pxcm__ + 0x1658u + 0x24u);
            }
            if (lmarv__ >= 0x1000u) {
              cpu_physical_memory_read(lmarv__, lhdr__, sizeof(lhdr__));
            }
            if (lhdr__[0] == 0x5652414Du && lhdr__[1] >= 0x1000u &&
                lhdr__[7] >= cx__ + dw__ && lhdr__[8] >= cy__ + dh__) {
              uint32_t lbmp__ = lhdr__[1];
              uint32_t lstr__ = lhdr__[7] * 4u;
              uint32_t lry__;

              for (lry__ = 0; lry__ < dh__; lry__++) {
                cpu_physical_memory_write(
                    lbmp__ + (uint64_t)(cy__ + lry__) * lstr__ +
                        (uint64_t)cx__ * 4u,
                    &simg__[(size_t)lry__ * dw__], (size_t)dw__ * 4u);
              }
              if (!ram_warned__) {
                ram_warned__ = 1;
                fprintf(stderr,
                        "[r8] SENSOR_RAM: XCM[1] layer 0x%08x bmp "
                        "0x%08x %ux%u <- live frame at (%u,%u)\n",
                        lmarv__, lbmp__, lhdr__[7], lhdr__[8], cx__, cy__);
              }
            } else if (!ram_warned__) {
              ram_warned__ = 1;
              fprintf(stderr,
                      "[r8] SENSOR_RAM: image layer not usable "
                      "(marv=0x%08x magic=0x%08x bmp=0x%08x %ux%u)\n",
                      lmarv__, lhdr__[0], lhdr__[1], lhdr__[7], lhdr__[8]);
            }
          }
          /* the guest MARV never holds the sensor image, so dump the
           * composited surface for visual verification */
          if (simg__ && getenv("R8_DUMP_NATIVE")) {
            static int sdumped__;

            if (!sdumped__ &&
                qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) >
                    (getenv("R8_DUMP_AT")
                         ? (int64_t)strtoul(getenv("R8_DUMP_AT"), NULL, 0)
                         : 6000)) {
              FILE *sf__ = fopen("/tmp/r8_sensor_fb.ppm", "wb");

              sdumped__ = 1;
              if (sf__) {
                uint32_t dy__, dx__;

                fprintf(sf__, "P6\n%u %u\n255\n", dw__, dh__);
                for (dy__ = 0; dy__ < dh__; dy__++) {
                  const uint32_t *r2__ =
                      (const uint32_t *)(dst__ + (size_t)dy__ * dst_stride__);

                  for (dx__ = 0; dx__ < dw__; dx__++) {
                    uint32_t p__ = r2__[dx__];
                    uint8_t rgb2__[3] = {
                        (uint8_t)((p__ >> 16) & 0xFF),
                        (uint8_t)((p__ >> 8) & 0xFF),
                        (uint8_t)(p__ & 0xFF),
                    };

                    fwrite(rgb2__, 1, 3, sf__);
                  }
                }
                fclose(sf__);
                fprintf(stderr,
                        "[r8] SENSOR: wrote /tmp/r8_sensor_fb.ppm "
                        "(%ux%u)\n",
                        dw__, dh__);
              }
            }
          }
        }
        /*
         * R8_ML_XCM=1: composite any dedicated Magic Lantern XCM
         * overlay layers (e.g. XCM[2] created by Bilal's
         * compositor_layer_setup) over the 720x480 DisplaySurface.
         */
        if (getenv("R8_ML_XCM")) {
          uint32_t pxcm__ = r8_ldl(0x145950u);
          uint32_t total_ml_nz__ = 0;
          static uint32_t ml_seen_mask__;
          static uint32_t ml_logged_mask__;
          static uint32_t ml_nz_frames__;
          static int ml_dumped__;
          static int64_t xcm2_seen_ms__ = -1;
          static int lv_prop_sent__;

          if (pxcm__ >= 0x1000u) {
            int li__;

            for (li__ = 1; li__ < 4; li__++) {
              uint32_t lm__ = r8_ldl(pxcm__ + 0x1658u + (uint32_t)li__ * 0x24u);
              uint32_t lhdr__[12] = {0};
              uint32_t lbmp__, lstride_px__, lh__, lvis_w__;
              uint64_t lsize__, lmapsize__;
              void *ldata__;
              uint32_t nz_ml__ = 0;

              /* XCM[1] (MARV 0x27394200) is the image layer and is never
               * blended here (it would cover Canon's HUD). */
              if (lm__ < 0x1000u || lm__ == marv || lm__ == 0x26b24100u ||
                  lm__ == 0x27394200u) {
                continue;
              }
              cpu_physical_memory_read(lm__, lhdr__, sizeof(lhdr__));
              lbmp__ = lhdr__[1];
              if (lbmp__ >= 0x40000000u && lbmp__ < 0x80000000u) {
                lbmp__ -= 0x40000000u;
              }
              lstride_px__ = lhdr__[7];
              lh__ = lhdr__[8];
              lvis_w__ = (lhdr__[10] >= 64u && lhdr__[10] <= lstride_px__)
                             ? lhdr__[10]
                             : lstride_px__;
              if (!(ml_seen_mask__ & (1u << li__))) {
                ml_seen_mask__ |= (1u << li__);
                fprintf(stderr,
                        "[r8] ML_XCM: seen XCM[%d] marv=0x%08x "
                        "magic=0x%08x bmp=0x%08x(raw=0x%08x) "
                        "stride=%u h=%u vis=%u winsys_sem=0x%08x\n",
                        li__, (unsigned)lm__, (unsigned)lhdr__[0],
                        (unsigned)lbmp__, (unsigned)lhdr__[1],
                        (unsigned)lstride_px__, (unsigned)lh__,
                        (unsigned)lvis_w__, (unsigned)r8_ldl(0x18B30u));
              }
              if (li__ == 2) {
                static uint32_t xv_last__[7];
                static int xv_init__;
                uint32_t xv_cur__[7] = {lm__,      lhdr__[0], lhdr__[1],
                                        lhdr__[4], lhdr__[5], lstride_px__,
                                        lvis_w__};

                if (!xv_init__ ||
                    memcmp(xv_cur__, xv_last__, sizeof(xv_cur__)) != 0) {
                  uint32_t ibus_lo__ = lhdr__[4];
                  uint32_t ibus_hi__ = lhdr__[5];
                  uint32_t wsem__ = r8_ldl(0x18B30u);
                  int v_sig__ = (lhdr__[0] == R8_MARV_SIGNATURE);
                  int v_ibus__ =
                      ((ibus_hi__ == 1u || ibus_hi__ == 2u) && ibus_lo__ != 0u);
                  int v_align__ = ((lbmp__ & 0x3Fu) == 0u);
                  int v_pitch__ = ((lstride_px__ & 0x1Fu) == 0u &&
                                   lstride_px__ >= lvis_w__);
                  int v_sem__ = (wsem__ != 0u);

                  xv_init__ = 1;
                  memcpy(xv_last__, xv_cur__, sizeof(xv_cur__));
                  if (v_sig__ && v_ibus__ && v_align__ && v_pitch__ &&
                      v_sem__) {
                    fprintf(stderr,
                            "[r8] XIMR_VALIDATE: XCM[2] OK "
                            "(ibus=%u:0x%08x bmp=0x%08x pitch=%u "
                            "vis=%ux%u winsys_sem=0x%08x)\n",
                            (unsigned)ibus_hi__, (unsigned)ibus_lo__,
                            (unsigned)lbmp__, (unsigned)lstride_px__,
                            (unsigned)lvis_w__, (unsigned)lh__,
                            (unsigned)wsem__);
                  } else {
                    fprintf(stderr,
                            "[r8] XIMR_VALIDATE: XCM[2] FAIL "
                            "(sig=%d ibus=%d[%u:0x%08x] align=%d "
                            "pitch=%d[%u/%u] sem=%d[0x%08x])\n",
                            v_sig__, v_ibus__, (unsigned)ibus_hi__,
                            (unsigned)ibus_lo__, v_align__, v_pitch__,
                            (unsigned)lstride_px__, (unsigned)lvis_w__, v_sem__,
                            (unsigned)wsem__);
                  }
                }
              }
              if (lhdr__[0] != R8_MARV_SIGNATURE || lbmp__ < 0x00100000u ||
                  lbmp__ >= 0x3F000000u || lstride_px__ < 64u ||
                  lstride_px__ > 4096u || lh__ < 64u || lh__ > 2160u) {
                continue;
              }
              lsize__ = (uint64_t)lstride_px__ * 4u * lh__;
              lmapsize__ = lsize__;
              ldata__ = cpu_physical_memory_map(lbmp__, &lmapsize__, false);
              if (ldata__ && lmapsize__ >= lsize__) {
                const uint32_t *src__ = (const uint32_t *)ldata__;
                int crop_big__ = (lvis_w__ >= cx__ + dw__ &&
                                  lh__ >= cy__ + dh__ && lvis_w__ >= 1920u);
                uint32_t ly__;

                for (ly__ = 0; ly__ < dh__; ly__++) {
                  uint32_t sy__ = crop_big__ ? (cy__ + ly__)
                                  : (lh__ == 600u && dh__ == 480u)
                                      ? (ly__ * 5u + 3u) / 4u
                                      : (ly__ * lh__) / dh__;
                  uint32_t *row__ =
                      (uint32_t *)(dst__ + (size_t)ly__ * dst_stride__);
                  const uint32_t *srow__ = src__ + (size_t)sy__ * lstride_px__;
                  uint32_t lx__;

                  for (lx__ = 0; lx__ < dw__; lx__++) {
                    uint32_t sx__ = crop_big__ ? (cx__ + lx__)
                                    : (lvis_w__ == 900u && dw__ == 720u)
                                        ? (lx__ * 5u + 3u) / 4u
                                        : (lx__ * lvis_w__) / dw__;
                    uint32_t px__ = srow__[sx__];
                    uint32_t a__ = px__ >> 24;

                    if (a__ == 0u) {
                      continue;
                    }
                    nz_ml__++;
                    if (a__ == 0xFFu) {
                      row__[lx__] = px__;
                    } else {
                      uint32_t bg__ = row__[lx__];
                      uint32_t ia__ = 255u - a__;
                      uint32_t r__ = (((px__ >> 16) & 0xFFu) * a__ +
                                      ((bg__ >> 16) & 0xFFu) * ia__) /
                                     255u;
                      uint32_t g__ = (((px__ >> 8) & 0xFFu) * a__ +
                                      ((bg__ >> 8) & 0xFFu) * ia__) /
                                     255u;
                      uint32_t b__ =
                          ((px__ & 0xFFu) * a__ + (bg__ & 0xFFu) * ia__) / 255u;

                      row__[lx__] =
                          0xFF000000u | (r__ << 16) | (g__ << 8) | b__;
                    }
                  }
                }
              }
              if (ldata__) {
                cpu_physical_memory_unmap(ldata__, lmapsize__, 0, 0);
              }
              total_ml_nz__ += nz_ml__;
              if (li__ == 2) {
                static uint32_t last_xcm2_nz__ = UINT32_MAX;
                static int xcm2_trans_log__;
                uint32_t diff__ =
                    (last_xcm2_nz__ == UINT32_MAX)
                        ? UINT32_MAX
                        : (nz_ml__ > last_xcm2_nz__ ? nz_ml__ - last_xcm2_nz__
                                                    : last_xcm2_nz__ - nz_ml__);

                if (nz_ml__ != last_xcm2_nz__ &&
                    (nz_ml__ == 0u || last_xcm2_nz__ == 0u ||
                     diff__ >= 10000u) &&
                    xcm2_trans_log__ < 32) {
                  last_xcm2_nz__ = nz_ml__;
                  xcm2_trans_log__++;
                  fprintf(stderr,
                          "[r8] ML_XCM_STATE: XCM[2] nz=%u "
                          "ov_mode=%u at %lld ms\n",
                          (unsigned)nz_ml__, (unsigned)r8_ldl(0x0001EAA0u),
                          (long long)qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL));
                }
              }
              if (nz_ml__ > 0 && !(ml_logged_mask__ & (1u << li__))) {
                ml_logged_mask__ |= (1u << li__);
                fprintf(stderr,
                        "[r8] ML_XCM: composited XCM[%d] marv=0x%08x "
                        "bmp=0x%08x stride=%u vis=%ux%u nz=%u\n",
                        li__, (unsigned)lm__, (unsigned)lbmp__,
                        (unsigned)lstride_px__, (unsigned)lvis_w__,
                        (unsigned)lh__, (unsigned)nz_ml__);
              }
            }
          }
          if (total_ml_nz__ > 0) {
            ml_nz_frames__++;
          }
          if ((ml_seen_mask__ & (1u << 2))) {
            int64_t now_ml__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);

            if (xcm2_seen_ms__ < 0) {
              xcm2_seen_ms__ = now_ml__;
            }
            if (!lv_prop_sent__ && now_ml__ - xcm2_seen_ms__ >= 2000) {
              const char *om__ = getenv("R8_OPEN_MENU");

              lv_prop_sent__ = 1;
              if (om__ && om__[0] == '3') {
                uint32_t prop_val__ = 0u;
                uint32_t prop_id__ = 0x80050022u;
                uint32_t wake_one__ = 1u;

                cpu_physical_memory_write(0xDFFC4E1Cu, &prop_val__, 4);
                cpu_physical_memory_write(0xDFFC4E18u, &prop_id__, 4);
                cpu_physical_memory_write(0xDFFC4E00u, &wake_one__, 4);
                if (!getenv("R8_KEEP_CANON_HUD") && r8_ldl(0x0001EAA0u) == 0u) {
                  uint32_t ov_mode__ = 3u;

                  cpu_physical_memory_write(0x0001EAA0u, &ov_mode__, 4);
                }
                fprintf(stderr,
                        "[r8] ML_LV: queued PROP_LV_ACTION(0x80050022)=0, "
                        "LV_OVERLAYS_MODE(0x1eaa0)=%u at %lld ms\n",
                        (unsigned)r8_ldl(0x0001EAA0u), (long long)now_ml__);
              }
            }
          }
          if (getenv("R8_OV_CYCLE")) {
            static struct {
              int64_t ms;
              uint32_t val;
              int done;
            } ov_seq__[16];
            static int ov_n__;
            static int ov_init__;
            int64_t now_ov__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
            int oi__;

            if (!ov_init__) {
              const char *oc__ = getenv("R8_OV_CYCLE");

              ov_init__ = 1;
              while (oc__ && *oc__ && ov_n__ < 16) {
                char *end1__ = NULL;
                long ms_v__ = strtol(oc__, &end1__, 0);

                if (!end1__ || *end1__ != ':') {
                  break;
                }
                char *end2__ = NULL;
                unsigned long mode_v__ = strtoul(end1__ + 1, &end2__, 0);

                ov_seq__[ov_n__].ms = (int64_t)ms_v__;
                ov_seq__[ov_n__].val = (uint32_t)mode_v__;
                ov_seq__[ov_n__].done = 0;
                ov_n__++;
                oc__ = (end2__ && *end2__ == ',') ? (end2__ + 1) : NULL;
              }
            }
            for (oi__ = 0; oi__ < ov_n__; oi__++) {
              if (!ov_seq__[oi__].done && now_ov__ >= ov_seq__[oi__].ms) {
                ov_seq__[oi__].done = 1;
                cpu_physical_memory_write(0x0001EAA0u, &ov_seq__[oi__].val, 4);
                fprintf(stderr,
                        "[r8] LV_OV_CYCLE: LV_OVERLAYS_MODE(0x1eaa0) "
                        "-> %u at %lld ms\n",
                        (unsigned)ov_seq__[oi__].val, (long long)now_ov__);
              }
            }
          }
          if (getenv("R8_DUMP_NATIVE") && !ml_dumped__ &&
              ml_nz_frames__ >= 10u) {
            FILE *mf__ = fopen("/tmp/r8_ml_xcm_fb.ppm", "wb");

            ml_dumped__ = 1;
            if (mf__) {
              uint32_t dy__, dx__;

              fprintf(mf__, "P6\n%u %u\n255\n", dw__, dh__);
              for (dy__ = 0; dy__ < dh__; dy__++) {
                const uint32_t *r2__ =
                    (const uint32_t *)(dst__ + (size_t)dy__ * dst_stride__);

                for (dx__ = 0; dx__ < dw__; dx__++) {
                  uint32_t p__ = r2__[dx__];
                  uint8_t rgb2__[3] = {
                      (uint8_t)((p__ >> 16) & 0xFF),
                      (uint8_t)((p__ >> 8) & 0xFF),
                      (uint8_t)(p__ & 0xFF),
                  };

                  fwrite(rgb2__, 1, 3, mf__);
                }
              }
              fclose(mf__);
              fprintf(stderr,
                      "[r8] ML_XCM: wrote /tmp/r8_ml_xcm_fb.ppm "
                      "(%ux%u, ml_nz=%u)\n",
                      dw__, dh__, total_ml_nz__);
            }
          }
        }
      }
      /* R8_FINAL_DUMP=<path>: write the FINAL composited 720x480 frame
       * (sensor + Canon XCM[0] + ML XCM[2]) right before it is handed to
       * the display. Unlike /tmp/r8_sensor_fb.ppm (written earlier, before
       * the ML_XCM loop) this one really contains ML Menu / Global Draw. */
      if (getenv("R8_FINAL_DUMP")) {
        static int fd_done__;
        int64_t fdn__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
        int64_t fdt__ = getenv("R8_DUMP_AT")
                            ? (int64_t)strtoul(getenv("R8_DUMP_AT"), NULL, 0)
                            : 9000;

        if (!fd_done__ && fdn__ > fdt__) {
          fd_done__ = 1;
          if (r8_write_surface_ppm(getenv("R8_FINAL_DUMP"), ds, dw__, dh__)) {
            fprintf(stderr, "[r8] FINAL_DUMP: wrote %s (%ux%u)\n",
                    getenv("R8_FINAL_DUMP"), dw__, dh__);
          }
        }
      }
      /* R8_SNAP_DIR=<dir> + R8_SNAP_AT=<ms1>,<ms2>,...: capture up to 32
       * sequential composited 720x480 frames during one continuous run. */
      if (getenv("R8_SNAP_DIR") && getenv("R8_SNAP_AT")) {
        static struct {
          int64_t ms;
          int done;
        } snap__[32];
        static int snap_n__, snap_init__;
        int64_t snow__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
        int si__;

        if (!snap_init__) {
          const char *sc__ = getenv("R8_SNAP_AT");

          snap_init__ = 1;
          while (sc__ && *sc__ && snap_n__ < 32) {
            char *se__ = NULL;
            long sv__ = strtol(sc__, &se__, 0);

            if (se__ == sc__) {
              break;
            }
            snap__[snap_n__].ms = (int64_t)sv__;
            snap__[snap_n__].done = 0;
            snap_n__++;
            sc__ = (*se__ == ',') ? (se__ + 1) : NULL;
          }
        }
        for (si__ = 0; si__ < snap_n__; si__++) {
          if (!snap__[si__].done && snow__ >= snap__[si__].ms) {
            char spath__[512];

            snap__[si__].done = 1;
            snprintf(spath__, sizeof(spath__), "%s/snap_%02d_%05lldms.ppm",
                     getenv("R8_SNAP_DIR"), si__ + 1, (long long)snow__);
            if (r8_write_surface_ppm(spath__, ds, dw__, dh__)) {
              fprintf(stderr, "[r8] SNAP #%02d: wrote %s at %lld ms\n",
                      si__ + 1, spath__, (long long)snow__);
            }
          }
        }
      }
      r8_video_write_frame(ds, dw__, dh__);
      dpy_gfx_replace_surface(s->con, ds);
      dpy_gfx_update_full(s->con);
    }
    if (getenv("R8_DUMP_NATIVE") &&
        qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 6000) {
      static int dumped_native__;

      if (!dumped_native__) {
        uint32_t nz__ = 0, nz_a__ = 0, y__, x__;
        FILE *f__ = fopen("/tmp/r8_native_fb.ppm", "wb");

        dumped_native__ = 1;
        if (f__) {
          fprintf(f__, "P6\n%u %u\n255\n", w, h);
        }
        for (y__ = 0; y__ < h; y__++) {
          const uint32_t *row__ =
              (const uint32_t *)((const uint8_t *)data + (size_t)y__ * stride);
          for (x__ = 0; x__ < w; x__++) {
            uint32_t px__ = row__[x__];
            uint8_t rgb__[3] = {
                (uint8_t)((px__ >> 16) & 0xFF),
                (uint8_t)((px__ >> 8) & 0xFF),
                (uint8_t)(px__ & 0xFF),
            };

            if (px__ != 0) {
              nz_a__++;
            }
            if ((px__ & 0x00FFFFFFu) != 0) {
              nz__++;
            }
            if (f__) {
              fwrite(rgb__, 1, 3, f__);
            }
          }
        }
        if (f__) {
          fclose(f__);
        }
        fprintf(stderr,
                "[r8] NATIVE_FB: marv=0x%08x bmp=0x%08x %ux%u "
                "nonzero_rgb=%u nonzero_argb=%u -> /tmp/r8_native_fb.ppm\n",
                (unsigned)marv, (unsigned)bitmap, w, h, nz__, nz_a__);
        /* Kiem tra them MenuMain handle [0x1EEE4], MARV1 va 4 layer _pXCM */
        {
          uint32_t mm__ = r8_ldl(0x1EEE4);
          uint32_t pxcm__ = r8_ldl(0x145950);
          int li__;

          fprintf(stderr, "[r8] MenuMain[0x1EEE4]=0x%08x _pXCM=0x%08x\n",
                  (unsigned)mm__, (unsigned)pxcm__);
          if (mm__ >= 0x1000 && mm__ < 0x3F000000) {
            fprintf(
                stderr,
                "[r8] dialog sig: [0x%08x]=0x%08x expect[0x18A50]=0x%08x %s\n",
                (unsigned)mm__, (unsigned)r8_ldl(mm__),
                (unsigned)r8_ldl(0x18A50),
                r8_ldl(mm__) == r8_ldl(0x18A50) ? "MATCH" : "MISMATCH");
          }
          /* Dump Winsys refresh/draw flags @0x18B5C (+00..+2C) & DispDev
           * @0x1016C */
          {
            uint32_t ws__[12];
            uint32_t dd__ = r8_ldl(0x1016C);
            int k__;

            cpu_physical_memory_read(0x18B5Cu, ws__, sizeof(ws__));
            fprintf(stderr,
                    "[r8] WINSYS[0x18B5C]: +00=%x +04=%x +08=%x +0c(lock)=%x "
                    "+10(dis)=%x +14(mode)=%x +28(pend)=%x | "
                    "DispDev[0x1016C]=0x%08x\n",
                    (unsigned)ws__[0], (unsigned)ws__[1], (unsigned)ws__[2],
                    (unsigned)ws__[3], (unsigned)ws__[4], (unsigned)ws__[5],
                    (unsigned)ws__[10], (unsigned)dd__);
            {
              uint32_t vm__[8];

              cpu_physical_memory_read(0x18B2Cu, vm__, sizeof(vm__));
              fprintf(stderr,
                      "[r8] VMIX[0x18B2C]: +08=%x +0c=%x +10=%x +14=%x "
                      "+18(en)=%x\n",
                      (unsigned)vm__[2], (unsigned)vm__[3], (unsigned)vm__[4],
                      (unsigned)vm__[5], (unsigned)vm__[6]);
            }
            /* Also dump the 6 window layers at [0x1459EC - 0x60 = 0x14598C] */
            for (k__ = 0; k__ < 6; k__++) {
              uint32_t win__ = r8_ldl(0x14598Cu + k__ * 4);
              int depth__ = 0;

              while (win__ >= 0x1000 && depth__ < 16) {
                fprintf(stderr,
                        "[r8]   WIN[%d].%d=0x%08x vis=%u rect=(%u,%u %ux%u) "
                        "cb=0x%08x arg=0x%08x next=0x%08x\n",
                        k__, depth__, (unsigned)win__,
                        (unsigned)r8_ldl(win__ + 0x04),
                        (unsigned)r8_ldl(win__ + 0x10),
                        (unsigned)r8_ldl(win__ + 0x14),
                        (unsigned)r8_ldl(win__ + 0x18),
                        (unsigned)r8_ldl(win__ + 0x1C),
                        (unsigned)r8_ldl(win__ + 0x20),
                        (unsigned)r8_ldl(win__ + 0x24),
                        (unsigned)r8_ldl(win__ + 0x30));
                win__ = r8_ldl(win__ + 0x30);
                depth__++;
              }
            }
            if (getenv("R8_ZICO_DUMP")) {
              fprintf(stderr,
                      "[r8] LV_STATE 373F0=%08x/%08x/%08x/%08x "
                      "153EC(+04=%08x +14=%x +18=%x +20=%x +40=%x) "
                      "1EAA0=%x/%x VPM=%x/%x dlgs=(%08x,%08x,%08x,%08x)\n",
                      r8_ldl(0x373F0u), r8_ldl(0x373F4u), r8_ldl(0x373F8u),
                      r8_ldl(0x373FCu), r8_ldl(0x153F0u), r8_ldl(0x15400u),
                      r8_ldl(0x15404u), r8_ldl(0x1540Cu), r8_ldl(0x1542Cu),
                      r8_ldl(0x1EAA0u), r8_ldl(0x1EAA4u), r8_ldl(0x30C44u),
                      r8_ldl(0x30C48u), r8_ldl(0x30AE0u), r8_ldl(0x30BB8u),
                      r8_ldl(0x30BACu), r8_ldl(0x155D8u));
            }
          }
          for (li__ = 0; li__ < 4; li__++) {
            uint32_t lm__ = pxcm__ ? r8_ldl(pxcm__ + 0x1658 + li__ * 0x24) : 0;
            uint32_t lb__ = lm__ ? r8_ldl(lm__ + 4) : 0;
            uint32_t lw__ = lm__ ? r8_ldl(lm__ + 0x1C) : 0;
            uint32_t lh__ = lm__ ? r8_ldl(lm__ + 0x20) : 0;
            uint32_t lnz__ = 0;

            if (lb__ >= 0x01000000 && lb__ < 0x3F000000 && lw__ > 0 &&
                lh__ > 0) {
              uint32_t buf__[1024];
              uint32_t step__ = 0;

              for (step__ = 0; step__ < 512; step__++) {
                uint32_t k__;

                cpu_physical_memory_read(lb__ + step__ * sizeof(buf__), buf__,
                                         sizeof(buf__));
                for (k__ = 0; k__ < 1024; k__++) {
                  if (buf__[k__] != 0) {
                    lnz__++;
                  }
                }
              }
            }
            fprintf(stderr,
                    "[r8] XCM[%d]: marv=0x%08x bmp=0x%08x %ux%u nz=%u\n", li__,
                    (unsigned)lm__, (unsigned)lb__, (unsigned)lw__,
                    (unsigned)lh__, (unsigned)lnz__);
          }
        }
      }
    }

    cpu_physical_memory_unmap(data, mapsize, 0, 0);

    /* R8_OLCDBG: probe StartShootOlcApp early-return guard + OLC globals. */
    if (getenv("R8_OLCDBG") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 8000) {
      static int done__;

      if (!done__) {
        done__ = 1;
        fprintf(stderr, "[r8] OLC guard[0x1EC70]=0x%08x  [0x1EC74]=0x%08x\n",
                (unsigned)r8_ldl(0x1EC70u), (unsigned)r8_ldl(0x1EC74u));
      }
    }
    /* R8_SHOWALL: force every window in layer 0 visible (+0x04 = 1),
     * then ask for a repaint, to see what the app actually built. */
    if (getenv("R8_SHOWALL") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 7000) {
      static int done__;

      if (!done__) {
        uint32_t w__ = r8_ldl(0x14598Cu);
        uint32_t one__ = 1, zero__ = 0;
        int i__;

        done__ = 1;
        for (i__ = 0; i__ < 24 && w__ >= 0x1000u; i__++) {
          cpu_physical_memory_write(w__ + 4u, &one__, 4);
          fprintf(stderr, "[r8] SHOWALL win[%02d]=0x%08x vis->1 (was %s)\n",
                  i__, w__, "?");
          w__ = r8_ldl(w__ + 0x30u);
        }
        cpu_physical_memory_write(0xE004560Cu, &zero__, 4);
        cpu_physical_memory_write(0xE0045700u, &one__, 4);
      }
    }
    /* R8_WINS: walk WIN[0] child list to see what dialogs exist. */
    if (getenv("R8_WINS") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 8000) {
      static int done__;

      if (!done__) {
        uint32_t w__ = r8_ldl(0x14598Cu);
        int i__;

        done__ = 1;
        {
          uint32_t lt__ = r8_ldl(0x00E083C64Cu) - 96u;
          int k__;

          fprintf(stderr, "[r8] LAYERS base=0x%08x :", lt__);
          for (k__ = 0; k__ < 6; k__++) {
            fprintf(stderr, " %08x", r8_ldl(lt__ + (uint32_t)k__ * 4u));
          }
          fprintf(stderr, "\n");
          {
            uint32_t cb__ = 0x00E083BD04u;
            uint32_t cl__ = r8_ldl(cb__) + 0x30u;
            uint32_t lx__ = cl__, ly__ = cl__ + 24u;
            uint32_t lw__ = cl__ + 48u, lh__ = cl__ + 72u;

            fprintf(stderr, "[r8] CLIP base=0x%08x:", cl__);
            for (k__ = 0; k__ < 6; k__++) {
              fprintf(stderr, " [x=%u y=%u w=%u h=%u]",
                      r8_ldl(lx__ + (uint32_t)k__ * 4u),
                      r8_ldl(ly__ + (uint32_t)k__ * 4u),
                      r8_ldl(lw__ + (uint32_t)k__ * 4u),
                      r8_ldl(lh__ + (uint32_t)k__ * 4u));
            }
            fprintf(stderr, "\n");
          }
        }
        fprintf(stderr, "[r8] WINS root=0x%08x\n", w__);
        for (i__ = 0; i__ < 14 && w__ >= 0x1000u; i__++) {
          uint32_t arg__ = r8_ldl(w__ + 0x14);
          uint32_t cb__ = r8_ldl(w__ + 0x10);

          fprintf(stderr,
                  "[r8]  win[%02d]=0x%08x : %08x %08x %08x %08x %08x %08x"
                  " %08x %08x\n",
                  i__, w__, r8_ldl(w__), r8_ldl(w__ + 4), r8_ldl(w__ + 8),
                  r8_ldl(w__ + 0xC), cb__, arg__, r8_ldl(w__ + 0x18),
                  r8_ldl(w__ + 0x1C));
          w__ = r8_ldl(w__ + 0x30);
        }
      }
    }
    /* R8_TABTBL: dump the tab-id -> position table used by the tab-bar
     * update (0xE0B76F10), 10 entries of 8 bytes at [0xE0B770A0]. */
    if (getenv("R8_TABTBL") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 8000) {
      static int done__;

      if (!done__) {
        uint32_t base__ = 0x00164834u; /* [0xE0B770A0] in ROM */
        int i__;

        done__ = 1;
        fprintf(stderr, "[r8] TABTBL base=0x%08x\n", base__);
        for (i__ = 0; i__ < 10; i__++) {
          uint32_t e__ = base__ + (uint32_t)i__ * 8u;

          fprintf(stderr, "[r8]   [%d] id=0x%08x val=0x%04x\n", i__,
                  r8_ldl(e__), r8_ldl(e__ + 4u) & 0xFFFFu);
        }
      }
    }
    /* R8_ML_CHECK: after boot, scan guest RAM for Magic Lantern's own
     * strings. If they are present the chainloaded binary really executed
     * and copied its data, rather than the CPU merely reaching ROM. */
    if (getenv("R8_ML_CHECK") && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 8000) {
      static int done__;

      if (!done__) {
        static uint8_t page[0x10000];
        uint64_t base;
        int hits = 0;

        done__ = 1;
        for (base = 0; base < 0x10000000ull; base += sizeof(page)) {
          uint64_t chunk = sizeof(page);
          uint64_t i;
          void *p;

          p = cpu_physical_memory_map(base, &chunk, false);
          if (p == NULL) {
            continue;
          }
          cpu_physical_memory_unmap(p, chunk, 0, 0);
          if (chunk < 0x1000) {
            continue;
          }
          if (chunk > sizeof(page)) {
            chunk = sizeof(page);
          }
          cpu_physical_memory_read(base, page, chunk);
          for (i = 0; i + 16 < chunk; i += 4) {
            if (!memcmp(page + i, "Magic Lantern", 13) ||
                !memcmp(page + i, "copy_and_restart", 16)) {
              if (hits < 6) {
                hits++;
                fprintf(stderr, "[r8] ML: signature at 0x%llx: %.32s\n",
                        (unsigned long long)(base + i),
                        (const char *)(page + i));
              }
            }
          }
        }
        fprintf(stderr, "[r8] ML: %d signature(s) found in RAM\n", hits);
      }
    }

    /* R8_INJECT=<cmd>[,<cmd>...]: inject GUI commands from the host, one
     * every 1.2 s, so any command can be probed without the (removed)
     * R8_KEYSWEEP sweep driver. */
    if (getenv("R8_INJECT")) {
      static int idx__;
      static int64_t next__;
      static int n__;
      int64_t now__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);

      if (!n__) {
        const char *c__ = getenv("R8_INJECT");

        while (*c__ && n__ < 64) {
          char *e__;
          (void)strtoul(c__, &e__, 0);

          if (e__ == c__) {
            break;
          }
          if (idx__ >= 0) {
            /* first pass just counts */
          }
          n__++;
          c__ = e__;
          while (*c__ == ',' || *c__ == ' ') {
            c__++;
          }
        }
        next__ = now__ + 7000;
      }
      if (n__ && now__ >= next__ && idx__ < n__) {
        const char *c__ = getenv("R8_INJECT");
        unsigned long v__ = 0;
        int k__ = 0;
        char *e__;

        while (k__ <= idx__ && *c__) {
          v__ = strtoul(c__, &e__, 0);
          c__ = e__;
          while (*c__ == ',' || *c__ == ' ') {
            c__++;
          }
          k__++;
        }
        {
          uint32_t pend__ = (uint32_t)v__;
          uint32_t wake__ = 1u;

          if (getenv("R8_INJECT_VAL")) {
            uint32_t val__ =
                (uint32_t)strtoul(getenv("R8_INJECT_VAL"), NULL, 0);

            cpu_physical_memory_write(0xE004562Cu, &val__, 4);
          }
          cpu_physical_memory_write(0xE004560Cu, &pend__, 4);
          cpu_physical_memory_write(0xE0045700u, &wake__, 4);
          fprintf(stderr, "[r8] INJECT #%d cmd=0x%02lx\n", idx__, v__);
          r8_kb_last_cmd = (int)v__;
          r8_kb_sig_at = now__ + 1200;
        }
        idx__++;
        next__ = now__ + 2000; /* > dump delay 1200ms, tránh race */
      }
    }

    /* R8_AUTO_BTN: inject Canon button sequence via 0xDFFC4E14 under R8_ML_XCM
     * (up to 32 steps; 0xFF = pause 1 step; R8_AUTO_BTN_STEP_MS = interval ms)
     */
    if (getenv("R8_AUTO_BTN") && getenv("R8_ML_XCM")) {
      static int ab_init__, ab_idx__, ab_cnt__;
      static uint8_t ab_seq__[32];
      static int64_t ab_next__, ab_step_ms__ = 1000;
      int64_t now_ab__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);

      if (!ab_init__) {
        const char *c__ = getenv("R8_AUTO_BTN");
        const char *ms_s__ = getenv("R8_AUTO_BTN_MS");
        const char *st_s__ = getenv("R8_AUTO_BTN_STEP_MS");
        int64_t start_ms__ = ms_s__ ? (int64_t)strtoul(ms_s__, NULL, 0) : 8000;

        if (st_s__) {
          ab_step_ms__ = (int64_t)strtoul(st_s__, NULL, 0);
          if (ab_step_ms__ < 100) {
            ab_step_ms__ = 100;
          }
        }
        ab_init__ = 1;
        while (*c__ && ab_cnt__ < 32) {
          char *e__;
          unsigned long v__ = strtoul(c__, &e__, 0);
          if (e__ == c__) {
            break;
          }
          ab_seq__[ab_cnt__++] = (uint8_t)v__;
          c__ = e__;
          while (*c__ == ',' || *c__ == ' ') {
            c__++;
          }
        }
        ab_next__ = start_ms__;
      }
      if (ab_idx__ < ab_cnt__ && now_ab__ >= ab_next__) {
        uint32_t disp_on__ = 0;

        cpu_physical_memory_read(0x10340u, &disp_on__, 4);
        /* Opening the ML menu drives Canon's DISPLAY_IS_ON to 0, which
         * would stall the rest of a scripted button sequence forever.
         * R8_AUTO_BTN_FORCE=1 keeps feeding buttons regardless; it is a
         * test-harness aid only. */
        if (disp_on__ || getenv("R8_AUTO_BTN_FORCE")) {
          if (ab_seq__[ab_idx__] == 0xFFu) {
            fprintf(stderr, "[r8] AUTO_BTN #%d -> WAIT @ %" PRId64 " ms\n",
                    ab_idx__, now_ab__);
          } else {
            r8_kb_push(ab_seq__[ab_idx__]);
            fprintf(stderr,
                    "[r8] AUTO_BTN #%d -> btn 0x%02x @ %" PRId64 " ms\n",
                    ab_idx__, ab_seq__[ab_idx__], now_ab__);
          }
          ab_idx__++;
          ab_next__ = now_ab__ + ab_step_ms__;
        }
      }
    }

    /* R8_KB service: keyboard commands queued by r8_kbd_event. The
     * request is applied from this 30 Hz tick (writing it straight from
     * the input handler lost most presses). */
    {
      static int64_t next_c__;
      int64_t now_c__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
      uint8_t cmd__;

      if (!next_c__) {
        next_c__ = now_c__ + 500;
      }
      /* Direct tab jump (keys 1..9, 0). The tab index lives in RAM at
       * 0xE0045800; queuing 0xFFFF then poking the wake flag makes the
       * guest stub re-run the tab-bar update with the new index. */
      if (now_c__ >= next_c__ && r8_kb_want_tab >= 0 && !getenv("R8_ML_XCM")) {
        uint32_t tv__ = (uint32_t)r8_kb_want_tab;
        uint32_t pend__ = 0xFFFFu;
        uint32_t wake__ = 1u;

        cpu_physical_memory_write(0xE0045800u, &tv__, 4);
        cpu_physical_memory_write(0xE004560Cu, &pend__, 4);
        cpu_physical_memory_write(0xE0045700u, &wake__, 4);
        fprintf(stderr, "[r8] KB: applied tab %d\n", r8_kb_want_tab);
        r8_kb_last_tab = r8_kb_want_tab;
        r8_kb_want_tab = -1;
        r8_kb_last_cmd = -1;
        r8_kb_sig_at = now_c__ + 600;
        next_c__ = now_c__ + 200;
      } else if (now_c__ >= next_c__ && getenv("R8_ML_XCM")) {
        uint32_t cur_btn__ = 0;

        cpu_physical_memory_read(0xDFFC4E14u, &cur_btn__, 4);
        if (cur_btn__ == 0 && r8_kb_pop(&cmd__)) {
          uint32_t btn__ = (uint32_t)cmd__ | 0x100u;

          cpu_physical_memory_write(0xDFFC4E14u, &btn__, 4);
          fprintf(stderr, "[r8] ML_KB: posted BGMT 0x%02x\n", cmd__);
          r8_kb_last_cmd = (int)cmd__;
          r8_kb_sig_at = now_c__ + 600;
          next_c__ = now_c__ + 200;
        }
      } else if (now_c__ >= next_c__ && r8_kb_pop(&cmd__)) {
        uint32_t pend__ = (uint32_t)cmd__;
        uint32_t wake__ = 1u;

        cpu_physical_memory_write(0xE004560Cu, &pend__, 4);
        cpu_physical_memory_write(0xE0045700u, &wake__, 4);
        fprintf(stderr, "[r8] KB: applied gui cmd 0x%02x\n", cmd__);
        r8_kb_last_cmd = (int)cmd__;
        r8_kb_sig_at = now_c__ + 600;
        next_c__ = now_c__ + 200;
      }
    }
    if (r8_kb_sig_at && qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) >= r8_kb_sig_at) {
      uint32_t bm__ = r8_best_marv();
      uint32_t sig__ = r8_marv_sig(bm__);

      r8_kb_sig_at = 0;
      if (r8_kb_last_cmd >= 0) {
        fprintf(stderr, "[r8] KB: cmd=0x%02x rendered sig=0x%08x\n",
                r8_kb_last_cmd, sig__);
        /* Dumping 2048x1080 costs ~6.6 MB and stalls the guest, so it
         * is opt-in for automated tests. F12 always dumps. */
        if (getenv("R8_KB_DUMP")) {
          r8_kb_dump(sig__);
        }
        r8_kb_last_cmd = -1;
      } else {
        fprintf(stderr, "[r8] KB: tab=%d rendered sig=0x%08x\n", r8_kb_last_tab,
                sig__);
      }
    }
  }
}

void r8_pcring_dump(int n);

static uint32_t r8_zico_regs[16];

static bool r8_zico_dump_on(void) {
  static int on__ = -1;

  if (on__ < 0) {
    on__ = getenv("R8_ZICO_DUMP") ? 1 : 0;
  }
  return on__ != 0;
}

/* Real Canon ROM TrueType glyphs (CUD Gothic + ICP2gaijiVer6) pre-rasterized
 * at 16/22/28 px into 8-bit alpha bitmaps. */
#include "r8_font_aa.h"

#define R8_TEXT_MAX_CHARS 128
#define R8_TEXT_MAX_PX 2048
#define R8_TEXT_MAX_ROWS 64

/* ------------------------------------------------------------------
 * Canon "Jedi" sprite (magic 0x000C9999) -- OpenVG 1.1 path subset.
 *
 * The resource is a command stream; the ones we need are
 *   0xBBB1 : fill colour (ARGB, u32 at payload+0)
 *   0xAAA0 : VGPathSegment opcodes (u16 count at payload+0, then bytes)
 *   0xAAA1 : int16 scalars  (u16 count at payload+0), fixed point <<2
 *   0xAAAC : end of shape
 * Opcode -> scalar count follows Khronos OpenVG 1.1:
 *   00 CLOSE 0 | 02 MOVE 2 | 04 LINE 2 | 06 HLINE 1 | 08 VLINE 1
 *   0A QUAD 4  | 0C CUBIC 6
 * Verified against tab icon 0xE395482C (12==12) and OLC panel
 * 0xE3814E58 (38==38).
 * ------------------------------------------------------------------ */
#define R8_MAX_EDGES 4096

static bool r8_zico_trace(void);

static void r8_span_fill(uint32_t bmp, uint32_t str, uint32_t mw, int32_t y,
                         int32_t xa, int32_t xb, uint32_t argb) {
  static uint32_t sbuf[2048];
  uint32_t sa = argb >> 24;
  int32_t x, w;

  if (xa < 0) {
    xa = 0;
  }
  if (xb > (int32_t)mw) {
    xb = (int32_t)mw;
  }
  if (xb <= xa) {
    return;
  }
  w = xb - xa;
  if (sa == 0xFFu) {
    for (x = 0; x < w; x++) {
      sbuf[x] = argb;
    }
    cpu_physical_memory_write(bmp + (uint64_t)y * str + (uint64_t)xa * 4u, sbuf,
                              (size_t)w * 4u);
    return;
  }
  cpu_physical_memory_read(bmp + (uint64_t)y * str + (uint64_t)xa * 4u, sbuf,
                           (size_t)w * 4u);
  for (x = 0; x < w; x++) {
    uint32_t d = sbuf[x];
    uint32_t sr = (argb >> 16) & 0xFFu, sg = (argb >> 8) & 0xFFu;
    uint32_t sb = argb & 0xFFu;
    uint32_t dr = (d >> 16) & 0xFFu, dg = (d >> 8) & 0xFFu, db = d & 0xFFu;
    uint32_t ia = 255u - sa;

    sr = (sr * sa + dr * ia) / 255u;
    sg = (sg * sa + dg * ia) / 255u;
    sb = (sb * sa + db * ia) / 255u;
    sbuf[x] = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
  }
  cpu_physical_memory_write(bmp + (uint64_t)y * str + (uint64_t)xa * 4u, sbuf,
                            (size_t)w * 4u);
}

struct R8PathCtx {
  uint32_t bmp, str, mw, mh;
  float dx, dy, dw, dh; /* destination rect */
  float cw, ch;         /* resource canvas size */
  float otx, oty;       /* per-sprite translation (0x2222) */
  float osx, osy;       /* per-group scale (0x2222 flags 0x04/0x20) */
  float sx, sy;         /* canvas -> dest scale */
  int nine_slice;       /* >0 if 0xAAAC nine_slice_id != 0 */
  uint32_t color;
  float *ed; /* canvas-space edges: x0,y0,x1,y1 */
  int nedges, maxe;
  float cminx, cmaxx, cminy, cmaxy; /* canvas-space bbox */
};

/* Add one edge in canvas space. */
static void r8_add_edge(struct R8PathCtx *c, float x0, float y0, float x1,
                        float y1) {
  float *e;

  if (c->nedges >= c->maxe) {
    return;
  }
  if (y0 == y1) {
    return; /* horizontal: no crossings */
  }
  e = c->ed + (size_t)c->nedges * 4u;
  e[0] = x0;
  e[1] = y0;
  e[2] = x1;
  e[3] = y1;
  c->nedges++;
  if (x0 < c->cminx)
    c->cminx = x0;
  if (x0 > c->cmaxx)
    c->cmaxx = x0;
  if (x1 < c->cminx)
    c->cminx = x1;
  if (x1 > c->cmaxx)
    c->cmaxx = x1;
  if (y0 < c->cminy)
    c->cminy = y0;
  if (y0 > c->cmaxy)
    c->cmaxy = y0;
  if (y1 < c->cminy)
    c->cminy = y1;
  if (y1 > c->cmaxy)
    c->cmaxy = y1;
}

/* Even-odd fill across every edge of the shape, so inner contours cut holes
 * (icon frames, TV outline, gear annulus) instead of being painted solid. */
static void r8_fill_edges(struct R8PathCtx *c) {
  static float xs[2048];
  static float tx[16384];
  int y, i;
  int lo, hi;
  float ox = 0.0f, oy = 0.0f;
  float bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;

  if (c->nedges < 2 || c->nedges * 4 > (int)(sizeof(tx) / sizeof(tx[0]))) {
    return;
  }
  if (c->nine_slice > 0) {
    float k0 = (c->sx < c->sy) ? c->sx : c->sy;
    float cs = (k0 < 0.5f) ? k0 : 0.5f;
    int sym_x = (c->cminx < 0.0f && c->cmaxx > 0.0f);
    int sym_y = (c->cminy < 0.0f && c->cmaxy > 0.0f);
    int lsx = 1, lsy = 1;

    for (i = 0; i < c->nedges; i++) {
      float *e = c->ed + (size_t)i * 4u;
      float *t = tx + (size_t)i * 4u;
      float x0 = e[0], y0 = e[1], x1 = e[2], y1 = e[3];

      if (sym_x) {
        int s0 = (x0 > 0.0f)   ? 1
                 : (x0 < 0.0f) ? -1
                 : (x1 > 0.0f) ? 1
                 : (x1 < 0.0f) ? -1
                               : lsx;
        int s1 = (x1 > 0.0f)   ? 1
                 : (x1 < 0.0f) ? -1
                 : (x0 > 0.0f) ? 1
                 : (x0 < 0.0f) ? -1
                               : lsx;
        lsx = s1;
        t[0] = (s0 > 0) ? (c->dx + x0 * cs) : (c->dx + c->dw + x0 * cs);
        t[2] = (s1 > 0) ? (c->dx + x1 * cs) : (c->dx + c->dw + x1 * cs);
      } else if (c->cminx < 0.0f && c->cmaxx == 0.0f) {
        t[0] = (x0 == 0.0f) ? ((y0 == 0.0f) ? c->dx : (c->dx + c->dw))
                            : (c->dx + c->dw + x0 * cs);
        t[2] = (x1 == 0.0f) ? ((y1 == 0.0f) ? c->dx : (c->dx + c->dw))
                            : (c->dx + c->dw + x1 * cs);
      } else {
        t[0] = (x0 == 0.0f && y0 != 0.0f) ? (c->dx + c->dw) : (c->dx + x0 * cs);
        t[2] = (x1 == 0.0f && y1 != 0.0f) ? (c->dx + c->dw) : (c->dx + x1 * cs);
      }

      if (sym_y) {
        int s0 = (y0 > 0.0f)   ? 1
                 : (y0 < 0.0f) ? -1
                 : (y1 > 0.0f) ? 1
                 : (y1 < 0.0f) ? -1
                               : lsy;
        int s1 = (y1 > 0.0f)   ? 1
                 : (y1 < 0.0f) ? -1
                 : (y0 > 0.0f) ? 1
                 : (y0 < 0.0f) ? -1
                               : lsy;
        lsy = s1;
        t[1] = (s0 > 0) ? (c->dy + y0 * cs) : (c->dy + c->dh + y0 * cs);
        t[3] = (s1 > 0) ? (c->dy + y1 * cs) : (c->dy + c->dh + y1 * cs);
      } else if (c->cminy < 0.0f && c->cmaxy == 0.0f) {
        t[1] = (y0 == 0.0f) ? ((x0 == 0.0f) ? c->dy : (c->dy + c->dh))
                            : (c->dy + c->dh + y0 * cs);
        t[3] = (y1 == 0.0f) ? ((x1 == 0.0f) ? c->dy : (c->dy + c->dh))
                            : (c->dy + c->dh + y1 * cs);
      } else {
        t[1] = (y0 == 0.0f && x0 != 0.0f) ? (c->dy + c->dh) : (c->dy + y0 * cs);
        t[3] = (y1 == 0.0f && x1 != 0.0f) ? (c->dy + c->dh) : (c->dy + y1 * cs);
      }

      if (t[0] < bx0)
        bx0 = t[0];
      if (t[0] > bx1)
        bx1 = t[0];
      if (t[2] < bx0)
        bx0 = t[2];
      if (t[2] > bx1)
        bx1 = t[2];
      if (t[1] < by0)
        by0 = t[1];
      if (t[1] > by1)
        by1 = t[1];
      if (t[3] < by0)
        by0 = t[3];
      if (t[3] > by1)
        by1 = t[3];
    }
  } else {
    float cdx = c->dx + (c->dw - c->cw * c->sx) * 0.5f;
    float cdy = c->dy + (c->dh - c->ch * c->sy) * 0.5f;

    /* Resources authored around the canvas centre have negative coords. */
    if (c->cminx < 0.0f) {
      ox = c->cw * 0.5f;
    }
    if (c->cminy < 0.0f) {
      oy = c->ch * 0.5f;
    }
    for (i = 0; i < c->nedges; i++) {
      float *e = c->ed + (size_t)i * 4u;
      float *t = tx + (size_t)i * 4u;

      t[0] = cdx + (e[0] * c->osx + ox + c->otx) * c->sx;
      t[1] = cdy + (e[1] * c->osy + oy + c->oty) * c->sy;
      t[2] = cdx + (e[2] * c->osx + ox + c->otx) * c->sx;
      t[3] = cdy + (e[3] * c->osy + oy + c->oty) * c->sy;
      if (t[0] < bx0)
        bx0 = t[0];
      if (t[0] > bx1)
        bx1 = t[0];
      if (t[2] < bx0)
        bx0 = t[2];
      if (t[2] > bx1)
        bx1 = t[2];
      if (t[1] < by0)
        by0 = t[1];
      if (t[1] > by1)
        by1 = t[1];
      if (t[3] < by0)
        by0 = t[3];
      if (t[3] > by1)
        by1 = t[3];
    }
  }
  /* Only drop shapes that are wildly outside their target (mis-decoded);
   * anything merely overflowing is clipped below, like the real engine. */
  if (r8_zico_dump_on()) {
    static uint32_t fe_cnt__;

    if (fe_cnt__ < 800) {
      fe_cnt__++;
      fprintf(stderr,
              "[zico-dump]   fill nedges=%d color=0x%08x ox=%.1f oy=%.1f "
              "otx=%.1f oty=%.1f "
              "cbox=(%.1f..%.1f, %.1f..%.1f) dst=(%.1f,%.1f %.1fx%.1f) "
              "post=(%.1f..%.1f, %.1f..%.1f)%s\n",
              c->nedges, c->color, ox, oy, c->otx, c->oty, c->cminx, c->cmaxx,
              c->cminy, c->cmaxy, c->dx, c->dy, c->dw, c->dh, bx0, bx1, by0,
              by1,
              (bx1 < c->dx - 1.0f || by1 < c->dy - 1.0f ||
               bx0 > c->dx + c->dw + 1.0f || by0 > c->dy + c->dh + 1.0f ||
               (bx1 - bx0) > c->dw * 4.0f || (by1 - by0) > c->dh * 4.0f)
                  ? " [DROPPED]"
                  : "");
    }
  }
  if (bx1 < c->dx - 1.0f || by1 < c->dy - 1.0f || bx0 > c->dx + c->dw + 1.0f ||
      by0 > c->dy + c->dh + 1.0f || (bx1 - bx0) > c->dw * 4.0f ||
      (by1 - by0) > c->dh * 4.0f) {
    return;
  }
  lo = (int)by0;
  hi = (int)by1;
  if (lo < 0) {
    lo = 0;
  }
  if (hi > (int)c->mh - 1) {
    hi = (int)c->mh - 1;
  }
  for (y = lo; y <= hi; y++) {
    float fy = (float)y + 0.5f;
    int nx = 0;

    for (i = 0; i < c->nedges; i++) {
      float *e = tx + (size_t)i * 4u;
      float y0 = e[1], y1 = e[3];

      if ((y0 <= fy && y1 > fy) || (y1 <= fy && y0 > fy)) {
        float t = (fy - y0) / (y1 - y0);

        if (nx < (int)(sizeof(xs) / sizeof(xs[0]))) {
          xs[nx++] = e[0] + t * (e[2] - e[0]);
        }
      }
    }
    if (nx < 2) {
      continue;
    }
    for (i = 1; i < nx; i++) {
      float v = xs[i];
      int k = i - 1;

      while (k >= 0 && xs[k] > v) {
        xs[k + 1] = xs[k];
        k--;
      }
      xs[k + 1] = v;
    }
    for (i = 0; i + 1 < nx; i += 2) {
      int32_t xa = (int32_t)xs[i];
      int32_t xb = (int32_t)xs[i + 1] + 1;
      int32_t rx0 = (int32_t)c->dx;
      int32_t rx1 = (int32_t)(c->dx + c->dw) + 1;

      if (xa < rx0)
        xa = rx0;
      if (xb > rx1)
        xb = rx1;
      if (xb > xa) {
        r8_span_fill(c->bmp, c->str, c->mw, y, xa, xb, c->color);
      }
    }
  }
}

/* Walk the path collecting edges. OpenVG semantics:
 *   even opcode = *_ABS (scalars are absolute), odd = *_REL (scalars are
 *   deltas from the current point). 0x00 CLOSE closes the current contour. */
static void r8_build_path(struct R8PathCtx *c, const uint8_t *ops, int nops,
                          const int16_t *sc, int nsc) {
  int i, k = 0;
  float x = 0, y = 0;   /* current point */
  float sx = 0, sy = 0; /* contour start */
  int have = 0;         /* contour open? */

  for (i = 0; i < nops; i++) {
    uint8_t op = ops[i];
    int rel = op & 1;

    switch (op & 0xFE) {
    case 0x00: /* VG_CLOSE_PATH */
      if (have) {
        r8_add_edge(c, x, y, sx, sy);
        x = sx;
        y = sy;
        have = 0;
      }
      break;
    case 0x02: { /* MOVE_TO */
      float nx, ny;

      if (k + 2 > nsc) {
        return;
      }
      nx = sc[k++] / 4.0f;
      ny = sc[k++] / 4.0f;
      if (rel) {
        nx += x;
        ny += y;
      }
      if (have) {
        r8_add_edge(c, x, y, sx, sy);
      }
      x = sx = nx;
      y = sy = ny;
      have = 1;
      break;
    }
    case 0x04: { /* LINE_TO */
      float nx, ny;

      if (k + 2 > nsc) {
        return;
      }
      nx = sc[k++] / 4.0f;
      ny = sc[k++] / 4.0f;
      if (rel) {
        nx += x;
        ny += y;
      }
      if (have) {
        r8_add_edge(c, x, y, nx, ny);
      }
      x = nx;
      y = ny;
      break;
    }
    case 0x06: { /* HLINE_TO */
      float nx;

      if (k + 1 > nsc) {
        return;
      }
      nx = sc[k++] / 4.0f;
      if (rel) {
        nx += x;
      }
      if (have) {
        r8_add_edge(c, x, y, nx, y);
      }
      x = nx;
      break;
    }
    case 0x08: { /* VLINE_TO */
      float ny;

      if (k + 1 > nsc) {
        return;
      }
      ny = sc[k++] / 4.0f;
      if (rel) {
        ny += y;
      }
      if (have) {
        r8_add_edge(c, x, y, x, ny);
      }
      y = ny;
      break;
    }
    case 0x0A: { /* QUAD_TO */
      float qx, qy, ex, ey, px = x, py = y;
      int s;

      if (k + 4 > nsc) {
        return;
      }
      qx = sc[k++] / 4.0f;
      qy = sc[k++] / 4.0f;
      ex = sc[k++] / 4.0f;
      ey = sc[k++] / 4.0f;
      if (rel) {
        qx += x;
        qy += y;
        ex += x;
        ey += y;
      }
      for (s = 1; s <= 16; s++) {
        float t = s / 16.0f, mt = 1.0f - t;
        float nx = mt * mt * px + 2.0f * mt * t * qx + t * t * ex;
        float ny = mt * mt * py + 2.0f * mt * t * qy + t * t * ey;

        if (have) {
          r8_add_edge(c, x, y, nx, ny);
        }
        x = nx;
        y = ny;
      }
      x = ex;
      y = ey;
      break;
    }
    case 0x0C: { /* CUBIC_TO */
      float c1x, c1y, c2x, c2y, ex, ey, px = x, py = y;
      int s;

      if (k + 6 > nsc) {
        return;
      }
      c1x = sc[k++] / 4.0f;
      c1y = sc[k++] / 4.0f;
      c2x = sc[k++] / 4.0f;
      c2y = sc[k++] / 4.0f;
      ex = sc[k++] / 4.0f;
      ey = sc[k++] / 4.0f;
      if (rel) {
        c1x += x;
        c1y += y;
        c2x += x;
        c2y += y;
        ex += x;
        ey += y;
      }
      for (s = 1; s <= 16; s++) {
        float t = s / 16.0f, mt = 1.0f - t;
        float nx = mt * mt * mt * px + 3 * mt * mt * t * c1x +
                   3 * mt * t * t * c2x + t * t * t * ex;
        float ny = mt * mt * mt * py + 3 * mt * mt * t * c1y +
                   3 * mt * t * t * c2y + t * t * t * ey;

        if (have) {
          r8_add_edge(c, x, y, nx, ny);
        }
        x = nx;
        y = ny;
      }
      x = ex;
      y = ey;
      break;
    }
    default:
      return; /* unknown: stop safely */
    }
  }
  if (have) {
    r8_add_edge(c, x, y, sx, sy);
  }
}

/* Rasterise one 0x000C9999 sprite into the MARV surface.
 *
 * A sprite is a small display list:
 *   0xBBB1 <argb>            -> append to paints[]
 *   0xAAA0 <n> <opcodes>     -> start a path (OpenVG segment codes, 0x02 = MOVE
 *                               with 2 scalars, 0x06 = HLINE with 1, ...)
 *   0xAAA1 <n> <int16...>    -> append to the current path, then close it
 *   0x2222 <tx> <ty> ...     -> per-sprite translation (canvas units <<2)
 *   0xAAAC <paint> <?> <path> ...  -> draw paths[path-1] with paints[paint]
 * So colours and geometry are separate lists and the 0xAAAC records bind them
 * in painting order; drawing each path as it is parsed (the old behaviour)
 * merged every shape and lost the colour association.
 */
#define R8_SPR_MAX_PAINTS 16
#define R8_SPR_MAX_PATHS 24
#define R8_SPR_MAX_OPS 160
#define R8_SPR_MAX_SC 320

struct R8SprPath {
  uint8_t ops[R8_SPR_MAX_OPS];
  int nops;
  int16_t sc[R8_SPR_MAX_SC];
  int nsc;
};

static uint32_t r8_apply_color_xform(uint32_t argb, const int16_t ct[8],
                                     int has_ct, float alpha_mul,
                                     int is_shadow) {
  int32_t a = (int32_t)((argb >> 24) & 0xFFu);
  int32_t r = (int32_t)((argb >> 16) & 0xFFu);
  int32_t g = (int32_t)((argb >> 8) & 0xFFu);
  int32_t b = (int32_t)(argb & 0xFFu);

  if (has_ct) {
    if (!is_shadow) {
      r = r * ct[0] / 100 + ct[4];
      g = g * ct[1] / 100 + ct[5];
      b = b * ct[2] / 100 + ct[6];
    }
    a = a * ct[3] / 100 + ct[7];
  }
  if (alpha_mul < 1.0f) {
    if (alpha_mul < 0.0f) {
      alpha_mul = 0.0f;
    }
    a = (int32_t)((float)a * alpha_mul);
  }
  if (r < 0)
    r = 0;
  else if (r > 255)
    r = 255;
  if (g < 0)
    g = 0;
  else if (g > 255)
    g = 255;
  if (b < 0)
    b = 0;
  else if (b > 255)
    b = 255;
  if (a < 0)
    a = 0;
  else if (a > 255)
    a = 255;
  return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) |
         (uint32_t)b;
}

static void r8_zico_draw_sprite(uint32_t marv, uint32_t res, float dx, float dy,
                                float dw, float dh) {
  static uint8_t blob[0x8000];
  static float edges[R8_MAX_EDGES * 4];
  static uint32_t paints[R8_SPR_MAX_PAINTS];
  static struct R8SprPath paths[R8_SPR_MAX_PATHS];
  uint32_t hdr[16] = {0};
  uint32_t mhdr[12] = {0};
  uint32_t size, cw, ch, off, st_flags = 0;
  uint32_t bmp, mw, mh, str;
  int16_t ct[8] = {0};
  int16_t ct2[8] = {0};
  int has_ct = 0;
  int npaints = 0, npaths = 0;
  int cur = -1;
  uint16_t omode = 0;
  float otx = 0.0f, oty = 0.0f, osx = 1.0f, osy = 1.0f, oalpha = 1.0f;
  bool dump = r8_zico_dump_on();
  static uint32_t spr_dump_cnt__;
  bool do_dump = false;

  if (marv < 0x1000 || res < 0x1000) {
    return;
  }
  cpu_physical_memory_read(res, hdr, sizeof(hdr));
  if (hdr[0] != 0x000C9999u) {
    if (dump && spr_dump_cnt__ < 400) {
      spr_dump_cnt__++;
      fprintf(stderr,
              "[zico-dump] cmd3 non-C9999 res=0x%08x hdr0=0x%08x "
              "dst=(%.1f,%.1f %.1fx%.1f)\n",
              res, hdr[0], dx, dy, dw, dh);
    }
    return;
  }
  /* hdr[1] is the exact byte length of THIS sprite (it ends with the
   * 0xEEEE/0xFFFF terminator). hdr[7] is a much larger block figure and
   * using it made the parser run into the following sprites. */
  size = hdr[1];
  /* Canvas size lives in hdr[9]/hdr[10] as 14.18 fixed point. hdr[4]/hdr[5]
   * hold byte-ish values, not pixels, and using them scaled every sprite
   * wrong (that is why glyphs sat at the wrong size and overlapped). */
  cw = hdr[9] >> 18;
  ch = hdr[10] >> 18;
  if (!cw || cw > 4096u || !ch || ch > 4096u) {
    cw = hdr[4];
    ch = hdr[5];
  }
  if (!cw || !ch || cw > 4096u || ch > 4096u) {
    return;
  }
  if (size < 0x48u || size > sizeof(blob)) {
    return;
  }
  cpu_physical_memory_read(res, blob, size);

  cpu_physical_memory_read(0x9D2B4u + 0x08u, &st_flags, sizeof(st_flags));
  cpu_physical_memory_read(0x9D2B4u + 0x78u, ct, sizeof(ct));
  cpu_physical_memory_read(0x9D2B4u + 0xA0u, ct2, sizeof(ct2));
  if (st_flags & 4u) {
    int i;
    for (i = 0; i < 8; i++) {
      if (ct[i] != 0) {
        has_ct = 1;
        break;
      }
    }
  }

  if (dump && spr_dump_cnt__ < 400) {
    spr_dump_cnt__++;
    do_dump = true;
    fprintf(stderr,
            "[zico-dump] SPRITE #%u res=0x%08x sz=%u dst=(%.1f,%.1f %.1fx%.1f) "
            "cw=%u ch=%u "
            "st=0x%x ct=(%d,%d,%d,%d +%d,%d,%d,%d) ct2=(%d,%d,%d,%d "
            "+%d,%d,%d,%d)\n",
            spr_dump_cnt__, res, size, dx, dy, dw, dh, cw, ch, st_flags, ct[0],
            ct[1], ct[2], ct[3], ct[4], ct[5], ct[6], ct[7], ct2[0], ct2[1],
            ct2[2], ct2[3], ct2[4], ct2[5], ct2[6], ct2[7]);
  }

  cpu_physical_memory_read(marv, mhdr, sizeof(mhdr));
  if (mhdr[0] != 0x5652414Du || mhdr[1] < 0x01000000u) {
    return;
  }
  bmp = mhdr[1];
  mw = mhdr[7];
  mh = mhdr[8];
  if (!mw || !mh || mw > 2048u || mh > 1080u) {
    return;
  }
  str = (mw <= 1024u) ? 4096u : 8192u;

  for (off = 0x48u; off + 4u <= size;) {
    uint32_t tag = blob[off] | (blob[off + 1] << 8);
    uint32_t val = blob[off + 2] | (blob[off + 3] << 8);

    if (tag == 0xBBB0u && val >= 8u && off + val <= size) {
      uint32_t q = off + 6u;
      uint32_t end = off + val;

      while (q + 4u <= end) {
        uint32_t t2 = blob[q] | (blob[q + 1] << 8);
        uint32_t v2 = blob[q + 2] | (blob[q + 3] << 8);

        if (t2 == 0xBBB1u && q + 8u <= end) {
          uint32_t col = blob[q + 4] | (blob[q + 5] << 8) |
                         (blob[q + 6] << 16) | ((uint32_t)blob[q + 7] << 24);
          uint32_t argb = ((col & 0xFFu) << 24) | (col >> 8);
          if (npaints < R8_SPR_MAX_PAINTS) {
            paints[npaints++] = argb;
          }
          if (do_dump) {
            fprintf(
                stderr,
                "[zico-dump]   @0x%03x BBB1[%d] rgba=0x%08x -> argb=0x%08x\n",
                q, npaints - 1, col, argb);
          }
          q += (v2 >= 8u) ? v2 : 8u;
        } else if (t2 == 0xBBB2u && v2 >= 4u && q + v2 <= end) {
          if (npaints < R8_SPR_MAX_PAINTS) {
            paints[npaints++] = 0xFF808080u;
          }
          if (do_dump) {
            fprintf(stderr, "[zico-dump]   @0x%03x BBB2[%d] len=%u\n", q,
                    npaints - 1, v2);
          }
          q += v2;
        } else {
          q += 2u;
        }
      }
      off += val;
      continue;
    }
    if (tag == 0xBBB1u && off + 8u <= size) {
      uint32_t col = blob[off + 4] | (blob[off + 5] << 8) |
                     (blob[off + 6] << 16) | ((uint32_t)blob[off + 7] << 24);
      uint32_t argb = ((col & 0xFFu) << 24) | (col >> 8);
      if (npaints < R8_SPR_MAX_PAINTS) {
        paints[npaints++] = argb;
      }
      off += (val >= 8u) ? val : 8u;
      continue;
    }
    if (tag == 0xAAA0u && off + 6u <= size) {
      uint32_t cnt = blob[off + 4] | (blob[off + 5] << 8);
      uint32_t i;

      if (npaths < R8_SPR_MAX_PATHS && cnt <= R8_SPR_MAX_OPS &&
          off + 6u + cnt <= size) {
        cur = npaths++;
        for (i = 0; i < cnt; i++) {
          paths[cur].ops[i] = blob[off + 6u + i];
        }
        paths[cur].nops = (int)cnt;
        paths[cur].nsc = 0;
      } else {
        cur = -1;
      }
      off += (val >= 6u) ? val : 6u;
      continue;
    }
    if (tag == 0xAAA1u && off + 6u <= size) {
      uint32_t cnt = blob[off + 4] | (blob[off + 5] << 8);
      uint32_t i;

      if (cur >= 0) {
        if (cnt > R8_SPR_MAX_SC) {
          cnt = R8_SPR_MAX_SC;
        }
        for (i = 0; i < cnt && off + 6u + i * 2u + 2u <= size; i++) {
          uint32_t q = off + 6u + i * 2u;

          paths[cur].sc[i] = (int16_t)(blob[q] | (blob[q + 1] << 8));
        }
        paths[cur].nsc = (int)i;
      }
      off += (val >= 6u) ? val : 6u;
      continue;
    }
    if (tag == 0x2222u) {
      uint32_t end =
          (val >= 4u && off + val <= size) ? (off + val) : (off + 12u);

      omode = 0;
      otx = 0.0f;
      oty = 0.0f;
      osx = 1.0f;
      osy = 1.0f;
      oalpha = 1.0f;
      if (off + 12u <= end) {
        uint16_t flags = blob[off + 8] | (blob[off + 9] << 8);
        uint32_t p = off + 12u;

        omode = blob[off + 10] | (blob[off + 11] << 8);

        if ((flags & 0x0004u) && p + 4u <= end) {
          uint32_t bits = blob[p] | (blob[p + 1] << 8) | (blob[p + 2] << 16) |
                          ((uint32_t)blob[p + 3] << 24);
          memcpy(&osx, &bits, 4);
          p += 4u;
        }
        if ((flags & 0x0020u) && p + 4u <= end) {
          uint32_t bits = blob[p] | (blob[p + 1] << 8) | (blob[p + 2] << 16) |
                          ((uint32_t)blob[p + 3] << 24);
          memcpy(&osy, &bits, 4);
          p += 4u;
        }
        if ((flags & 0x0040u) && p + 2u <= end) {
          int16_t tx = (int16_t)(blob[p] | (blob[p + 1] << 8));
          otx = tx / 4.0f;
          p += 2u;
        }
        if ((flags & 0x0080u) && p + 2u <= end) {
          int16_t ty = (int16_t)(blob[p] | (blob[p + 1] << 8));
          oty = ty / 4.0f;
          p += 2u;
        }
        /* Align to 4-byte boundary relative to record start before alpha float
         */
        if (((p - off) & 3u) != 0u) {
          p += 2u;
        }
        if ((flags & 0x0800u) && p + 4u <= end) {
          uint32_t bits = blob[p] | (blob[p + 1] << 8) | (blob[p + 2] << 16) |
                          ((uint32_t)blob[p + 3] << 24);
          memcpy(&oalpha, &bits, 4);
          if (oalpha < 0.0f)
            oalpha = 0.0f;
          if (oalpha > 1.0f)
            oalpha = 1.0f;
        }
        if (do_dump) {
          uint16_t mode = blob[off + 10] | (blob[off + 11] << 8);
          fprintf(stderr,
                  "[zico-dump]   @0x%03x 2222 flags=0x%04x mode=0x%04x "
                  "otx=%.2f oty=%.2f osx=%.3f osy=%.3f oalpha=%.2f\n",
                  off, flags, mode, otx, oty, osx, osy, oalpha);
        }
      }
      off += (val >= 4u) ? val : 4u;
      continue;
    }
    if (tag == 0xEEEEu) {
      omode = 0;
      otx = 0.0f;
      oty = 0.0f;
      osx = 1.0f;
      osy = 1.0f;
      oalpha = 1.0f;
      off += (val >= 4u) ? val : 4u;
      continue;
    }
    if (tag == 0xCC20u || tag == 0xCC21u || tag == 0xCCC0u || tag == 0x2220u ||
        tag == 0xFFFFu) {
      off += (val >= 4u) ? val : 4u;
      continue;
    }
    if (tag == 0xAAACu) {
      uint32_t stroke_id = blob[off + 4] | (blob[off + 5] << 8);
      uint32_t paint_id = blob[off + 6] | (blob[off + 7] << 8);
      uint32_t path_id = blob[off + 8] | (blob[off + 9] << 8);
      uint32_t nine_slice =
          (off + 12u <= size) ? (blob[off + 10] | (blob[off + 11] << 8)) : 0;

      if (off + 12u <= size && paint_id >= 1u &&
          paint_id <= (uint32_t)npaints && path_id >= 1u &&
          path_id <= (uint32_t)npaths) {
        struct R8SprPath *pp = &paths[path_id - 1u];
        static const int8_t need__[16] = {0, 0, 2, 2, 2, 2, 1,  1,
                                          1, 1, 4, 4, 6, 6, -1, -1};
        int want = 0, ok = 1, q2;

        for (q2 = 0; q2 < pp->nops; q2++) {
          int8_t nd;

          if (pp->ops[q2] > 0x0Du) {
            ok = 0;
            break;
          }
          nd = need__[pp->ops[q2] & 0x0F];
          if (nd < 0) {
            ok = 0;
            break;
          }
          want += nd;
        }
        if (do_dump) {
          fprintf(stderr,
                  "[zico-dump]   @0x%03x AAAC stroke=%u paint=%u path=%u 9s=%u "
                  "ok=%d want=%d nsc=%d%s\n",
                  off, stroke_id, paint_id, path_id, nine_slice, ok, want,
                  pp->nsc, (stroke_id != 0u) ? " [SKIP-STROKE]" : "");
        }
        if (stroke_id == 0u && ok && want == pp->nsc) {
          struct R8PathCtx c;

          c.bmp = bmp;
          c.str = str;
          c.mw = mw;
          c.mh = mh;
          c.dx = dx;
          c.dy = dy;
          c.dw = dw;
          c.dh = dh;
          c.cw = (float)cw;
          c.ch = (float)ch;
          c.nine_slice = (int)nine_slice;
          {
            float kx = dw / (float)cw;
            float ky = dh / (float)ch;
            float k = (kx < ky) ? kx : ky;

            c.sx = k;
            c.sy = k;
          }
          c.color = r8_apply_color_xform(paints[paint_id - 1u], ct, has_ct,
                                         oalpha, (omode & 0x0200u) != 0);
          c.ed = edges;
          c.maxe = R8_MAX_EDGES;
          c.nedges = 0;
          c.cminx = 1e9f;
          c.cmaxx = -1e9f;
          c.cminy = 1e9f;
          c.cmaxy = -1e9f;
          c.otx = otx;
          c.oty = oty;
          c.osx = osx;
          c.osy = osy;
          r8_build_path(&c, pp->ops, pp->nops, pp->sc, pp->nsc);
          r8_fill_edges(&c);
        }
      } else if (do_dump) {
        fprintf(stderr,
                "[zico-dump]   @0x%03x AAAC SKIPPED stroke=%u paint=%u/%d "
                "path=%u/%d\n",
                off, stroke_id, paint_id, npaints, path_id, npaths);
      }
      off += (val >= 4u) ? val : 4u;
      continue;
    }
    off += 2u;
  }
}

static const R8AaGlyph *r8_aa_find_glyph(const R8AaFont *f, uint32_t cp) {
  int lo, hi;

  if (cp >= 0x20u && cp <= 0x7Eu && f->nglyphs > (int)(cp - 0x20u) &&
      f->glyphs[cp - 0x20u].cp == cp) {
    return &f->glyphs[cp - 0x20u];
  }
  lo = 0;
  hi = f->nglyphs - 1;
  while (lo <= hi) {
    int mid = (lo + hi) >> 1;
    uint32_t mcp = f->glyphs[mid].cp;

    if (mcp == cp) {
      return &f->glyphs[mid];
    }
    if (mcp < cp) {
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  if (cp != (uint32_t)'?') {
    return r8_aa_find_glyph(f, (uint32_t)'?');
  }
  return &f->glyphs[0];
}

static void r8_zico_draw_text(uint32_t marv, int32_t x, int32_t y, int32_t w,
                              int32_t h, const uint32_t *cps, int ncps,
                              uint32_t argb, uint32_t align_h, int32_t x_pad) {
  static uint8_t alpha_buf[R8_TEXT_MAX_ROWS * R8_TEXT_MAX_PX];
  static uint32_t row[R8_TEXT_MAX_PX];
  uint32_t hdr[9] = {0};
  const R8AaFont *font;
  int32_t total_w = 0, start_x, base_y;
  int32_t cx0, cx1, cy0, cy1, cw, ch_box, pen_x, i, ry;
  uint32_t fg_a = (argb >> 24) & 0xFFu;
  uint32_t fg_r = (argb >> 16) & 0xFFu;
  uint32_t fg_g = (argb >> 8) & 0xFFu;
  uint32_t fg_b = argb & 0xFFu;

  if (marv < 0x1000 || fg_a == 0 || ncps <= 0 || w <= 0 || h <= 0) {
    return;
  }
  cpu_physical_memory_read(marv, hdr, sizeof(hdr));
  if (hdr[0] != 0x5652414Du || hdr[1] < 0x01000000u || hdr[7] == 0 ||
      hdr[7] > 2048u || hdr[8] == 0 || hdr[8] > 1080u) {
    return;
  }
  uint32_t bmp = hdr[1];
  uint32_t mw = hdr[7], mh = hdr[8];
  uint32_t str = (mw <= 1024u) ? 4096u : 8192u;

  font = (h <= 28)   ? r8_aa_fonts[0]
         : (h <= 56) ? r8_aa_fonts[1]
                     : r8_aa_fonts[2];

  for (i = 0; i < ncps; i++) {
    total_w += (int32_t)r8_aa_find_glyph(font, cps[i])->adv;
  }
  if (align_h == 1u) {
    start_x = x + (w - total_w) / 2;
  } else if (align_h == 2u) {
    start_x = x + w - total_w - ((x_pad > 0) ? x_pad : 4);
  } else {
    start_x = x + ((x_pad > 0) ? x_pad : 4);
  }
  base_y = y + (h + font->ascent - font->descent) / 2;

  cx0 = (x > 0) ? x : 0;
  cx1 = (x + w < (int32_t)mw) ? (x + w) : (int32_t)mw;
  cy0 = (y > 0) ? y : 0;
  cy1 = (y + h < (int32_t)mh) ? (y + h) : (int32_t)mh;
  cw = cx1 - cx0;
  ch_box = cy1 - cy0;
  if (cw <= 0 || ch_box <= 0) {
    return;
  }
  if (cw > R8_TEXT_MAX_PX) {
    cw = R8_TEXT_MAX_PX;
  }
  if (ch_box > R8_TEXT_MAX_ROWS) {
    ch_box = R8_TEXT_MAX_ROWS;
  }
  memset(alpha_buf, 0, (size_t)ch_box * (size_t)cw);

  pen_x = start_x;
  for (i = 0; i < ncps; i++) {
    const R8AaGlyph *g = r8_aa_find_glyph(font, cps[i]);
    int32_t gx0 = pen_x + g->dx;
    int32_t gy0 = base_y + g->dy;
    int32_t gy, gx;

    for (gy = 0; gy < (int32_t)g->h; gy++) {
      int32_t sy = gy0 + gy - cy0;
      const uint8_t *src;
      uint8_t *dst;

      if (sy < 0 || sy >= ch_box) {
        continue;
      }
      src = &font->alpha[g->off + (uint32_t)gy * g->w];
      dst = &alpha_buf[(size_t)sy * (size_t)cw];
      for (gx = 0; gx < (int32_t)g->w; gx++) {
        int32_t sx = gx0 + gx - cx0;
        uint8_t a = src[gx];

        if (sx >= 0 && sx < cw && a > dst[sx]) {
          dst[sx] = a;
        }
      }
    }
    pen_x += (int32_t)g->adv;
    if (pen_x >= cx0 + cw) {
      break;
    }
  }

  for (ry = 0; ry < ch_box; ry++) {
    const uint8_t *m = &alpha_buf[(size_t)ry * (size_t)cw];
    int32_t first = -1, last = -1;

    for (i = 0; i < cw; i++) {
      if (m[i]) {
        if (first < 0) {
          first = i;
        }
        last = i + 1;
      }
    }
    if (first < 0) {
      continue;
    }
    cpu_physical_memory_read(bmp + (uint64_t)(cy0 + ry) * str +
                                 (uint64_t)(cx0 + first) * 4u,
                             row, (size_t)(last - first) * 4u);
    for (i = first; i < last; i++) {
      uint32_t ga = m[i];
      uint32_t ea, ia, d, r, g, b, a;

      if (!ga) {
        continue;
      }
      ea = (ga * fg_a + 127u) / 255u;
      if (!ea) {
        continue;
      }
      d = row[i - first];
      if (ea == 255u) {
        row[i - first] = argb;
      } else {
        ia = 255u - ea;
        a = ea + (((d >> 24) & 0xFFu) * ia + 127u) / 255u;
        r = (fg_r * ea + ((d >> 16) & 0xFFu) * ia + 127u) / 255u;
        g = (fg_g * ea + ((d >> 8) & 0xFFu) * ia + 127u) / 255u;
        b = (fg_b * ea + (d & 0xFFu) * ia + 127u) / 255u;
        row[i - first] = (a << 24) | (r << 16) | (g << 8) | b;
      }
    }
    cpu_physical_memory_write(bmp + (uint64_t)(cy0 + ry) * str +
                                  (uint64_t)(cx0 + first) * 4u,
                              row, (size_t)(last - first) * 4u);
  }
}

/* Rough pixel count on a MARV surface (4x4 sampling) used to pick the
 * front buffer among the double-buffered XCM layers. */
static uint32_t r8_marv_pixels(uint32_t marv) {
  static uint32_t row[2048];
  uint32_t hdr[9] = {0};
  uint32_t mw, mh, str, x, y, n = 0;

  if (marv < 0x1000) {
    return 0;
  }
  cpu_physical_memory_read(marv, hdr, sizeof(hdr));
  if (hdr[0] != 0x5652414Du || hdr[1] < 0x01000000u) {
    return 0;
  }
  mw = hdr[7];
  mh = hdr[8];
  if (!mw || !mh || mw > 2048u || mh > 1080u) {
    return 0;
  }
  str = (mw <= 1024u) ? 4096u : 8192u;
  for (y = 0; y < mh; y += 4) {
    cpu_physical_memory_read(hdr[1] + (uint64_t)y * str, row, (size_t)mw * 4u);
    for (x = 0; x < mw; x += 4) {
      if (row[x] & 0x00FFFFFFu) {
        n++;
      }
    }
  }
  return n;
}

static uint32_t r8_best_marv(void) {
  uint32_t cand[3] = {r8_zico_last_marv, 0x26b24100u, 0x27394200u};
  uint32_t best = 0, best_n = 0;
  int i;

  for (i = 0; i < 3; i++) {
    uint32_t n = r8_marv_pixels(cand[i]);

    if (n > best_n) {
      best_n = n;
      best = cand[i];
    }
  }
  return best;
}

static void r8_dump_marv_ppm(uint32_t marv, const char *path) {
  static uint32_t row[2048];
  uint32_t hdr[9] = {0};
  uint32_t mw, mh, str, x, y;
  FILE *f;

  if (marv < 0x1000) {
    return;
  }
  cpu_physical_memory_read(marv, hdr, sizeof(hdr));
  if (hdr[0] != 0x5652414Du || hdr[1] < 0x01000000u) {
    return;
  }
  mw = hdr[7];
  mh = hdr[8];
  if (!mw || !mh || mw > 2048u || mh > 1080u) {
    return;
  }
  str = (mw <= 1024u) ? 4096u : 8192u;
  f = fopen(path, "wb");
  if (!f) {
    return;
  }
  fprintf(f, "P6\n%u %u\n255\n", mw, mh);
  for (y = 0; y < mh; y++) {
    cpu_physical_memory_read(hdr[1] + (uint64_t)y * str, row, (size_t)mw * 4u);
    for (x = 0; x < mw; x++) {
      uint32_t p = row[x];
      uint8_t rgb[3] = {(uint8_t)(p >> 16), (uint8_t)(p >> 8), (uint8_t)p};

      fwrite(rgb, 1, 3, f);
    }
  }
  fclose(f);
  fprintf(stderr, "[r8] SNAP marv=0x%08x %ux%u -> %s\n", marv, mw, mh, path);
}

static uint64_t r8_zico_gpu_read(void *opaque, hwaddr offset, unsigned size) {
  return (offset < sizeof(r8_zico_regs)) ? r8_zico_regs[offset / 4] : 0;
}

/* Verbose 2D-op tracing is opt-in via R8_SEQTRACE so a normal run stays quiet.
 */
static bool r8_zico_trace(void) {
  static int on__ = -1;

  if (on__ < 0) {
    on__ = getenv("R8_SEQTRACE") ? 1 : 0;
  }
  return on__ != 0;
}

static void r8_zico_fill_rect(uint32_t marv, int32_t x0, int32_t y0, int32_t rw,
                              int32_t rh, uint32_t argb) {
  static uint32_t rowbuf[2048];
  uint32_t hdr[9] = {0};
  uint32_t sa = argb >> 24;

  if (marv < 0x1000) {
    return;
  }
  cpu_physical_memory_read(marv, hdr, sizeof(hdr));
  if (hdr[0] != 0x5652414Du || hdr[1] < 0x01000000u || hdr[7] == 0 ||
      hdr[7] > 2048u || hdr[8] == 0 || hdr[8] > 1080u) {
    return;
  }
  uint32_t bmp = hdr[1];
  uint32_t mw = hdr[7], mh = hdr[8];
  uint32_t str = (mw <= 1024u) ? 4096u : 8192u;
  int32_t x1 = x0 + rw, y1 = y0 + rh;
  int32_t w, x, y;

  if (x0 < 0)
    x0 = 0;
  if (y0 < 0)
    y0 = 0;
  if (x1 > (int32_t)mw)
    x1 = (int32_t)mw;
  if (y1 > (int32_t)mh)
    y1 = (int32_t)mh;
  if (x1 <= x0 || y1 <= y0) {
    return;
  }
  w = x1 - x0;

  /* Alpha 0 is treated as a no-op: Canon's clear fill (0x00994499) is
   * issued every repaint, and writing transparent pixels here wipes content
   * that the same repaint already drew. The alpha accumulation it causes is
   * handled in the translucent branch by never raising alpha above the
   * source alpha. */
  if (sa == 0u) {
    return;
  }

  if (sa == 0xFFu) {
    for (x = 0; x < w; x++) {
      rowbuf[x] = argb;
    }
    for (y = y0; y < y1; y++) {
      cpu_physical_memory_write(bmp + (uint64_t)y * str + (uint64_t)x0 * 4u,
                                rowbuf, (size_t)w * 4u);
    }
    return;
  }

  /* Translucent layer: premultiplied source-over against the existing
   * pixels. Canon clears the surface to 0x00994499 (alpha 0) and the RGB of
   * that clear colour must never leak into the result, so the destination is
   * weighted by its own alpha. The result keeps the composited alpha instead
   * of forcing 0xFF, otherwise a 50% overlay (0x80000000) would turn into an
   * opaque black bar and hide the image layer underneath. */
  {
    uint32_t sr = (argb >> 16) & 0xFF, sg = (argb >> 8) & 0xFF,
             sb = argb & 0xFF;
    uint32_t ia = 255u - sa;

    for (y = y0; y < y1; y++) {
      uint64_t off = bmp + (uint64_t)y * str + (uint64_t)x0 * 4u;

      cpu_physical_memory_read(off, rowbuf, (size_t)w * 4u);
      for (x = 0; x < w; x++) {
        uint32_t d = rowbuf[x];
        uint32_t da = d >> 24;

        uint32_t dr = (d >> 16) & 0xFF, dg = (d >> 8) & 0xFF, db = d & 0xFF;
        uint32_t dw = (da * ia + 127u) / 255u;
        uint32_t r = (sr * sa + dr * dw + 127u) / 255u;
        uint32_t g = (sg * sa + dg * dw + 127u) / 255u;
        uint32_t b = (sb * sa + db * dw + 127u) / 255u;
        /* Never accumulate alpha: the same translucent bar is
         * re-issued on every repaint, so sa+dw would ramp
         * 0x80 -> 0xC0 -> ... -> 0xFF and turn into opaque black. */
        uint32_t oa = (sa > da) ? sa : da;
        rowbuf[x] = (oa << 24) | (r << 16) | (g << 8) | b;
      }
      cpu_physical_memory_write(off, rowbuf, (size_t)w * 4u);
    }
  }
}

static void r8_zico_gpu_write(void *opaque, hwaddr offset, uint64_t val,
                              unsigned size) {
  if (offset < sizeof(r8_zico_regs) && offset != 12) {
    r8_zico_regs[offset / 4] = (uint32_t)val;
    return;
  }
  if (offset == 12) {
    uint32_t cmd = (uint32_t)val;
    uint32_t r0 = r8_zico_regs[0], r1 = r8_zico_regs[1], r2 = r8_zico_regs[2];
    bool dump = r8_zico_dump_on();
    static uint32_t dump_ops__;

    r8_zico_ops_cnt++;
    if (dump) {
      dump_ops__++;
    }
    if (cmd == 1) {
      /* JediDrawRect(MARV *r0, Rect *r1, uint32_t argb=r2) */
      int32_t rc[4] = {0};

      if ((r2 >> 24) != 0) {
        r8_zico_last_marv = r0;
      }
      if (r1 >= 0x1000) {
        cpu_physical_memory_read(r1, rc, sizeof(rc));
        r8_zico_fill_rect(r0, rc[0], rc[1], rc[2], rc[3], r2);
        if (dump && dump_ops__ <= 2000) {
          fprintf(stderr,
                  "[zico-dump] op#%u cmd1 DrawRect marv=0x%08x (%d,%d %dx%d) "
                  "argb=0x%08x\n",
                  dump_ops__, r0, rc[0], rc[1], rc[2], rc[3], r2);
        }
        if (r8_zico_trace() && r8_zico_ops_cnt <= 20) {
          fprintf(
              stderr,
              "[zico-gpu] #%u DrawRect marv=0x%08x (%d,%d %dx%d) argb=0x%08x\n",
              r8_zico_ops_cnt, r0, rc[0], rc[1], rc[2], rc[3], r2);
        }
      }
    } else if (cmd == 2) {
      /* JediDrawShape(MARV *r0, uint32_t argb=r1) using float rect @0x9D2B4+5C
       */
      float f[4] = {0};

      if ((r1 >> 24) != 0) {
        r8_zico_last_marv = r0;
      }
      cpu_physical_memory_read(0x9D2B4u + 0x5Cu, f, sizeof(f));
      r8_zico_fill_rect(r0, (int32_t)f[0], (int32_t)f[1], (int32_t)f[2],
                        (int32_t)f[3], r1);
      if (dump && dump_ops__ <= 2000) {
        fprintf(stderr,
                "[zico-dump] op#%u cmd2 DrawShape marv=0x%08x (%.1f,%.1f "
                "%.1fx%.1f) argb=0x%08x\n",
                dump_ops__, r0, f[0], f[1], f[2], f[3], r1);
      }
      if (r8_zico_trace() && r8_zico_ops_cnt <= 20) {
        fprintf(
            stderr,
            "[zico-gpu] #%u DrawShape marv=0x%08x (%d,%d %dx%d) argb=0x%08x\n",
            r8_zico_ops_cnt, r0, (int32_t)f[0], (int32_t)f[1], (int32_t)f[2],
            (int32_t)f[3], r1);
      }
    } else if (cmd == 6) {
      /* DrawStringCore(x=r0, y=r1, box_w=r2, box_h=r4, s0..s7=regs[5..12]) */
      static uint32_t s6_cnt;
      uint32_t s0 = r8_zico_regs[5], s1 = r8_zico_regs[6], s2 = r8_zico_regs[7];
      uint32_t s3 = r8_zico_regs[8], s4 = r8_zico_regs[9],
               s5 = r8_zico_regs[10];
      uint32_t s6 = r8_zico_regs[11], s7 = r8_zico_regs[12];
      uint32_t sp = (s0 >= 0x1000 && s0 < 0xF0000000u)   ? s0
                    : (s1 >= 0x1000 && s1 < 0xF0000000u) ? s1
                    : (s2 >= 0x1000 && s2 < 0xF0000000u) ? s2
                                                         : 0;
      uint32_t cps[96] = {0};
      int ncps = 0;
      char txt[64] = {0};
      uint8_t raw[128] = {0};

      s6_cnt++;
      if (sp) {
        int i = 0, j = 0;

        cpu_physical_memory_read(sp, raw, sizeof(raw));
        if (raw[0] >= 0x20 && raw[0] < 0x7F && raw[1] == 0) {
          /* UTF-16LE */
          for (i = 0; i < 126 && ncps < 95; i += 2) {
            uint16_t ch = raw[i] | ((uint16_t)raw[i + 1] << 8);
            if (ch == 0)
              break;
            cps[ncps++] = ch;
            if (j < 60) {
              txt[j++] = (ch >= 0x20 && ch < 0x7F) ? (char)ch : '?';
            }
          }
        } else {
          while (i < 127 && raw[i] != 0 && ncps < 95) {
            uint8_t b0 = raw[i];
            uint32_t cp;

            if (b0 < 0x80u) {
              cp = b0;
              i += 1;
            } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < 128 &&
                       (raw[i + 1] & 0xC0u) == 0x80u) {
              cp = ((uint32_t)(b0 & 0x1Fu) << 6) | (raw[i + 1] & 0x3Fu);
              i += 2;
            } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < 128 &&
                       (raw[i + 1] & 0xC0u) == 0x80u &&
                       (raw[i + 2] & 0xC0u) == 0x80u) {
              cp = ((uint32_t)(b0 & 0x0Fu) << 12) |
                   ((uint32_t)(raw[i + 1] & 0x3Fu) << 6) | (raw[i + 2] & 0x3Fu);
              i += 3;
            } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < 128 &&
                       (raw[i + 1] & 0xC0u) == 0x80u &&
                       (raw[i + 2] & 0xC0u) == 0x80u &&
                       (raw[i + 3] & 0xC0u) == 0x80u) {
              cp = ((uint32_t)(b0 & 0x07u) << 18) |
                   ((uint32_t)(raw[i + 1] & 0x3Fu) << 12) |
                   ((uint32_t)(raw[i + 2] & 0x3Fu) << 6) | (raw[i + 3] & 0x3Fu);
              i += 4;
            } else {
              cp = (uint32_t)'?';
              i += 1;
            }
            cps[ncps++] = cp;
            if (j < 60) {
              txt[j++] = (cp >= 0x20u && cp < 0x7Fu) ? (char)cp : '.';
            }
          }
        }
      }
      if (dump && dump_ops__ <= 2000) {
        uint8_t attr[8] = {0};
        uint32_t fdesc[4] = {0};

        if (s6 >= 0x1000 && s6 < 0xF0000000u) {
          cpu_physical_memory_read(s6, attr, sizeof(attr));
        }
        if (s7 >= 0x1000 && s7 < 0xF0000000u) {
          cpu_physical_memory_read(s7, fdesc, sizeof(fdesc));
        }
        fprintf(stderr,
                "[zico-dump] op#%u cmd6 TEXT#%u marv=0x%08x (%d,%d %dx%d) "
                "style=%u fg=0x%08x align=%u pad=%d rot=%u "
                "attr=[%02x %02x %02x %02x maxw=%u] "
                "font(id=%u exp=%u pt=%u d=%d) "
                "raw=%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%"
                "02x%02x '%s'\n",
                dump_ops__, s6_cnt, r8_zico_last_marv, (int32_t)r0, (int32_t)r1,
                (int32_t)r2, (int32_t)r8_zico_regs[4], s1, s2, s3, (int32_t)s4,
                s5, attr[0], attr[1], attr[2], attr[3],
                (unsigned)(attr[4] | ((uint16_t)attr[5] << 8)), fdesc[0],
                fdesc[1], fdesc[2] & 0xFFu,
                (int)(int8_t)((fdesc[2] >> 8) & 0xFFu), raw[0], raw[1], raw[2],
                raw[3], raw[4], raw[5], raw[6], raw[7], raw[8], raw[9], raw[10],
                raw[11], raw[12], raw[13], raw[14], raw[15], txt);
      }
      if (ncps > 0) {
        uint32_t cur__ = r8_ldl(0x18AF8);
        uint32_t fg_col = (s2 == 0)
                              ? 0xFFFFFFFFu
                              : ((s2 >> 24) == 0 ? (0xFF000000u | s2) : s2);

        if (r8_zico_last_marv >= 0x1000) {
          r8_zico_draw_text(r8_zico_last_marv, (int32_t)r0, (int32_t)r1,
                            (int32_t)r2, (int32_t)r8_zico_regs[4], cps, ncps,
                            fg_col, s3, (int32_t)s4);
        }
        if (cur__ >= 0x1000 && cur__ != r8_zico_last_marv) {
          r8_zico_draw_text(cur__, (int32_t)r0, (int32_t)r1, (int32_t)r2,
                            (int32_t)r8_zico_regs[4], cps, ncps, fg_col, s3,
                            (int32_t)s4);
        }
      }
      {
        static int pc_at__ = -2;

        if (pc_at__ == -2) {
          const char *e__ = getenv("R8_PCRING_AT");

          pc_at__ = e__ ? atoi(e__) : 0;
        }
        if (pc_at__ > 0 && (int)s6_cnt == pc_at__) {
          r8_pcring_dump(1024);
        }
      }
      if (r8_zico_trace() && s6_cnt <= 25) {
        fprintf(stderr, "[zico-txt] #%u marv=0x%08x (%d,%d %dx%d) -> '%s'\n",
                s6_cnt, r8_zico_last_marv, (int32_t)r0, (int32_t)r1,
                (int32_t)r2, (int32_t)r8_zico_regs[4], txt);
      }
      /* R8_SNAP_AT=<n>: dump the surface right after the nth text blit,
       * which captures whichever menu page the firmware had painted by
       * then (Canon pre-renders several tab pages into the same MARV). */
      {
        static int snap_at__ = -2;

        if (snap_at__ == -2) {
          const char *e__ = getenv("R8_SNAP_AT");

          snap_at__ = e__ ? atoi(e__) : 0;
        }
        if (snap_at__ == -1 || (snap_at__ > 0 && (int)s6_cnt == snap_at__)) {
          char path__[128];

          snprintf(path__, sizeof(path__), "/tmp/r8_snap_%d.ppm", (int)s6_cnt);
          r8_dump_marv_ppm(r8_zico_last_marv, path__);
        }
      }
      /* R8_RAMDUMP_AT=<n>: dump low RAM at the nth DrawStringCore so two
       * menu pages can be diffed to locate the tab/selection state. */
      {
        static int rd_at__ = -2;

        if (rd_at__ == -2) {
          const char *e__ = getenv("R8_RAMDUMP_AT");

          rd_at__ = e__ ? atoi(e__) : 0;
        }
        if (rd_at__ > 0 && (int)s6_cnt == rd_at__) {
          static uint8_t chunk__[0x4000];
          char path__[64];
          uint32_t a__;
          FILE *f__;

          snprintf(path__, sizeof(path__), "/tmp/r8_ram_%d.bin", (int)s6_cnt);
          f__ = fopen(path__, "wb");
          if (f__ != NULL) {
            for (a__ = 0; a__ < 0x00300000u; a__ += sizeof(chunk__)) {
              cpu_physical_memory_read(a__, chunk__, sizeof(chunk__));
              fwrite(chunk__, 1, sizeof(chunk__), f__);
            }
            fclose(f__);
            fprintf(stderr, "[r8] RAMDUMP idx=%d -> %s\n", (int)s6_cnt, path__);
          }
        }
      }
    } else if (cmd == 3 || cmd == 4 || cmd == 5) {
      /* Sprite / image / glyph blits: the payload still needs the Canon
       * vector+RLE decoder, so these are counted but not rasterized. */
      static uint32_t cnt[6];

      cnt[cmd]++;
      if (cmd == 3) {
        float fr[4] = {0};

        cpu_physical_memory_read(0x9D2B4u + 0x5Cu, fr, sizeof(fr));
        if (fr[2] > 0.0f && fr[3] > 0.0f) {
          r8_zico_draw_sprite(r0, r1, fr[0], fr[1], fr[2], fr[3]);
          r8_zico_ops_cnt++;
          r8_zico_last_marv = r0;
        }
      }
      if (dump && dump_ops__ <= 2000 &&
          (cmd == 4 || cmd == 5 || cnt[cmd] <= 400)) {
        float f[4] = {0};
        uint32_t d[8] = {0};

        cpu_physical_memory_read(0x9D2B4u + 0x5Cu, f, sizeof(f));
        if (r1 >= 0x1000 && r1 < 0xF0000000u) {
          cpu_physical_memory_read(r1, d, sizeof(d));
        }
        fprintf(stderr,
                "[zico-dump] op#%u cmd%u#%u dst=0x%08x r1=0x%08x r2=0x%08x "
                "r3=0x%08x "
                "s0=0x%x s1=0x%x s2=0x%x | f=(%.1f,%.1f %.1fx%.1f) | "
                "[r1]=%08x %08x %08x %08x %08x %08x %08x %08x\n",
                dump_ops__, cmd, cnt[cmd], r0, r1, r2, r8_zico_regs[4],
                r8_zico_regs[5], r8_zico_regs[6], r8_zico_regs[7], f[0], f[1],
                f[2], f[3], d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
      }
      if (r8_zico_trace() && cnt[cmd] <= 12) {
        float f[4] = {0};
        uint32_t d[8] = {0};

        cpu_physical_memory_read(0x9D2B4u + 0x5Cu, f, sizeof(f));
        if (r1 >= 0x1000 && r1 < 0xF0000000u) {
          cpu_physical_memory_read(r1, d, sizeof(d));
        }
        fprintf(stderr,
                "[zico-gpu] cmd%u#%u dst=0x%08x r1=0x%08x r2=0x%08x r3=0x%08x "
                "s0=0x%x s1=0x%x s2=0x%x | f=(%d,%d %dx%d) | [r1]=%08x %08x "
                "%08x %08x %08x %08x\n",
                cmd, cnt[cmd], r0, r1, r2, r8_zico_regs[4], r8_zico_regs[5],
                r8_zico_regs[6], r8_zico_regs[7], (int32_t)f[0], (int32_t)f[1],
                (int32_t)f[2], (int32_t)f[3], d[0], d[1], d[2], d[3], d[4],
                d[5]);
      }
    }
  }
}

static const MemoryRegionOps r8_zico_gpu_ops = {
    .read = r8_zico_gpu_read,
    .write = r8_zico_gpu_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void r8_gfx_invalidate(void *opaque) {}

static void r8_gfx_tick(void *opaque) {

  R8GfxState *s = opaque;
  static int n;

  if (n < 5) {
    n++;
    fprintf(stderr, "[r8] gfx_tick #%d tai %" PRId64 " ms\n", n,
            qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL));
  }
  r8_gfx_refresh(opaque);
  /* BUG cu: khong re-arm -> refresh chi chay 1 lan luc ~33ms, truoc khi
   * descriptor MARV ton tai, va khong bao gio chay lai. */
  if (s->timer) {
    timer_mod(s->timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + R8_FB_REFRESH_MS);
  }
}

/* ------------------------------------------------------------------
 * Computer-keyboard control (R8_KB=1).
 *
 * The legacy QEMU kbd hook delivers PC scancodes. While a Canon menu is
 * open we map the number row 1..0 onto the ten menu tabs and push the
 * request through the same runtime tab-update path that R8_TABID uses:
 * the guest stub reads the index from 0xE0045800, and the pending
 * sentinel 0xFFFF makes the receive stub call 0xE0B76FDC, which rebuilds
 * that tab's page.
 * ------------------------------------------------------------------ */
/* GuiMainTask parks inside msg_queue_receive, so a one-shot wake written
 * while it is blocked is never observed. Keep a heartbeat so every main-loop
 * iteration picks up whatever the keyboard queued. */
static void r8_kbd_event(void *opaque, int keycode) {
  /* PC scancode set 1: 0x02..0x0A = keys 1..9, 0x0B = key 0 */
  static const int8_t numrow[16] = {-1, -1, 0, 1, 2,  3,  4,  5,
                                    6,  7,  8, 9, -1, -1, -1, -1};
  int tab = -1;

  (void)opaque;
  /* F12: chụp ảnh màn hình ra /tmp/r8_shot_<n>.ppm */
  if ((keycode & 0xFF) == 0x58 && !(keycode & 0x80)) {
    static int shot__;

    shot__++;
    r8_kb_dump((uint32_t)(0x100 | (shot__ & 0xFF)));
    return;
  }
  /* Arrow + Delete keys arrive as an 0xE0 prefix followed by the real code. */
  {
    static int e0__;
    bool ml_xcm__ = getenv("R8_ML_XCM") != NULL;

    if (keycode == 0xE0) {
      e0__ = 1;
      return;
    }
    if (e0__) {
      uint32_t cmd = 0;
      int have = 1;

      e0__ = 0;
      if (keycode & 0x80) {
        int sc_rel__ = keycode & 0x7F;

        if (ml_xcm__ && (sc_rel__ == 0x48 || sc_rel__ == 0x50 ||
                         sc_rel__ == 0x4B || sc_rel__ == 0x4D)) {
          r8_kb_push(0x76u); /* BGMT_UNPRESS_UDLR */
          fprintf(stderr,
                  "[r8] KB: arrow release -> BGMT_UNPRESS_UDLR (0x76)\n");
        }
        return;
      }
      if (ml_xcm__) {
        switch (keycode & 0x7F) {
        case 0x48:
          cmd = 0x40u;
          break; /* Up     -> BGMT_PRESS_UP    */
        case 0x50:
          cmd = 0x42u;
          break; /* Down   -> BGMT_PRESS_DOWN  */
        case 0x4B:
          cmd = 0x3Eu;
          break; /* Left   -> BGMT_PRESS_LEFT  */
        case 0x4D:
          cmd = 0x3Cu;
          break; /* Right  -> BGMT_PRESS_RIGHT */
        case 0x53:
          cmd = 0x14u;
          break; /* Delete -> BGMT_TRASH       */
        default:
          have = 0;
          break;
        }
      } else {
        switch (keycode & 0x7F) {
        case 0x48:
          cmd = 0x02u;
          break; /* Up    -> cursor up   */
        case 0x50:
          cmd = 0x01u;
          break; /* Down  -> cursor down */
        case 0x4B:
          cmd = 0x05u;
          break; /* Left  -> value -1    */
        case 0x4D:
          cmd = 0x04u;
          break; /* Right -> value +1    */
        default:
          have = 0;
          break;
        }
      }
      if (have) {
        r8_kb_push((uint8_t)cmd);
        fprintf(stderr, "[r8] KB: arrow -> %s 0x%02x\n",
                ml_xcm__ ? "BGMT" : "gui cmd", cmd);
        return;
      }
    }
  }
  if (keycode & 0x80) { /* key release: ignore */
    return;
  }
  /* Under R8_ML_XCM, route Canon R8 BGMT button codes through 0xDFFC4E14,
   * and allow O (0x18) to cycle Canon LV_OVERLAYS_MODE (0x1EAA0) 0..3. */
  if (getenv("R8_ML_XCM") && keycode == 0x18) {
    uint32_t cur_ov__ = r8_ldl(0x0001EAA0u);
    uint32_t next_ov__ = (cur_ov__ + 1u) & 3u;

    cpu_physical_memory_write(0x0001EAA0u, &next_ov__, 4);
    fprintf(stderr, "[r8] ML_KB: OV_MODE (0x1eaa0) -> %u\n",
            (unsigned)next_ov__);
    return;
  }
  if (getenv("R8_ML_XCM") && keycode != 0x32 && keycode != 0x10 &&
      keycode != 0x26) {
    static const struct {
      int sc;
      uint8_t btn;
      const char *name;
    } mlmap__[] = {
        {0x14, 0x14u, "TRASH"},       /* T */
        {0x0E, 0x14u, "TRASH"},       /* Backspace */
        {0x1A, 0x08u, "WHEEL_LEFT"},  /* [ */
        {0x1B, 0x09u, "WHEEL_RIGHT"}, /* ] */
        {0x1C, 0x0Au, "PRESS_SET"},   /* Enter */
        {0x01, 0x0Cu, "MENU"},        /* Esc */
        {0x17, 0x0Eu, "INFO"},        /* I */
        {0x19, 0x12u, "PLAY"},        /* P */
        {0x13, 0x2Du, "REC"},             /* R */
        {0x23, 0x9Fu, "PRESS_HALFSHUTTER"}, /* H */
        {0x0C, 0x00u, "WHEEL_DOWN"},      /* - */
        {0x0D, 0x01u, "WHEEL_UP"},        /* = */
        {0x2C, 0x1Cu, "PRESS_ZOOM_IN"},   /* Z */
    };
    unsigned i;

    for (i = 0; i < ARRAY_SIZE(mlmap__); i++) {
      if (mlmap__[i].sc == keycode) {
        r8_kb_push(mlmap__[i].btn);
        fprintf(stderr, "[r8] ML_KB: %s (0x%02x)\n", mlmap__[i].name,
                mlmap__[i].btn);
        return;
      }
    }
  }
  /* M = Menu, Q = Quick Control: chuyển app qua stub ở GUI main loop */
  if (keycode == 0x17) { /* I: INFO xoay vòng */
    static const uint8_t info__[3] = {0x3Du, 0x7Eu, 0x3Eu};
    static int ii__;

    r8_kb_push(info__[ii__]);
    fprintf(stderr, "[r8] KB: INFO mode %d -> cmd 0x%02x\n", ii__,
            info__[ii__]);
    ii__ = (ii__ + 1) % 3;
    return;
  }
  if (keycode == 0x32 || keycode == 0x10 || keycode == 0x26) {
    uint32_t req = (keycode == 0x32) ? 1u : (keycode == 0x10) ? 2u : 3u;
    uint32_t wake = 1u;
    uint32_t base = getenv("R8_ML_XCM") ? 0xDFFC4E00u : 0xE0045700u;

    cpu_physical_memory_write(base + 0x10u, &req, 4);
    cpu_physical_memory_write(base, &wake, 4);
    fprintf(stderr, "[r8] KB: app switch -> %s\n",
            req == 1u ? "Menu" : (req == 2u ? "QuickControl" : "LiveView"));
    return;
  }
  if (keycode >= 0x02 && keycode <= 0x0B) {
    tab = numrow[keycode & 0x0F];
  }
  /* Canon GUI commands, verified empirically by injecting them through
   * PostEventToGuiMainTask and comparing rendered frames:
   *   0x08 previous tab      0x0E next tab
   *   0x0A SET / confirm     0x0C BACK / cancel
   *   0x3C next sub-tab      0x3E open detail panel
   * The same receive stub that handles the tab index also posts a GUI
   * command when the pending sentinel is not 0xFFFF. */
  {
    static const struct {
      int sc;
      uint32_t cmd;
    } map__[] = {
        {0x1A, 0x08u}, /* [  -> previous tab   */
        {0x1B, 0x09u}, /* ]  -> next tab       */
        {0x1C, 0x0Au}, /* Enter -> SET         */
        {0x01, 0x0Cu}, /* Esc -> BACK          */
        {0x33, 0x3Cu}, /* ,  -> next sub-tab   */
        {0x34, 0x3Eu}, /* .  -> detail panel   */
        {0x18, 0x3Eu}, /* O  -> INFO: HUD đầy đủ    */
    };
    unsigned i;

    for (i = 0; i < ARRAY_SIZE(map__); i++) {
      if (map__[i].sc == keycode) {
        r8_kb_push((uint8_t)map__[i].cmd);
        fprintf(stderr, "[r8] KB: request gui cmd 0x%02x\n", map__[i].cmd);
        return;
      }
    }
  }
  if (tab < 0) {
    return;
  }
  /* Only record the request here. The actual guest poke is done from the
   * 30 Hz gfx tick, which is the context the proven R8_POKE driver uses. */
  r8_kb_want_tab = tab;
  fprintf(stderr, "[r8] KB: request menu tab %d\n", tab);
}

static const GraphicHwOps r8_gfx_ops = {
    .invalidate = r8_gfx_invalidate,
    .gfx_update = r8_gfx_refresh,
};

/*
 * =========================================================================
 * Machine
 * =========================================================================
 */
static void r8_machine_init(MachineState *machine) {
  R8MachineState *s = CANON_R8(machine);
  MemoryRegion *sysmem = get_system_memory();
  Object *cpuobj;
  CPUState *cpu0;
  CPUState *cpu1;
  Chardev *chr;
  DeviceState *uart;

  fprintf(stderr,
          "\n[r8] === Canon EOS R8 (DIGIC X, dual Cortex-A9) ===\n"
          "[r8] RAM  1 GB @ 0x%08x + 2 GB @ 0x%08x\n"
          "[r8] GIC  custom shim @ 0x%08x (DIGIC X layout)\n"
          "[r8] flash 96 MB @ 0x%08x\n"
          "[r8] entry 0x%08x\n",
          (unsigned)R8_RAM_BASE, (unsigned)R8_UCRAM_BASE, (unsigned)R8_GIC_BASE,
          (unsigned)R8_FLASH_BASE, (unsigned)r8_entry);

  /*
   * CPUs: dual Cortex-A9.  Core 2 starts powered-off; the firmware
   * releases it by firing GIC SGI 12 (caught by the GIC shim).
   */
  cpuobj = object_new(ARM_CPU_TYPE_NAME("cortex-a9"));
  object_property_set_bool(cpuobj, "has_el3", false, &error_fatal);
  if (object_property_find(cpuobj, "has_el2")) {
    object_property_set_bool(cpuobj, "has_el2", false, &error_fatal);
  }
  qdev_realize(DEVICE(cpuobj), NULL, &error_fatal);

  cpuobj = object_new(ARM_CPU_TYPE_NAME("cortex-a9"));
  object_property_set_bool(cpuobj, "has_el3", false, &error_fatal);
  if (object_property_find(cpuobj, "has_el2")) {
    object_property_set_bool(cpuobj, "has_el2", false, &error_fatal);
  }
  object_property_set_bool(cpuobj, "start-powered-off", true, &error_fatal);
  qdev_realize(DEVICE(cpuobj), NULL, &error_fatal);

  cpu0 = qemu_get_cpu(0);
  cpu1 = qemu_get_cpu(1);

  /*
   * DIGIC X GIC shim (custom, non-standard layout).
   */
  s->gic.cpu[0] = cpu0;
  s->gic.cpu[1] = cpu1;
  s->gic.nirq[0] = qdev_get_gpio_in(DEVICE(cpu0), ARM_CPU_IRQ);
  s->gic.nirq[1] = qdev_get_gpio_in(DEVICE(cpu1), ARM_CPU_IRQ);
  s->gic.pmr[0] = s->gic.pmr[1] = 0xFF;
  r8_gic_global = &s->gic;
  if (getenv("R8_FORCE_CTR")) {
    /* Thi nghiem: bat CPU interface tu dau, de xem viec BAT GIC co phai
     * nguyen nhan panic khi ROM da vá (skip GIC-init). */
    s->gic.ctr[0] = s->gic.ctr[1] = 1;
    fprintf(stderr, "[r8] R8_FORCE_CTR -> CTR=1 tu dau\n");
  }
  memory_region_init_io(&s->gic.mr, NULL, &r8_gic_ops, &s->gic, "r8.gic",
                        R8_GIC_SIZE);

  /* R8 debug UART @ 0xC0800000 (xem dinh nghia o tren) */
  memory_region_init_io(&r8_dbguart_mr, NULL, &r8_dbguart_ops, NULL, "r8.uart",
                        0x1000);
  memory_region_add_subregion(sysmem, R8_DBGUART_BASE, &r8_dbguart_mr);
  fprintf(stderr, "[r8] debug uart @ 0x%08x (data +0x00, status +0x14)\n",
          (unsigned)R8_DBGUART_BASE);
  r8_pc_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, r8_pc_tick, s);
  timer_mod(r8_pc_timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 2000);

  /* Timer IRQ that (R8_TICK_IRQ=n) de bom interrupt dinh ky vao GIC */
  {
    const char *e = getenv("R8_TICK_IRQ");
    if (e) {
      r8_tick_irq = atoi(e);
      r8_tick_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, r8_tick, s);
      timer_mod(r8_tick_timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 1);
      fprintf(stderr, "[r8] tick IRQ %d moi 1ms\n", r8_tick_irq);
    }
  }

  /* R8 INTC phu @ 0xD2310000 (vung 64 KB, xem dinh nghia o tren) */
  memory_region_init_io(&r8_intc_mr, NULL, &r8_intc_ops, NULL, "r8.intc",
                        0x10000);
  memory_region_init_io(&r8_memif_mr, NULL, &r8_memif_ops, NULL, "r8.memif",
                        0x30);
  memory_region_add_subregion_overlap(sysmem, 0xD2044080, &r8_memif_mr, 3);
  if (getenv("R8_RAW_LV")) {
    memory_region_init_io(&r8_rawlvedmac_mr, NULL, &r8_rawlvedmac_ops, NULL,
                          "r8.rawlvedmac", 0x20000);
    memory_region_add_subregion_overlap(sysmem, 0xD2430000, &r8_rawlvedmac_mr,
                                        2);
    fprintf(stderr, "[r8] RAW_LV: EDMAC ch8 model @0xD2430200 (xb=%u yb=%u)\n",
            r8_rawlvedmac_xb, r8_rawlvedmac_yb);
    r8_raw_lv_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, r8_raw_lv_tick, NULL);
    timer_mod(r8_raw_lv_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 20);
  }
  if (getenv("R8_XIMR_PROBE")) {
    memory_region_init_io(&r8_ximr_mr, NULL, &r8_ximr_ops, NULL, "r8.ximr",
                          0x1000);
    memory_region_add_subregion(sysmem, 0xD0060000, &r8_ximr_mr);
    fprintf(stderr, "[r8] XIMR probe @0xD0060000\n");
  }
  if (getenv("R8_SRAM_PROBE")) {
    memory_region_init_io(&r8_sramp_mr, NULL, &r8_sramp_ops, NULL,
                          "r8.sramprobe", 0x200000);
    memory_region_add_subregion(sysmem, 0xBFE00000, &r8_sramp_mr);
    fprintf(stderr, "[r8] SRAM probe @0xBFE00000\n");
  } else {
    /* 0xBF100000..0xBFFFFFFF la phan cuoi DRAM uncached (CpuToIbusAddr
     * kiem tra < 0xC0000000), truoc day bi r8.mmio (0xBF000000..) che mat
     * khien heap walker @0xE01AC3A4 doc 0 tai 0xBFF020B0 va treo vo han. */
    static MemoryRegion r8_dram_hi;
    static MemoryRegion r8_clk_d2d4, r8_clk_21b, r8_clk_21f;

    memory_region_init_ram(&r8_dram_hi, NULL, "r8.dram_hi", 0x00F00000,
                           &error_fatal);
    memory_region_add_subregion_overlap(sysmem, 0xBF100000, &r8_dram_hi, 2);
    /* Clkgen/PLL RW register banks (0xD2D40000, 0xD221B000, 0xD221F000):
     * firmware ghi bit bat clock/PLL roi doc lai trong SyncSysBaseSync60/59. */
    memory_region_init_ram(&r8_clk_d2d4, NULL, "r8.clk_d2d4", 0x10000,
                           &error_fatal);
    memory_region_add_subregion_overlap(sysmem, 0xD2D40000, &r8_clk_d2d4, 2);
    memory_region_init_ram(&r8_clk_21b, NULL, "r8.clk_21b", 0x1000,
                           &error_fatal);
    memory_region_add_subregion_overlap(sysmem, 0xD221B000, &r8_clk_21b, 2);
    memory_region_init_ram(&r8_clk_21f, NULL, "r8.clk_21f", 0x1000,
                           &error_fatal);
    memory_region_add_subregion_overlap(sysmem, 0xD221F000, &r8_clk_21f, 2);
    {
      uint32_t *p__ = memory_region_get_ram_ptr(&r8_clk_21b);

      p__[0xE0 / 4] = 0xFFFFFFFFu; /* clock/PLL ready bits (0xE028D680) */
    }
    {
      static MemoryRegion r8_zico_gpu_mr;

      memory_region_init_io(&r8_zico_gpu_mr, NULL, &r8_zico_gpu_ops, NULL,
                            "r8.zico_gpu", 0x100);
      memory_region_add_subregion_overlap(sysmem, 0xD006F000, &r8_zico_gpu_mr,
                                          4);
    }
  }
  if (getenv("R8_PROBE2241")) {
    memory_region_init_io(&r8_p2241_r, NULL, &r8_p2241_ops, NULL, "r8.p2241",
                          0x800);
    memory_region_add_subregion_overlap(sysmem, 0xD2241000, &r8_p2241_r, 3);
    fprintf(stderr, "[r8] PROBE 0xD2241000 bat\n");
  }
  if (getenv("R8_HWTIMER")) {
    memory_region_init_io(&r8_hwt_mr, NULL, &r8_hwt_ops, NULL, "r8.hwtimer",
                          0x1000);
    memory_region_add_subregion_overlap(sysmem, 0xD2300000, &r8_hwt_mr, 2);
    fprintf(stderr, "[r8] HWTIMER @0xD2300000 bat\n");
  }
  memory_region_add_subregion(sysmem, R8_INTC_BASE, &r8_intc_mr);
  fprintf(stderr, "[r8] intc @ 0x%08x (msg +0xA010, ctrl +0xA200)\n",
          (unsigned)R8_INTC_BASE);
  /*
   * Firmware cung doc INTC tai 0xD231A000 (thay trong TRACE: RD 0xd231a000
   * tra 0 -> IRQ handler khong tim duoc nguon -> safe loop). Map them alias.
   */
  {
    static MemoryRegion r8_intc_mr_alias;

    memory_region_init_io(&r8_intc_mr_alias, NULL, &r8_intc_ops, NULL,
                          "r8.intc.alias", 0x10000);
    memory_region_add_subregion(sysmem, 0xD231A000, &r8_intc_mr_alias);
    fprintf(stderr, "[r8] intc alias @ 0xD231A000\n");
  }

  /* Bat Marius tick (mac dinh SPI 32, doi bang R8_INTC_TICK=<irq>) */
  {
    const char *e = getenv("R8_INTC_TICK");
    if (e) {
      r8_intc_tick_irq = atoi(e);
    }
    if (r8_intc_tick_irq >= 0) {
      r8_intc_gic = &s->gic;
      {
        const char *d = getenv("R8_INTC_TICK_DELAY");
        const char *m = getenv("R8_INTC_TICK_MS");
        int delay = d ? atoi(d) : 500;

        if (m) {
          r8_intc_tick_ms = atoi(m);
          if (r8_intc_tick_ms < 1) {
            r8_intc_tick_ms = 1;
          }
        }

        r8_intc_tick_start = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + delay;
      }
      r8_intc_tick_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, r8_intc_tick, NULL);
      timer_mod(r8_intc_tick_timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 1);
      fprintf(stderr, "[r8] Marius tick -> GIC SPI %d moi 1ms\n",
              r8_intc_tick_irq);
    }
  }

  /* R8 timer block @ 0xC0210000 (16 kenh, stride 0x100) */
  memory_region_init_io(&r8_timer2_mr, NULL, &r8_timer2_ops, NULL, "r8.timer2",
                        R8_TIMER2_CHANS * R8_TIMER2_STRIDE);
  /* MAPFIX: add_subregion cua timer2 duoc doi xuong SAU mmio stub
   * (xem cuoi ham) de khong bi stub 512MB che mat. */
  fprintf(stderr, "[r8] timer @ 0x%08x (%d kenh)\n", (unsigned)R8_TIMER_BASE,
          R8_TIMER2_CHANS);
  if (getenv("R8_T2_IRQ")) {
    r8_t2_irq_base = atoi(getenv("R8_T2_IRQ"));
    fprintf(stderr, "[r8] timer2 IRQ base = %d\n", r8_t2_irq_base);
  }

  /* R8 MPU mailbox @ 0xDEF00000 (thay 5 poke cua harness) */
  memory_region_init_io(&r8_mpu_mr, NULL, &r8_mpu_ops, NULL, "r8.mpu", 0x100);
  /* R8_MPUSHADOW: stub 512 MB (0xBF000000..0xDEFFFFFF) duoc add SAU va che
   * mat MPU mailbox o 0xDEF00000 (cung priority -> ban add sau thang).
   * Log -d unimp cho thay truy cap 0xDEF0003C bi tra vao "r8.mmio".
   * Dat priority 1 de mailbox thang stub. */
  memory_region_add_subregion_overlap(sysmem, R8_MPU_BASE, &r8_mpu_mr, 1);
  fprintf(stderr, "[r8] mpu mailbox @ 0x%08x (bit4 dao moi lan doc)\n",
          (unsigned)R8_MPU_BASE);
  /* mapped after the MMIO stub (below) so it wins disambiguation */
  fprintf(stderr,
          "[r8] GIC shim @ 0x%08x (IAR@+0x10C EOIR@+0x110 "
          "SGIR@+0x1F00)\n",
          (unsigned)R8_GIC_BASE);

  /* PL011 UART @ 0xBF002000 (primary debug console, best-guess base). */
  uart = qdev_new(TYPE_PL011);
  chr = serial_hd(0);
  if (!chr) {
    chr = qemu_chr_new("r8-uart0", "pty", NULL);
  }
  if (chr) {
    qdev_prop_set_chr(uart, "chardev", chr);
  }
  sysbus_realize_and_unref(SYS_BUS_DEVICE(uart), &error_fatal);
  s->uart = uart;
  /* mapped after the MMIO stub (below) so it wins disambiguation */
  fprintf(stderr, "[r8] UART @ 0x%08x\n", (unsigned)R8_UART_BASE);

  /*
   * DRAM: 1 GB first window + 2 GB second window.
   */
  memory_region_add_subregion(sysmem, R8_RAM_BASE, machine->ram);

  /*
   * R8_RAM_ALIAS: theo DIGIC X IBus & Memory Guide (R8 1.4.0):
   *   0x00000000-0x3FFFFFFF = RAM cached
   *   0x40000000-0x7FFFFFFF = CUNG RAM do, alias UNCACHED
   *   0x80000000-0xBFFFFFFF = them RAM (nua sau moi channel), uncached
   * Truoc day ta map 0x40000000 la 2GB RAM RIENG -> sai (firmware ghi qua
   * dia chi uncached roi doc qua cached se thay du lieu khac nhau).
   */
  memory_region_init_alias(&r8_ram_alias, NULL, "r8.ram_uncached", machine->ram,
                           0, R8_RAM_SIZE);
  memory_region_add_subregion(sysmem, 0x40000000, &r8_ram_alias);

  memory_region_init_ram(&s->ucr, NULL, "r8.ucram", (uint64_t)1 * GiB,
                         &error_fatal);
  memory_region_add_subregion(sysmem, 0x80000000, &s->ucr);

  /*
   * Internal flash: gang100 (64 MB) + gang200 (32 MB).
   */
  memory_region_init_ram(&s->flash0, NULL, "r8.flash0", R8_GANG100_SIZE,
                         &error_fatal);
  memory_region_add_subregion(sysmem, R8_FLASH_BASE, &s->flash0);

  memory_region_init_ram(&s->flash1, NULL, "r8.flash1", R8_GANG200_SIZE,
                         &error_fatal);
  memory_region_add_subregion(sysmem, R8_GANG200_BASE, &s->flash1);

  /* R8_ALIAS_FFFE: ML quet code tai 0xFFFE0000 (literal cua ham 0x835150).
   * Map alias cua ROM0 vao day de ML doc duoc. */
  if (getenv("R8_ALIAS_FFFE")) {
    static MemoryRegion ff__;

    /* 128 KB CUOI cua ROM0 (vung ML quet la 0xFFFE0000..0xFFFFFFF0) */
    memory_region_init_alias(&ff__, NULL, "r8.alias_fffe", &s->flash0,
                             64 * MiB - 128 * KiB, 128 * KiB);
    memory_region_add_subregion_overlap(sysmem, 0xFFFE0000, &ff__, 2);
    fprintf(stderr, "[r8] ALIAS 0xFFFE0000 -> ROM0\n");
  }

  /* R8_ML_LATE duoc patch o "R8_LATE_EARLY_END" ben duoi, SAU khi ROM nap
   * xong: ban patch truoc day o day bi load_image_targphys ghi de. */
  if (!qtest_enabled()) {
    char *fn = qemu_find_file(QEMU_FILE_TYPE_BIOS, "gang100.bin");
    if (fn) {
      int64_t sz = load_image_targphys(fn, R8_FLASH_BASE, R8_GANG100_SIZE);
      if (sz < 0) {
        fprintf(stderr, "[r8] ERROR: failed to load gang100.bin\n");
      } else {
        fprintf(stderr, "[r8] gang100: %ld bytes @ 0x%08x\n", (long)sz,
                (unsigned)R8_FLASH_BASE);
      }
      g_free(fn);
    } else {
      fprintf(stderr, "[r8] WARNING: gang100.bin not found\n");
    }

    fn = qemu_find_file(QEMU_FILE_TYPE_BIOS, "gang200.bin");
    if (fn) {
      int64_t sz = load_image_targphys(fn, R8_GANG200_BASE, R8_GANG200_SIZE);
      if (sz < 0) {
        fprintf(stderr, "[r8] ERROR: failed to load gang200.bin\n");
      } else {
        fprintf(stderr, "[r8] gang200: %ld bytes @ 0x%08x\n", (long)sz,
                (unsigned)R8_GANG200_BASE);
      }
      g_free(fn);
    } else {
      fprintf(stderr, "[r8] WARNING: gang200.bin not found\n");
    }
  }

  /*
   * 512 MB MMIO window: logging stub for everything not modelled yet.
   * Lower priority than the real devices (GIC/UART/LED/power) so they win.
   */
  {
    R8StubInfo *info = g_new0(R8StubInfo, 1);
    info->name = "mmio";
    info->base = R8_MMIO_BASE;
    memory_region_init_io(&s->mmio, NULL, &r8_stub_ops, info, "r8.mmio",
                          R8_MMIO_SIZE);
  }
  memory_region_add_subregion(sysmem, R8_MMIO_BASE, &s->mmio);

  /* MAPFIX: timer block phai duoc add SAU stub de co uu tien cao hon. */
  memory_region_add_subregion(sysmem, R8_TIMER_BASE, &r8_timer2_mr);
  fprintf(stderr, "[r8] MAPFIX: timer2 re-added sau mmio stub\n");
  qemu_register_reset(r8_reset_patch, NULL);

  /* command mailbox @ 0xC1200000 (uu tien cao hon stub) */
  memory_region_init_io(&r8_c120_mr, NULL, &r8_c120_ops, NULL, "r8.c120",
                        R8_C120_SIZE);
  memory_region_add_subregion_overlap(sysmem, R8_C120_BASE, &r8_c120_mr, 2);
  fprintf(stderr, "[r8] c120 mailbox @ 0x%08x (cmd/arg/kick)\n",
          (unsigned)R8_C120_BASE);

  if (getenv("R8_SD_DIR")) {
    memory_region_init_io(&r8_sd_mr, NULL, &r8_sd_ops, NULL, "r8.sd",
                          R8_SD_SIZE);
    memory_region_add_subregion_overlap(sysmem, R8_SD_BASE, &r8_sd_mr, 2);
    fprintf(stderr, "[r8] SD FIO peripheral @ 0x%08x (%s)\n",
            (unsigned)R8_SD_BASE, getenv("R8_SD_DIR"));
  }

  /* CALLWS (sau ROM load!): ep goi display init 0xE02599A4 tu 0xE0100562 */
  if (getenv("R8_CALLWS")) {
    uint16_t bl__[2] = {0xF159u, 0xFA1Fu};
    uint16_t rb__[2] = {0, 0};

    cpu_physical_memory_write(0xE0100562, bl__, 4);
    cpu_physical_memory_read(0xE0100562, rb__, 4);
    fprintf(
        stderr,
        "[r8] CALLWS(sau ROM): ghi 0x%04X 0x%04X -> doc 0x%04X 0x%04X (%s)\n",
        bl__[0], bl__[1], rb__[0], rb__[1],
        (rb__[0] == bl__[0] && rb__[1] == bl__[1]) ? "OK" : "FAIL");
  }

  /* R8_STUB_FONTS: _load_fonts (ML core 0x1A16E4) -> bx lr
   * Skipped when R8_SD_DIR or R8_ML_XCM is set (never patch ML RAM!). */
  if (getenv("R8_STUB_FONTS") && !getenv("R8_SD_DIR") && !getenv("R8_ML_XCM")) {
    uint16_t bxlr__ = 0x4770;

    cpu_physical_memory_write(0x1A16E4, &bxlr__, 2);
    fprintf(stderr, "[r8] STUB_FONTS: 0x1A16E4 -> bx lr\n");
  }

  /* R8_STUB_ASSERT: debug_assert (0xE086C5FC) -> bx lr de vo hieu moi assert.
   * (Can tb_flush sau do - xem R8_FLUSH_AFTER_PATCH.) */
  if (getenv("R8_STUB_ASSERT")) {
    uint16_t bxlr__ = 0x4770;

    cpu_physical_memory_write(0xE086C5FC, &bxlr__, 2);
    fprintf(stderr, "[r8] STUB_ASSERT: 0xE086C5FC -> bx lr\n");
  }

  /* R8_STUB_DBG: DebugMsg (0xE0851DC4) -> bx lr (bo qua duong debug,
   * vi no assert trong KerTask.c:483 khi khong co task/queue debug). */
  if (getenv("R8_STUB_DBG")) {
    uint16_t bxlr__ = 0x4770;

    cpu_physical_memory_write(0xE0851DC4, &bxlr__, 2);
    fprintf(stderr, "[r8] STUB_DBG: 0xE0851DC4 -> bx lr\n");
  }

  /* R8_STUB_FIO: stub FIO de _load_fonts() khong assert khi khong co the SD.
   * ghi "movs r0,#0; subs r0,#1; bx lr" (00 20 01 38 70 47) -> tra -1. */
  if (getenv("R8_STUB_FIO")) {
    static const uint8_t stub__[6] = {0x00, 0x20, 0x01, 0x38, 0x70, 0x47};
    struct {
      uint32_t a;
      const char *n;
    } fns[] = {
        {0xE08524F8u, "_FIO_OpenFile"},
        {0xE0853D20u, "_FIO_GetFileSize64"},
        {0xE0853A6Eu, "FIO_CloseFile"},
    };
    int k__;

    for (k__ = 0; k__ < 3; k__++) {
      cpu_physical_memory_write(fns[k__].a, stub__, sizeof(stub__));
      fprintf(stderr, "[r8] STUB_FIO %s @0x%08x -> -1\n", fns[k__].n,
              fns[k__].a);
    }
  }

  /* R8_NOP_OWNER: bo kiem tra owner trong 0xE086A558
   * (e086a57c: bne 0xE086A584 -> NOP) vi owner phu thuoc task goi. */
  if (getenv("R8_NOP_OWNER")) {
    uint16_t nop__ = 0xBF00;

    cpu_physical_memory_write(0xE086A57C, &nop__, 2);
    fprintf(stderr, "[r8] NOP_OWNER: e086a57c -> NOP\n");
  }

  /* R8_PRIO_LIMIT: MemifPriority.c:158 doc gioi han tai RAM 0x6214
   * (cung vung MemiArbiter 0x620C/0x6278). Neu = 0 thi assert. */
  if (getenv("R8_PRIO_LIMIT")) {
    uint32_t lim__ = (uint32_t)strtoul(getenv("R8_PRIO_LIMIT"), NULL, 0);

    cpu_physical_memory_write(0x6214, &lim__, 4);
    fprintf(stderr, "[r8] PRIO_LIMIT: [0x6214] = 0x%08x\n", (unsigned)lim__);
  }

  if (getenv("R8_MEMIF_MASK")) {
    memory_region_init_io(&r8_mask_a, NULL, &r8_mask_ops, NULL, "r8.mask_a",
                          0x40000);
    memory_region_init_io(&r8_mask_b, NULL, &r8_mask_ops, NULL, "r8.mask_b",
                          0x2000);
    memory_region_init_io(&r8_mask_c, NULL, &r8_mask_ops, NULL, "r8.mask_c",
                          0x1000);
    memory_region_add_subregion_overlap(sysmem, 0xD2040000, &r8_mask_a, 2);
    memory_region_add_subregion_overlap(sysmem, 0xD2620000, &r8_mask_b, 2);
    memory_region_add_subregion_overlap(sysmem, 0xD2560000, &r8_mask_c, 2);
    /* R8_MASKD: bang 0xE0F39FBC con co 0xD2100000 / 0xD2120000 / 0xD2C10000 */
    memory_region_init_io(&r8_mask_d, NULL, &r8_mask_ops, NULL, "r8.mask_d",
                          0x30000);
    memory_region_init_io(&r8_mask_e, NULL, &r8_mask_ops, NULL, "r8.mask_e",
                          0x10000);
    memory_region_add_subregion_overlap(sysmem, 0xD2100000, &r8_mask_d, 2);
    memory_region_add_subregion_overlap(sysmem, 0xD2C10000, &r8_mask_e, 2);
    fprintf(stderr, "[r8] MEMIF_MASK: +0x104 -> 0x0F\n");
  }

  /* R8_ASSERT_RET: tro assert handler ve stub "bx lr" trong vung pwrsleep
   * (0xDFFC7000 da duoc fill 0x4770) de assert khong treo firmware. */
  if (getenv("R8_ASSERT_RET")) {
    uint32_t h__ = 0xDFFC7001u; /* Thumb bx lr */

    cpu_physical_memory_write(0x4000, &h__, 4);
    h__ = 0xDFFC7001u;
    cpu_physical_memory_write(0x4004, &h__, 4);
    fprintf(stderr, "[r8] ASSERT_RET: [0x4000]/[0x4004] = bx lr stub\n");
  }
  {
    /* R8_INTC_AFTER_STUB3: them SAU stub de thang (cung priority -> moi hon
     * thang) */
    memory_region_init_alias(&r8_intc2_mr, NULL, "r8.intc_after1", &r8_intc_mr,
                             0, 0x10000);
    memory_region_init_alias(&r8_intc3_mr, NULL, "r8.intc_after2", &r8_intc_mr,
                             0, 0x10000);
    /* R8_INTC_BASE_FIX: base phai la 0xD2310000/0xD2330000 de
     * 0xD231A200 & 0xFFFF == 0xA200 (khop switch trong r8_intc_read). */
    memory_region_add_subregion_overlap(sysmem, 0xD2310000, &r8_intc2_mr, 1);
    memory_region_add_subregion_overlap(sysmem, 0xD2330000, &r8_intc3_mr, 1);
    fprintf(stderr, "[r8] INTC alias AFTER stub OK\n");
  }

  /*
   * Real MMIO devices are mapped AFTER the stub so they win QEMU's
   * disambiguation (equal priority -> newest-added wins).
   */
  memory_region_add_subregion(sysmem, R8_GIC_BASE, &s->gic.mr);
  {
    const char *e__ = getenv("R8_EXTRA_IRQS");

    if (e__) {
      char *tmp__ = g_strdup(e__);
      char *tok__ = strtok(tmp__, ",");

      while (tok__ && r8_extra_n < 8) {
        r8_extra_irqs[r8_extra_n++] = atoi(tok__);
        tok__ = strtok(NULL, ",");
      }
      g_free(tmp__);
      r8_extra_timer__ =
          timer_new_ms(QEMU_CLOCK_VIRTUAL, r8_extra_tick, &s->gic);
      timer_mod(r8_extra_timer__, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 50);
      fprintf(stderr, "[r8] EXTRA_IRQS: %s\n", e__);
    }
  }

  if (getenv("R8_DUMP_EN")) {
    QEMUTimer *t__ = timer_new_ms(QEMU_CLOCK_VIRTUAL, r8_dump_en, &s->gic);

    timer_mod(t__, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 300);
  }
  sysbus_mmio_map(SYS_BUS_DEVICE(uart), 0, R8_UART_BASE);

  /*
   * Power/clock block; 0x4FA0 mailbox releases core 2 (fallback path).
   */
  {
    R8StubInfo *info = g_new0(R8StubInfo, 1);
    info->name = "power";
    info->base = R8_POWER_BASE;
    info->wake_secondary = true;
    info->gic = &s->gic;
    memory_region_init_io(&s->power, NULL, &r8_stub_ops, info, "r8.power",
                          R8_POWER_SIZE);

    uint8_t *p;
    int i;

    memory_region_init_ram(&s->pwrsleep, NULL, "r8.pwrsleep", 0x10000,
                           &error_fatal);
    r8_mmio_fix_parse();

    /* R8_SRAM0: 0xDFFC0000..0xDFFC6FFF la SRAM noi bo (chua boot reason
     * tai 0xDFFC4FB0..4FC6 va IRQ stack tai 0xDFFC5000..6FFF). Truoc day
     * 0xDFFC0000..4FFF roi vao r8.power (min_access_size=4) nen moi doc/ghi
     * 16-bit vao 0xDFFC4FB0..4FC6 bi QEMU drop -> 0xE01047F6 tra 0 ->
     * Main::Startup.c bo qua toan bo boot sequence! */
    {
      static MemoryRegion r8_irqstk;

      memory_region_init_ram(&r8_irqstk, NULL, "r8.sram0", 0x7000,
                             &error_fatal);
      {
        const char *brs__ = getenv("R8_BOOT_REASON");
        uint16_t *br__ =
            (uint16_t *)((uint8_t *)memory_region_get_ram_ptr(&r8_irqstk) +
                         0x4FB0);

        /* 0x20 = power-on binh thuong (Startup Reason hop le) */
        br__[0] = (uint16_t)(brs__ ? strtoul(brs__, NULL, 0) : 0x20u);
        br__[1] = 0xBB19;
        br__[2] = 0x0001;
        fprintf(
            stderr,
            "[r8] SRAM0 boot reason @0xDFFC4FB0 = {0x%04x, 0x%04x, 0x%04x}\n",
            br__[0], br__[1], br__[2]);
      }
      memory_region_add_subregion_overlap(sysmem, 0xDFFC0000, &r8_irqstk, 1);
      fprintf(stderr, "[r8] SRAM0 RAM @0xDFFC0000..0xDFFC6FFF (incl. boot "
                      "reason + IRQ stack)\n");
    }
    p = memory_region_get_ram_ptr(&s->pwrsleep);
    if (getenv("R8_PWRSTUB1")) {
      /* R8_PWRSTUB1: moi stub 4 byte = "movs r0,#1; bx lr" (01 20 70 47)
       * de cac routine PMU/RTC trong vung 0xDFFC7000 tra thanh cong. */
      for (i = 0; i < 0x4000; i++) {
        p[4 * i] = 0x01;
        p[4 * i + 1] = 0x20;
        p[4 * i + 2] = 0x70;
        p[4 * i + 3] = 0x47;
      }
    } else {
      for (i = 0; i < 0x8000; i++) {
        p[2 * i] = 0x70;
        p[2 * i + 1] = 0x47;
      }
    }
    /* Boot-reason routine that 0xE01047F6 calls at 0xDFFC77A6.
     * Real hardware writes the startup reason into the out pointer
     * (r2) and returns 0. Emulate it so Main::Startup.c sees 0x20
     * and takes the normal power-on branch (r5 = 1) without any
     * forced register hack. */
    {
      static const uint8_t brfn__[8] = {
          0x23, 0x20, /* movs r3, #0x20        */
          0x13, 0x80, /* strh r3, [r2, #0]     */
          0x00, 0x20, /* movs r0, #0           */
          0x70, 0x47, /* bx lr                 */
      };

      if (!getenv("R8_NO_BOOTREASON_STUB")) {
        memcpy(p + 0x7A6, brfn__, sizeof(brfn__));
        fprintf(stderr, "[r8] boot-reason stub @0xDFFC77A6 -> reason 0x20\n");
      }
    }
    memory_region_add_subregion(&s->power, 0x7000, &s->pwrsleep);
  }
  memory_region_add_subregion(sysmem, R8_POWER_BASE, &s->power);

  /* R8_LATE_EARLY_END: ghi stub idle SAU khi ROM da nap (truoc day bi ghi de).
   */
  if (getenv("R8_ML_BIN") && getenv("R8_ML_LATE")) {
    static const uint8_t st3__[10] = {
        0xdf, 0xf8, 0x02, 0xf0, 0x00, 0xbf, 0x01, 0x00, 0x80, 0x00,
    };
    uint8_t v__[4] = {0};

    cpu_physical_memory_write(0xE013FED4, st3__, sizeof(st3__));
    cpu_physical_memory_read(0xE013FED4, v__, 4);
    fprintf(stderr, "[r8] LATE_EARLY_END stub: %02x %02x %02x %02x\n", v__[0],
            v__[1], v__[2], v__[3]);
  }

  /*
   * Status/LED GPIO (Magic Lantern verified: 0x24D0002 on, 0x24C0003 off).
   */
  {
    R8StubInfo *info = g_new0(R8StubInfo, 1);
    info->name = "led";
    info->base = R8_LED_BASE;
    memory_region_init_io(&s->led, NULL, &r8_stub_ops, info, "r8.led", 0x40);
  }
  memory_region_add_subregion(sysmem, R8_LED_BASE, &s->led);

  /*
   * Battery/temperature parameter block (verified hardware address):
   * 0x11D28C = battery mV, 0x11D290 = temperature (C).
   */
  {
    uint32_t mv = 7400, temp = 25;
    address_space_stl(&address_space_memory, 0x11D28C, mv,
                      MEMTXATTRS_UNSPECIFIED, NULL);
    address_space_stl(&address_space_memory, 0x11D290, temp,
                      MEMTXATTRS_UNSPECIFIED, NULL);
    fprintf(stderr, "[r8] battery: 7400 mV / 25 C @ 0x0011d28c\n");
  }

  /*
   * Display: poll the DryOS MARV descriptor (~30 Hz) and render the GUI.
   */
  s->gfx.con = graphic_console_init(NULL, 0, &r8_gfx_ops, &s->gfx);
  s->gfx.timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, r8_gfx_tick, &s->gfx);
  if (getenv("R8_KB")) {
    qemu_add_kbd_event_handler(r8_kbd_event, s);
    fprintf(stderr, "[r8] KB: computer keyboard -> menu tabs 1..0\n");
  }
  timer_mod(s->gfx.timer,
            qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + R8_FB_REFRESH_MS);
  fprintf(stderr, "[r8] display: MARV reader @ 0x%08x (~30Hz)\n",
          (unsigned)R8_MARV_LAYER0);
}

static void r8_machine_class_init(ObjectClass *oc, void *data) {
  MachineClass *mc = MACHINE_CLASS(oc);

  mc->desc = "Canon EOS R8 (DIGIC X, dual Cortex-A9)";
  mc->init = r8_machine_init;
  mc->reset = r8_reset;
  mc->max_cpus = 2;
  mc->default_cpus = 2;
  mc->ignore_memory_transaction_failures = true;
  mc->default_ram_size = R8_RAM_SIZE;
  mc->default_ram_id = "r8.ram";
}

static const TypeInfo r8_machine_type = {
    .name = TYPE_CANON_R8,
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(R8MachineState),
    .class_init = r8_machine_class_init,
};

static void r8_machine_register_types(void) {
  type_register_static(&r8_machine_type);
}

type_init(r8_machine_register_types)
