/*
 *  emulator main execution loop
 *
 *  Copyright (c) 2003-2005 Fabrice Bellard
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include "qemu-common.h"
#include "qemu/qemu-print.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-machine.h"
#include "qapi/type-helpers.h"
#include "hw/core/tcg-cpu-ops.h"
#include "trace.h"
#include "disas/disas.h"
#include "exec/exec-all.h"
#include "exec/cpu-common.h"
#include "tcg/tcg.h"
#include "qemu/atomic.h"
#include "qemu/compiler.h"
#include "qemu/timer.h"
#include "qemu/rcu.h"
#include "exec/log.h"
#include "qemu/main-loop.h"
#if defined(TARGET_I386) && !defined(CONFIG_USER_ONLY)
#include "hw/i386/apic.h"
#endif
#include "sysemu/cpus.h"
#include "exec/cpu-all.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "sysemu/tcg.h"
#include "exec/helper-proto.h"
#include "tb-hash.h"
#include "tb-context.h"
#include "internal.h"

/* Recent-PC ring filled by cpu_exec(); lets a device model reconstruct the
 * guest call chain that led to a given point. */
#define R8_PCRING_N 1024
static uint32_t r8_pcring[R8_PCRING_N];
static int r8_pcri;

void r8_pcring_dump(int n);

void r8_pcring_dump(int n)
{
    int k;

    if (n > R8_PCRING_N) {
        n = R8_PCRING_N;
    }
    fprintf(stderr, "[r8] PCRING dump (last %d):\n", n);
    for (k = n - 1; k >= 0; k--) {
        fprintf(stderr, "[r8]   -%03d 0x%08x\n", k,
                r8_pcring[(r8_pcri - k - 1) & (R8_PCRING_N - 1)]);
    }
}

static const uint8_t r8_gb2[] = {
    0x40,0xF2,0x00,0x11,0xC0,0xF2,0x19,0x01,0x0A,0x68,0x00,0x2A,0x27,0xD1,0x01,0x22,
    0x0A,0x60,0x30,0xB5,0x00,0x20,0x00,0x21,0x4C,0xF6,0x89,0x53,0xCE,0xF2,0x4E,0x03,
    0x98,0x47,0x46,0xF6,0x70,0x62,0x01,0x20,0x10,0x60,0x44,0xF6,0x74,0x20,0xCE,0xF2,
    0x47,0x00,0x10,0x21,0x4F,0xF2,0x41,0x33,0xCE,0xF2,0x83,0x03,0x98,0x47,0x44,0xF6,
    0x10,0x72,0x10,0x60,0x4D,0xF6,0xD7,0x30,0xCE,0xF2,0x2F,0x00,0x00,0x21,0x01,0x22,
    0x44,0xF6,0x93,0x03,0xCE,0xF2,0x47,0x03,0x98,0x47,0xBD,0xE8,0x30,0x40,0x70,0x47,
};

/* -icount align implementation. */

typedef struct SyncClocks {
    int64_t diff_clk;
    int64_t last_cpu_icount;
    int64_t realtime_clock;
} SyncClocks;

#if !defined(CONFIG_USER_ONLY)
/* Allow the guest to have a max 3ms advance.
 * The difference between the 2 clocks could therefore
 * oscillate around 0.
 */
#define VM_CLOCK_ADVANCE 3000000
#define THRESHOLD_REDUCE 1.5
#define MAX_DELAY_PRINT_RATE 2000000000LL
#define MAX_NB_PRINTS 100

static int64_t max_delay;
static int64_t max_advance;

static void align_clocks(SyncClocks *sc, CPUState *cpu)
{
    int64_t cpu_icount;

    if (!icount_align_option) {
        return;
    }

    cpu_icount = cpu->icount_extra + cpu_neg(cpu)->icount_decr.u16.low;
    sc->diff_clk += icount_to_ns(sc->last_cpu_icount - cpu_icount);
    sc->last_cpu_icount = cpu_icount;

    if (sc->diff_clk > VM_CLOCK_ADVANCE) {
#ifndef _WIN32
        struct timespec sleep_delay, rem_delay;
        sleep_delay.tv_sec = sc->diff_clk / 1000000000LL;
        sleep_delay.tv_nsec = sc->diff_clk % 1000000000LL;
        if (nanosleep(&sleep_delay, &rem_delay) < 0) {
            sc->diff_clk = rem_delay.tv_sec * 1000000000LL + rem_delay.tv_nsec;
        } else {
            sc->diff_clk = 0;
        }
#else
        Sleep(sc->diff_clk / SCALE_MS);
        sc->diff_clk = 0;
#endif
    }
}

static void print_delay(const SyncClocks *sc)
{
    static float threshold_delay;
    static int64_t last_realtime_clock;
    static int nb_prints;

    if (icount_align_option &&
        sc->realtime_clock - last_realtime_clock >= MAX_DELAY_PRINT_RATE &&
        nb_prints < MAX_NB_PRINTS) {
        if ((-sc->diff_clk / (float)1000000000LL > threshold_delay) ||
            (-sc->diff_clk / (float)1000000000LL <
             (threshold_delay - THRESHOLD_REDUCE))) {
            threshold_delay = (-sc->diff_clk / 1000000000LL) + 1;
            qemu_printf("Warning: The guest is now late by %.1f to %.1f seconds\n",
                        threshold_delay - 1,
                        threshold_delay);
            nb_prints++;
            last_realtime_clock = sc->realtime_clock;
        }
    }
}

static void init_delay_params(SyncClocks *sc, CPUState *cpu)
{
    if (!icount_align_option) {
        return;
    }
    sc->realtime_clock = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL_RT);
    sc->diff_clk = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - sc->realtime_clock;
    sc->last_cpu_icount
        = cpu->icount_extra + cpu_neg(cpu)->icount_decr.u16.low;
    if (sc->diff_clk < max_delay) {
        max_delay = sc->diff_clk;
    }
    if (sc->diff_clk > max_advance) {
        max_advance = sc->diff_clk;
    }

    /* Print every 2s max if the guest is late. We limit the number
       of printed messages to NB_PRINT_MAX(currently 100) */
    print_delay(sc);
}
#else
static void align_clocks(SyncClocks *sc, const CPUState *cpu)
{
}

static void init_delay_params(SyncClocks *sc, const CPUState *cpu)
{
}
#endif /* CONFIG USER ONLY */

uint32_t curr_cflags(CPUState *cpu)
{
    uint32_t cflags = cpu->tcg_cflags;

    /*
     * Record gdb single-step.  We should be exiting the TB by raising
     * EXCP_DEBUG, but to simplify other tests, disable chaining too.
     *
     * For singlestep and -d nochain, suppress goto_tb so that
     * we can log -d cpu,exec after every TB.
     */
    if (unlikely(cpu->singlestep_enabled)) {
        cflags |= CF_NO_GOTO_TB | CF_NO_GOTO_PTR | CF_SINGLE_STEP | 1;
    } else if (singlestep) {
        cflags |= CF_NO_GOTO_TB | 1;
    } else if (qemu_loglevel_mask(CPU_LOG_TB_NOCHAIN)) {
        cflags |= CF_NO_GOTO_TB;
    }
    {
        static int r8_prop_nochain = -1;
        if (unlikely(r8_prop_nochain < 0)) {
            r8_prop_nochain = getenv("R8_PROP_TRACE") != NULL;
        }
        if (unlikely(r8_prop_nochain)) {
            cflags |= CF_NO_GOTO_TB | CF_NO_GOTO_PTR;
        }
    }

    return cflags;
}

/* Might cause an exception, so have a longjmp destination ready */
static inline TranslationBlock *tb_lookup(CPUState *cpu, target_ulong pc,
                                          target_ulong cs_base,
                                          uint32_t flags, uint32_t cflags)
{
    TranslationBlock *tb;
    uint32_t hash;

    /* we should never be trying to look up an INVALID tb */
    tcg_debug_assert(!(cflags & CF_INVALID));

    hash = tb_jmp_cache_hash_func(pc);
    tb = qatomic_rcu_read(&cpu->tb_jmp_cache[hash]);

    if (likely(tb &&
               tb->pc == pc &&
               tb->cs_base == cs_base &&
               tb->flags == flags &&
               tb->trace_vcpu_dstate == *cpu->trace_dstate &&
               tb_cflags(tb) == cflags)) {
        return tb;
    }
    tb = tb_htable_lookup(cpu, pc, cs_base, flags, cflags);
    if (tb == NULL) {
        return NULL;
    }
    qatomic_set(&cpu->tb_jmp_cache[hash], tb);
    return tb;
}

static inline void log_cpu_exec(target_ulong pc, CPUState *cpu,
                                const TranslationBlock *tb)
{
    if (unlikely(qemu_loglevel_mask(CPU_LOG_TB_CPU | CPU_LOG_EXEC))
        && qemu_log_in_addr_range(pc)) {

        qemu_log_mask(CPU_LOG_EXEC,
                      "Trace %d: %p [" TARGET_FMT_lx
                      "/" TARGET_FMT_lx "/%08x/%08x] %s\n",
                      cpu->cpu_index, tb->tc.ptr, tb->cs_base, pc,
                      tb->flags, tb->cflags, lookup_symbol(pc));

#if defined(DEBUG_DISAS)
        if (qemu_loglevel_mask(CPU_LOG_TB_CPU)) {
            FILE *logfile = qemu_log_lock();
            int flags = 0;

            if (qemu_loglevel_mask(CPU_LOG_TB_FPU)) {
                flags |= CPU_DUMP_FPU;
            }
#if defined(TARGET_I386)
            flags |= CPU_DUMP_CCOP;
#endif
            log_cpu_state(cpu, flags);
            qemu_log_unlock(logfile);
        }
#endif /* DEBUG_DISAS */
    }
}

static bool check_for_breakpoints(CPUState *cpu, target_ulong pc,
                                  uint32_t *cflags)
{
    CPUBreakpoint *bp;
    bool match_page = false;

    if (likely(QTAILQ_EMPTY(&cpu->breakpoints))) {
        return false;
    }

    /*
     * Singlestep overrides breakpoints.
     * This requirement is visible in the record-replay tests, where
     * we would fail to make forward progress in reverse-continue.
     *
     * TODO: gdb singlestep should only override gdb breakpoints,
     * so that one could (gdb) singlestep into the guest kernel's
     * architectural breakpoint handler.
     */
    if (cpu->singlestep_enabled) {
        return false;
    }

    QTAILQ_FOREACH(bp, &cpu->breakpoints, entry) {
        /*
         * If we have an exact pc match, trigger the breakpoint.
         * Otherwise, note matches within the page.
         */
        if (pc == bp->pc) {
            bool match_bp = false;

            if (bp->flags & BP_GDB) {
                match_bp = true;
            } else if (bp->flags & BP_CPU) {
#ifdef CONFIG_USER_ONLY
                g_assert_not_reached();
#else
                CPUClass *cc = CPU_GET_CLASS(cpu);
                assert(cc->tcg_ops->debug_check_breakpoint);
                match_bp = cc->tcg_ops->debug_check_breakpoint(cpu);
#endif
            }

            if (match_bp) {
                cpu->exception_index = EXCP_DEBUG;
                return true;
            }
        } else if (((pc ^ bp->pc) & TARGET_PAGE_MASK) == 0) {
            match_page = true;
        }
    }

    /*
     * Within the same page as a breakpoint, single-step,
     * returning to helper_lookup_tb_ptr after each insn looking
     * for the actual breakpoint.
     *
     * TODO: Perhaps better to record all of the TBs associated
     * with a given virtual page that contains a breakpoint, and
     * then invalidate them when a new overlapping breakpoint is
     * set on the page.  Non-overlapping TBs would not be
     * invalidated, nor would any TB need to be invalidated as
     * breakpoints are removed.
     */
    if (match_page) {
        *cflags = (*cflags & ~CF_COUNT_MASK) | CF_NO_GOTO_TB | 1;
    }
    return false;
}

/**
 * helper_lookup_tb_ptr: quick check for next tb
 * @env: current cpu state
 *
 * Look for an existing TB matching the current cpu state.
 * If found, return the code pointer.  If not found, return
 * the tcg epilogue so that we return into cpu_tb_exec.
 */
const void *HELPER(lookup_tb_ptr)(CPUArchState *env)
{
    CPUState *cpu = env_cpu(env);
    TranslationBlock *tb;
    target_ulong cs_base, pc;
    uint32_t flags, cflags;

    cpu_get_tb_cpu_state(env, &pc, &cs_base, &flags);

    cflags = curr_cflags(cpu);
    if (check_for_breakpoints(cpu, pc, &cflags)) {
        cpu_loop_exit(cpu);
    }

    tb = tb_lookup(cpu, pc, cs_base, flags, cflags);
    if (tb == NULL) {
        return tcg_code_gen_epilogue;
    }

    log_cpu_exec(pc, cpu, tb);

    return tb->tc.ptr;
}

/* Execute a TB, and fix up the CPU state afterwards if necessary */
/*
 * Disable CFI checks.
 * TCG creates binary blobs at runtime, with the transformed code.
 * A TB is a blob of binary code, created at runtime and called with an
 * indirect function call. Since such function did not exist at compile time,
 * the CFI runtime has no way to verify its signature and would fail.
 * TCG is not considered a security-sensitive part of QEMU so this does not
 * affect the impact of CFI in environment with high security requirements
 */
static inline TranslationBlock * QEMU_DISABLE_CFI
cpu_tb_exec(CPUState *cpu, TranslationBlock *itb, int *tb_exit)
{
    CPUArchState *env = cpu->env_ptr;
    uintptr_t ret;
    TranslationBlock *last_tb;
    const void *tb_ptr = itb->tc.ptr;

    /*
     * R8 debug: ring buffer cac PC cua TB, in ra khi PC roi vao RAM (bad jump).
     * Khong can TCG plugin (khong ho tro tren Windows).
     */
    {
        static uint64_t ring[512];
        static int pos;
        static int dumped;
        uint64_t pc = itb->pc;

        ring[pos & 511] = pc;
        pos++;
        {
            static int c58__;

            if (!c58__ && getenv("R8_CAMIF58C0") && pc >= 0xE034D820ULL && pc < 0xE034D845ULL) {
                uint32_t pv__ = 2;        /* id = 2>>1 = 1 (hop le, <= cnt 463) */

                c58__ = 1;
                cpu_physical_memory_write(0x58C0, &pv__, 4);
                fprintf(stderr, "[r8] CAMIF58C0: [0x58C0]=2 (id=1)\n");
            }
        }
        {
            static int h1__;

            if (!h1__ && pc == 0xE034D6DCULL) {
                uint32_t n__ = 0, sp__ = 0;

                h1__ = 1;
                cpu_physical_memory_read(0x100C, &n__, 4);
                cpu_physical_memory_read(0x1014, &sp__, 4);
                fprintf(stderr,
                        "[r8] H100C: [0x100C]=0x%08x [0x1014]=0x%08x cpsr=0x%08x T=%d\n",
                        n__, sp__, (unsigned)env->uncached_cpsr,
                        (int)((env->uncached_cpsr >> 5) & 1));
            }
        }
        {
            static int sp__;

            if (sp__ < 3 && pc == 0ULL) {
                uint32_t w__[6] = {0};
                uint32_t spv__ = (uint32_t)env->regs[13];

                sp__++;
                cpu_physical_memory_read((hwaddr)(spv__ & ~3u), w__, sizeof(w__));
                fprintf(stderr,
                    "[r8] SPDUMP#%d sp=0x%08x [sp]=%08x %08x %08x %08x %08x %08x\n",
                    sp__, spv__, w__[0], w__[1], w__[2], w__[3], w__[4], w__[5]);
            }
        }
        {
            static int em__;

            if (em__ < 6 && (pc == 0x835150ULL || pc == 0x835151ULL)) {
                char m__[64] = {0};

                em__++;
                cpu_physical_memory_read((hwaddr)env->regs[0], m__, 63);
                fprintf(stderr, "[r8] ERRMSG#%d r0=0x%08x msg='%s'\n",
                        em__, (unsigned)env->regs[0], m__);
            }
        }
        {
            static int os__;

            /* MLONESHOT: lan dau ML duoc goi -> tra lai byte goc cho idle,
             * de ML chi chay MOT lan (neu khong se lap vo han). */
            if (!os__ && getenv("R8_ML_LATE") && pc == 0x800000ULL) {
                uint16_t orig__ = 0xE7FD;

                os__ = 1;
                cpu_physical_memory_write(0xE013FED4, &orig__, 2);
                tb_flush(cpu);   /* MLONESHOT_FLUSH: ep dich lai TB idle */
                fprintf(stderr, "[r8] MLONESHOT: khoi phuc + flush TB idle\n");
            }
        }
        {
            static int s1__;

            if (s1__ < 3 && pc == 0x1B0880ULL) {
                uint32_t st__[4] = {0};

                s1__++;
                cpu_physical_memory_read((hwaddr)(env->regs[13] & ~3u),
                                         st__, sizeof(st__));
                fprintf(stderr,
                    "[r8] STOP1B#%d r0=0x%08x r1=0x%08x r2=0x%08x r3=0x%08x sp=0x%08x lr=0x%08x cpsr=0x%08x\n"
                    "        [sp]=%08x %08x %08x %08x\n",
                    s1__, (unsigned)env->regs[0], (unsigned)env->regs[1],
                    (unsigned)env->regs[2], (unsigned)env->regs[3],
                    (unsigned)env->regs[13], (unsigned)env->regs[14],
                    (unsigned)env->uncached_cpsr,
                    st__[0], st__[1], st__[2], st__[3]);
            }
        }
        {
            static int p1__;

            if (p1__ < 10 && cpu && cpu->cpu_index == 1) {
                p1__++;
                fprintf(stderr, "[r8] PC1#%d: 0x%08x\n", p1__, (unsigned)pc);
            }
        }
        {
            static long long c0__, c1__;
            static int64_t pt__;

            if (cpu && cpu->cpu_index == 1) {
                c1__++;
            } else {
                c0__++;
            }
            if (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) - pt__ > 5000) {
                pt__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
                fprintf(stderr, "[r8] PERCPU: cpu0=%lld TB cpu1=%lld TB\n",
                        c0__, c1__);
                c0__ = c1__ = 0;
            }
        }
        {
            static int nh__;

            if (nh__ < 4 && pc == 0ULL) {
                uint8_t b__[8] = {0};
                uint32_t lr__ = (uint32_t)env->regs[14];
                hwaddr a__ = (hwaddr)((lr__ & ~1u) - 4);

                nh__++;
                cpu_physical_memory_read(a__, b__, 8);
                fprintf(stderr,
                    "[r8] NULLHIT#%d lr=0x%08x bytes@lr-4: %02x %02x %02x %02x | +4: %02x %02x %02x %02x\n",
                    nh__, lr__, b__[0], b__[1], b__[2], b__[3],
                    b__[4], b__[5], b__[6], b__[7]);
            }
        }
        {
            static int cc__;

            if (!cc__ && pc == 0x835102ULL) {
                cc__ = 1;
                fprintf(stderr, "[r8] CALLCORE: blx r3, r3=0x%08x\n",
                        (unsigned)env->regs[3]);
            }
        }
        {
            static int ce__;

            if (ce__ < 120 && pc >= 0x1905D0ULL && pc < 0x1C5000ULL) {
                ce__++;
                fprintf(stderr, "[r8] COREENTRY#%d: pc=0x%08x\n",
                        ce__, (unsigned)pc);
            }
        }
        {
            static int lp__;

            if (lp__ < 6 && pc == 0x8350EEULL) {
                lp__++;
                fprintf(stderr,
                    "[r8] LOOPHIT#%d: idx(r1)=%u src(r2)=0x%08x cnt(r3)=%u\n",
                    lp__, (unsigned)env->regs[1], (unsigned)env->regs[2],
                    (unsigned)env->regs[3]);
            }
        }
        {
            static int ml__;

            /* _malloc 0xE055E5C0 : r0 = size */
            if (ml__ < 30 && pc == 0xE055E5C0ULL) {
                ml__++;
                fprintf(stderr, "[r8] MALLOC#%d size=0x%08x\n",
                        ml__, (unsigned)env->regs[0]);
            }
        }
        {
            /* R8_PROP_TRACE=1: observe Canon PropMgr traffic.
             *   _prop_request_change(prop, value_ptr, size)  @ 0xE085AFDE
             *   prop_register_master(prop, len, handler...)  @ 0xE085B2AC
             * The env lookup is cached once (this block runs per TB), the
             * payload is read for up to 8 bytes even when the property is
             * longer (the rest is reported as truncated), and the DIGIC X
             * uncacheable alias bit 0x40000000 is stripped before the read.
             * Capped at 200 lines; zero cost when the env var is unset. */
            {
                static int prop_trace__ = -1;

                if (prop_trace__ < 0) {
                    prop_trace__ = getenv("R8_PROP_TRACE") != NULL;
                }
                if (prop_trace__) {
                    static int pt__;

                    if (pt__ < 200 && pc == 0xE085AFDEULL) {
                        uint32_t prop__ = (uint32_t)env->regs[0];
                        uint32_t ptr__ = (uint32_t)env->regs[1] & ~0x40000000u;
                        uint32_t len__ = (uint32_t)env->regs[2];
                        uint32_t rd__ = len__ > 8u ? 8u : len__;
                        uint8_t b__[8] = { 0 };
                        uint32_t k__;

                        if (ptr__ >= 0x1000u && ptr__ < 0x40000000u && rd__ > 0u) {
                            cpu_physical_memory_read(ptr__, b__, rd__);
                        }
                        pt__++;
                        fprintf(stderr,
                                "[r8] PROP_REQ: prop=0x%08x len=%u lr=0x%08x bytes=",
                                prop__, len__, (uint32_t)env->regs[14]);
                        for (k__ = 0; k__ < rd__; k__++) {
                            fprintf(stderr, "%02x", b__[k__]);
                        }
                        if (len__ > rd__) {
                            fprintf(stderr, "...(+%u)", len__ - rd__);
                        }
                        fprintf(stderr, "\n");
                    }
                    if (pt__ < 200 && pc == 0xE085B2ACULL) {
                        pt__++;
                        /* Argument layout of prop_register_master is NOT confirmed
                         * on 1.5.0, so log the raw incoming registers instead of
                         * inventing names for them. */
                        fprintf(stderr,
                                "[r8] PROP_MASTER: r0=0x%08x r1=0x%08x r2=0x%08x "
                                "r3=0x%08x lr=0x%08x\n",
                                (uint32_t)env->regs[0], (uint32_t)env->regs[1],
                                (uint32_t)env->regs[2], (uint32_t)env->regs[3],
                                (uint32_t)env->regs[14]);
                    }
                }
            }
        }
        {
            static long long ch__;
            static int64_t ct__;

            if (pc >= 0x190000ULL && pc < 0x400000ULL) {
                ch__++;
            }
            if (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) - ct__ > 5000) {
                ct__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
                fprintf(stderr, "[r8] COREHITS: %lld TB trong vung ML core\n", ch__);
                ch__ = 0;
            }
        }
        {
            if (getenv("R8_SEMDBG")) {
                static int sd__;

                if (sd__ < 40 && (pc == 0xE086C40CULL ||
                                  pc == 0xE086C496ULL)) {
                    sd__++;
                    fprintf(stderr, "[r8] SEMDBG %s sem=0x%08x to=0x%08x lr=0x%08x\n",
                            pc == 0xE086C40CULL ? "take" : "give",
                            (unsigned)env->regs[0], (unsigned)env->regs[1],
                            (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* LATE_GUI: kich hoat GUI muon (khi task da ton tai) */
            if (getenv("R8_LATE_GUI") && pc == 0xE0276478ULL) {
                static int lg__;
                uint32_t magic__ = 0;

                cpu_physical_memory_read(0x0019A000u, &magic__, 4);
                if (!lg__) {
                    uint32_t w1__ = 0, w2__ = 0;

                    cpu_physical_memory_read(0x00150004u, &w1__, 4);
                    cpu_physical_memory_read(0x00150008u, &w2__, 4);
                    fprintf(stderr,
                        "[r8] STUBCHK @0x150000: %08x %08x %08x\n",
                        magic__, w1__, w2__);
                }
                if (!lg__ && magic__ == 0x1100F240u) {
                    uint32_t tgt__ = (uint32_t)strtoul(getenv("R8_LATE_GUI"),
                                                      NULL, 0);
                    int32_t off__ = (int32_t)(tgt__ - 0xE0276478u - 4u);
                    uint32_t S__ = (off__ >> 24) & 1;
                    uint32_t I1__ = (off__ >> 23) & 1;
                    uint32_t I2__ = (off__ >> 22) & 1;
                    uint32_t im10__ = (off__ >> 12) & 0x3FF;
                    uint32_t im11__ = (off__ >> 1) & 0x7FF;
                    uint16_t blk__[2];

                    lg__ = 1;
                    if (getenv("R8_LATE_R0")) {
                        env->regs[0] = (uint32_t)strtoul(getenv("R8_LATE_R0"), NULL, 0);
                    }
                    if (getenv("R8_LATE_R1")) {
                        env->regs[1] = (uint32_t)strtoul(getenv("R8_LATE_R1"), NULL, 0);
                    }
                    if (getenv("R8_LATE_R2")) {
                        env->regs[2] = (uint32_t)strtoul(getenv("R8_LATE_R2"), NULL, 0);
                    }
                    blk__[0] = (uint16_t)(0xF000u | (S__ << 10) | im10__);
                    blk__[1] = (uint16_t)(0xD000u |
                                          ((~(I1__ ^ S__) & 1) << 13) |
                                          ((~(I2__ ^ S__) & 1) << 11) | im11__);
                    cpu_physical_memory_write(0xE0276478u, blk__, 4);
                    {
                        uint32_t rb2__ = 0;

                        cpu_physical_memory_read(0xE0276478u, &rb2__, 4);
                        fprintf(stderr,
                            "[r8] RBCHK @0xE0276478 = %08x (mong doi %04x%04x)\n",
                            rb2__, blk__[1], blk__[0]);
                    }
                    if (getenv("R8_GUIFORCE")) {
                        /* ep nhanh khoi tao: bo qua cbz r0 tai 0xE04748A0 */
                        uint16_t nop__ = 0xBF00;

                        cpu_physical_memory_write(0xE04748A0u, &nop__, 2);
                        fprintf(stderr, "[r8] GUIFORCE: 0xE04748A0 -> nop\n");
                    }
                    tb_flush(env_cpu(env));
                    fprintf(stderr,
                        "[r8] LATE_GUI: 0xE0276478 -> bl 0x%08x (%04X %04X)\n",
                        tgt__, blk__[0], blk__[1]);
                }
            }
        }
        {
            /* POSTHALT: sau khi bo halt, CPU chay o dau */
            if (getenv("R8_POSTHALT")) {
                static uint32_t pr__[32];
                static int pi__;

                pr__[pi__++ & 31] = (uint32_t)pc;
                if (pi__ > 0 && (pi__ % 20000) == 0) {
                    int k__;

                    fprintf(stderr, "[r8] POSTHALT @%d PC:\n", pi__);
                    for (k__ = 32; k__ >= 1; k__--) {
                        fprintf(stderr, "   -%02d 0x%08x\n", k__,
                                pr__[(pi__ - k__) & 31]);
                    }
                }
            }
        }
        {
            /* TIMELINE: moi 20ms in PC hien tai (theo doi init chay o dau) */
            if (getenv("R8_TIMELINE")) {
                static int64_t tl__;

                if (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) - tl__ >= 20) {
                    tl__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
                    fprintf(stderr, "[r8] TL t=%lld pc=0x%08x lr=0x%08x\n",
                            (long long)tl__, (unsigned)pc,
                            (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* R8_FORCE_R5: ep ket qua 0xE01047F6 -> r0=1 (normal boot reason)
             * tai 0xE0100866 trong Main::Startup.c de chay full boot sequence. */
            if (getenv("R8_FORCE_R5") && pc == 0xE0100866ULL) {
                fprintf(stderr, "[r8] FORCE_R5: 0xE01047F6 returned %u -> forcing 1\n",
                        (unsigned)env->regs[0]);
                env->regs[0] = 1;
            }
        }
        {
            /* FORCE_CHANNELS: bo qua kiem tra [obj+0x2C] trong manager
             * 0xE03F4B94 de no luon goi 0xE03F9732 (start channel). */
            if (getenv("R8_FORCE_CHANNELS")) {
                static int fc__;

                if (!fc__ && pc == 0xE03F4B94ULL) {
                    uint16_t nop__ = 0xBF00;

                    fc__ = 1;
                    cpu_physical_memory_write(0xE03F4BC0u, &nop__, 2);
                    tb_flush(env_cpu(env));
                    fprintf(stderr,
                        "[r8] FORCE_CHANNELS: nop cbnz @0xE03F4BC0\n");
                }
            }
        }
        {
            /* R8_HPCOPY_EMU: patch 3 ham System::HPCopy.c (0xE02BEC7E sync,
             * 0xE02BECEC va 0xE02BED68 async+cb) thanh memcpy(+cb)+ret0 de
             * khong bi treo cho DMA IRQ, va chay duoc ke ca khi TB da chain. */
            if (getenv("R8_HPCOPY_EMU") && pc == 0xE02BEC7EULL) {
                static int hp_patched__;

                if (!hp_patched__) {
                    static const uint8_t hpc_sync4__[10] = {
                        0x10, 0xb5,             /* push {r4, lr}      */
                        0xad, 0xf1, 0x84, 0xe1, /* blx  0xe086be38    */
                        0x00, 0x20,             /* movs r0, #0        */
                        0x10, 0xbd,             /* pop  {r4, pc}      */
                    };
                    static const uint8_t hpc_sync__[10] = {
                        0x10, 0xb5,             /* push {r4, lr}      */
                        0xad, 0xf1, 0xda, 0xe0, /* blx  0xe086be38    */
                        0x00, 0x20,             /* movs r0, #0        */
                        0x10, 0xbd,             /* pop  {r4, pc}      */
                    };
                    static const uint8_t hpc_async1__[20] = {
                        0x30, 0xb5, 0x1c, 0x46, 0x03, 0x9d, 0xad, 0xf1,
                        0xa2, 0xe0, 0x0c, 0xb1, 0x28, 0x46, 0xa0, 0x47,
                        0x00, 0x20, 0x30, 0xbd,
                    };
                    static const uint8_t hpc_async2__[20] = {
                        0x30, 0xb5, 0x1c, 0x46, 0x03, 0x9d, 0xad, 0xf1,
                        0x64, 0xe0, 0x0c, 0xb1, 0x28, 0x46, 0xa0, 0x47,
                        0x00, 0x20, 0x30, 0xbd,
                    };
                    static const uint8_t zico_nop__[4] = {
                        0x00, 0xbf, 0x00, 0xbf, /* nop; nop (ZicoStart wait) */
                    };
                    uint32_t dst__ = (uint32_t)env->regs[0];
                    uint32_t src__ = (uint32_t)env->regs[1];
                    uint32_t sz__  = (uint32_t)env->regs[2];

                    hp_patched__ = 1;
                    if (sz__ > 0 && sz__ <= (32u << 20)) {
                        uint8_t *tmp__ = g_malloc(sz__);

                        cpu_physical_memory_read(src__, tmp__, sz__);
                        cpu_physical_memory_write(dst__, tmp__, sz__);
                        g_free(tmp__);
                    }
                    cpu_physical_memory_write(0xE02BEB2Au, hpc_sync4__,
                                              sizeof(hpc_sync4__));
                    cpu_physical_memory_write(0xE02BEC7Eu, hpc_sync__,
                                              sizeof(hpc_sync__));
                    cpu_physical_memory_write(0xE02BECECu, hpc_async1__,
                                              sizeof(hpc_async1__));
                    cpu_physical_memory_write(0xE02BED68u, hpc_async2__,
                                              sizeof(hpc_async2__));
                    cpu_physical_memory_write(0xE03F447Au, zico_nop__,
                                              sizeof(zico_nop__));
                    tb_flush(env_cpu(env));
                    fprintf(stderr,
                        "[hpc] patched HPCopy sync+async (first: dst=0x%08x src=0x%08x sz=0x%x)\n",
                        dst__, src__, sz__);
                    env->regs[0] = 0;
                    env->regs[15] = env->regs[14] & ~1u;
                    env->thumb = env->regs[14] & 1u;
                    *tb_exit = TB_EXIT_IDX0;
                    return NULL;
                }
            }
        }
        {
            /* R8_CCINIT_FEED: patch 0xE01010F6 (bl take_semaphore("CCInit"))
             * thanh stub give+take tai 0xE013FEC0 de Stage 0 di tiep. */
            if (getenv("R8_CCINIT_FEED") && pc == 0xE0100C5AULL) {
                static int ccf__;

                if (!ccf__) {
                    static const uint8_t cc_skip__[2] = {
                        0x0b, 0xe0,             /* b.n 0xE010110E (skip CCInit wait) */
                    };
                    static const uint8_t fm_skip__[2] = {
                        0x2d, 0xe0,             /* b.n 0xE0AA98C2 (skip SD prop) */
                    };
                    static const uint8_t mecha_ok__[2] = {
                        0x07, 0xe0,             /* b.n 0xE0309F22 (Mecha MCU ok) */
                    };
                    static const uint8_t bx_lr__[2] = {
                        0x70, 0x47,             /* bx lr (Clkgen udelay loop) */
                    };
                    static const uint8_t ret0__[4] = {
                        0x00, 0x20, 0x70, 0x47, /* movs r0, #0; bx lr */
                    };
                    static const uint8_t pop456__[2] = {
                        0x70, 0xbd,             /* pop {r4, r5, r6, pc} */
                    };
                    static const uint8_t b_skipsem__[2] = {
                        0x0c, 0xe0,             /* b.n 0xE0102106 (skip SoundDevWait) */
                    };

                    static const uint8_t nop2__[2] = {
                        0x00, 0xbf,             /* nop */
                    };
                    static const uint8_t nop4__[4] = {
                        0x00, 0xbf, 0x00, 0xbf, /* nop; nop */
                    };

                    static const uint8_t ret0_pop456__[4] = {
                        0x00, 0x20, 0x70, 0xbd, /* movs r0, #0; pop {r4-r6,pc} */
                    };

                    static const uint8_t st4_bits__[6] = {
                        0x4f, 0xf4, 0x40, 0x20, /* mov.w r0, #0x000c0000 */
                        0x01, 0x30,             /* adds  r0, #1          */
                    };
                    static const uint8_t st5_bits__[8] = {
                        0x40, 0x20,             /* movs r0, #0x40        */
                        0xfe, 0xf7, 0x54, 0xf9, /* bl   0xE01005EA       */
                        0x00, 0xbf,             /* nop                   */
                    };
                    static const uint8_t mov_r2_1__[4] = {
                        0x01, 0x22, 0x00, 0xbf, /* movs r2, #1; nop      */
                    };
                    static const uint8_t b_a16__[2] = {
                        0x06, 0xe0,             /* b.n 0xE0385A16        */
                    };
                    static const uint8_t mzrm_free__[12] = {
                        0x10, 0xb5,             /* push {r4, lr}         */
                        0x00, 0x68,             /* ldr  r0, [r0, #0]     */
                        0x92, 0xf1, 0x54, 0xf8, /* bl   0xE09C1F2E       */
                        0x00, 0x20,             /* movs r0, #0           */
                        0x10, 0xbd,             /* pop  {r4, pc}         */
                    };

                    ccf__ = 1;
                    /* "CCInit" do coprocessor CC tao ra (khong co tren QEMU):
                     * take_semaphore(CCInit, timeout=0) = cho vo han. Bo qua ca
                     * khoi take -> timeout msg -> release bang 1 branch duy nhat. */
                    cpu_physical_memory_write(0xE01010F4u, cc_skip__, sizeof(cc_skip__));
                    cpu_physical_memory_write(0xE0AA9864u, fm_skip__, sizeof(fm_skip__));
                    cpu_physical_memory_write(0xE0309F10u, mecha_ok__, sizeof(mecha_ok__));
                    cpu_physical_memory_write(0xE02D8D54u, mecha_ok__, sizeof(mecha_ok__));
                    cpu_physical_memory_write(0xE055ED1Eu, bx_lr__, sizeof(bx_lr__));
                    cpu_physical_memory_write(0xE055ED48u, bx_lr__, sizeof(bx_lr__));
                    cpu_physical_memory_write(0xE09EC804u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0334BE2u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0C98A70u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0C98AB2u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0C98AD4u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0A2D004u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE010CE38u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0B26976u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0930E50u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0914602u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0B4625Cu, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0613D7Eu, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE0500FACu, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE06A9EF0u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE06A9E4Au, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE06A7E1Cu, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE06A4316u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE06A39D2u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE06A39ACu, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE06A37CEu, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE06A443Au, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE03B1992u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE06A4102u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE03F81C4u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE082FE7Eu, mzrm_free__, sizeof(mzrm_free__));
                    cpu_physical_memory_write(0xE0B26A98u, ret0__, sizeof(ret0__));
                    cpu_physical_memory_write(0xE011EC5Au, ret0_pop456__, sizeof(ret0_pop456__));
                    cpu_physical_memory_write(0xE01020EAu, b_skipsem__, sizeof(b_skipsem__));
                    cpu_physical_memory_write(0xE01021F8u, nop4__, sizeof(nop4__));
                    cpu_physical_memory_write(0xE0102206u, nop4__, sizeof(nop4__));
                    cpu_physical_memory_write(0xE01026FAu, nop4__, sizeof(nop4__));
                    cpu_physical_memory_write(0xE0407E22u, nop4__, sizeof(nop4__));
                    cpu_physical_memory_write(0xE0407E68u, nop4__, sizeof(nop4__));
                    cpu_physical_memory_write(0xE0407E7Cu, nop4__, sizeof(nop4__));
                    cpu_physical_memory_write(0xE0407F12u, nop4__, sizeof(nop4__));
                    cpu_physical_memory_write(0xE0102228u, st4_bits__, sizeof(st4_bits__));
                    cpu_physical_memory_write(0xE010233Cu, st5_bits__, sizeof(st5_bits__));
                    cpu_physical_memory_write(0xE03859FAu, mov_r2_1__, sizeof(mov_r2_1__));
                    cpu_physical_memory_write(0xE0385A06u, b_a16__, sizeof(b_a16__));
                    cpu_physical_memory_write(0xE031077Cu, pop456__, sizeof(pop456__));
                    cpu_physical_memory_write(0xE0101C78u, nop2__, sizeof(nop2__));
                    if (getenv("R8_OPEN_MENU")) {
                        static const uint8_t open_menu__[8] = {
                            0x14, 0xf3, 0x57, 0xf3, /* bl 0xE0B1C69A StartMenuMain */
                            0x00, 0xbf, 0x00, 0xbf, /* nop; nop                    */
                        };
                        static const uint8_t draw_late__[36] = {
                            0x10, 0xb5,             /* push {r4, lr}               */
                            0xf7, 0xf3, 0x2d, 0xf7, /* bl   0xE083C4A0             */
                            0x06, 0x48,             /* ldr  r0, =0x00018B44        */
                            0x01, 0x21,             /* movs r1, #1                 */
                            0x01, 0x60,             /* str  r1, [r0]               */
                            0x00, 0x20,             /* movs r0, #0                 */
                            0x00, 0x21,             /* movs r1, #0                 */
                            0x4f, 0xf4, 0x00, 0x62, /* mov.w r2, #2048             */
                            0x4f, 0xf4, 0x87, 0x63, /* mov.w r3, #1080             */
                            0xf7, 0xf3, 0x42, 0xf7, /* bl   0xE083C4E0 DrawAllWin  */
                            0x10, 0xbd,             /* pop  {r4, pc}               */
                            0x00, 0x00,
                            0x44, 0x8b, 0x01, 0x00, /* .word 0x00018B44            */
                        };
                        /* Screen-agnostic one-shot redraw. State block lives
                         * at 0xE00446AC: +0 counter, +4 done-flag, +8 threshold
                         * (R8_REDRAW_AT, default 400 GuiMainTask message pumps). */
                        static const uint8_t gmt_draw__[52] = {
                            0x1f, 0xb5, 0x0a, 0x4c, 0x20, 0x68, 0x60, 0xb1,
                            0x09, 0x4c, 0x61, 0x68, 0x48, 0xb9, 0x21, 0x68,
                            0x01, 0x31, 0x21, 0x60, 0xa3, 0x68, 0x99, 0x42,
                            0x03, 0xd3, 0x01, 0x21, 0x61, 0x60, 0xff, 0xf7,
                            0xd7, 0xff, 0xbd, 0xe8, 0x1f, 0x40, 0xfa, 0xf3,
                            0xc3, 0xb6, 0x00, 0x00, 0x8c, 0x59, 0x14, 0x00,
                            0xac, 0x46, 0x04, 0xe0,
                        };
                        static const uint8_t bl_gmt__[4] = {
                            0xcf, 0xf7, 0xd4, 0xf7, /* bl 0xE0044670 (0xE04746C4) */
                        };

                        static const uint8_t zico_cmd1__[22] = {
                            0x00, 0xbf,             /* nop (4-byte align)      */
                            0x03, 0x4b,             /* ldr  r3, =0xD006F000    */
                            0x18, 0x60,             /* str  r0, [r3, #0]       */
                            0x59, 0x60,             /* str  r1, [r3, #4]       */
                            0x9a, 0x60,             /* str  r2, [r3, #8]       */
                            0x01, 0x20,             /* movs r0, #1             */
                            0xd8, 0x60,             /* str  r0, [r3, #12]      */
                            0x00, 0x20,             /* movs r0, #0             */
                            0x70, 0x47,             /* bx   lr                 */
                            0x00, 0xf0, 0x06, 0xd0, /* .word 0xD006F000        */
                        };
                        static const uint8_t zico_cmd2__[20] = {
                            0x03, 0x4b,             /* ldr  r3, =0xD006F000    */
                            0x18, 0x60,             /* str  r0, [r3, #0]       */
                            0x59, 0x60,             /* str  r1, [r3, #4]       */
                            0x9a, 0x60,             /* str  r2, [r3, #8]       */
                            0x02, 0x20,             /* movs r0, #2             */
                            0xd8, 0x60,             /* str  r0, [r3, #12]      */
                            0x00, 0x20,             /* movs r0, #0             */
                            0x70, 0x47,             /* bx   lr                 */
                            0x00, 0xf0, 0x06, 0xd0, /* .word 0xD006F000        */
                        };

                        static const uint8_t zico_cmd3__[36] = {
                            0x10, 0xb5, 0x07, 0x4c, 0x20, 0x60, 0x61, 0x60,
                            0xa2, 0x60, 0x23, 0x61, 0x02, 0x98, 0x60, 0x61,
                            0x03, 0x98, 0xa0, 0x61, 0x04, 0x98, 0xe0, 0x61,
                            0x03, 0x20, 0xe0, 0x60, 0x00, 0x20, 0x10, 0xbd,
                            0x00, 0xf0, 0x06, 0xd0,
                        };
                        static const uint8_t zico_cmd4__[38] = {
                            0x00, 0xbf,
                            0x10, 0xb5, 0x07, 0x4c, 0x20, 0x60, 0x61, 0x60,
                            0xa2, 0x60, 0x23, 0x61, 0x02, 0x98, 0x60, 0x61,
                            0x03, 0x98, 0xa0, 0x61, 0x04, 0x98, 0xe0, 0x61,
                            0x04, 0x20, 0xe0, 0x60, 0x00, 0x20, 0x10, 0xbd,
                            0x00, 0xf0, 0x06, 0xd0,
                        };
                        static const uint8_t zico_cmd5__[38] = {
                            0x00, 0xbf,
                            0x10, 0xb5, 0x07, 0x4c, 0x20, 0x60, 0x61, 0x60,
                            0xa2, 0x60, 0x23, 0x61, 0x02, 0x98, 0x60, 0x61,
                            0x03, 0x98, 0xa0, 0x61, 0x04, 0x98, 0xe0, 0x61,
                            0x05, 0x20, 0xe0, 0x60, 0x00, 0x20, 0x10, 0xbd,
                            0x00, 0xf0, 0x06, 0xd0,
                        };

                        static const uint8_t zico_cmd6__[56] = {
                            0x10, 0xb5, 0x0c, 0x4c, 0x20, 0x60, 0x61, 0x60,
                            0xa2, 0x60, 0x23, 0x61, 0x02, 0x98, 0x60, 0x61,
                            0x03, 0x98, 0xa0, 0x61, 0x04, 0x98, 0xe0, 0x61,
                            0x05, 0x98, 0x20, 0x62, 0x06, 0x98, 0x60, 0x62,
                            0x07, 0x98, 0xa0, 0x62, 0x08, 0x98, 0xe0, 0x62,
                            0x09, 0x98, 0x20, 0x63, 0x06, 0x20, 0xe0, 0x60,
                            0x00, 0x20, 0x10, 0xbd, 0x00, 0xf0, 0x06, 0xd0,
                        };

                        cpu_physical_memory_write(0xE06291D6u, zico_cmd1__,
                                                  sizeof(zico_cmd1__));
                        cpu_physical_memory_write(0xE062B0D4u, zico_cmd2__,
                                                  sizeof(zico_cmd2__));
                        cpu_physical_memory_write(0xE062A278u, zico_cmd3__,
                                                  sizeof(zico_cmd3__));
                        cpu_physical_memory_write(0xE062A8AAu, zico_cmd4__,
                                                  sizeof(zico_cmd4__));
                        cpu_physical_memory_write(0xE062B432u, zico_cmd5__,
                                                  sizeof(zico_cmd5__));
                        /* R8_REAL_TEXT=1 leaves the original DrawStringCore
                         * running so the real Canon glyph/spirte path can be
                         * observed (otherwise we substitute a bitmap font). */
                        if (!getenv("R8_REAL_TEXT")) {
                            cpu_physical_memory_write(0xE027DCB8u, zico_cmd6__,
                                                      sizeof(zico_cmd6__));
                        }
                        /* R8_OPEN_MENU=2 boots the Quick Control screen by
                         * calling the real StartShootOlcApp (0xE09E24FA);
                         * the name string sits at 0xE09E27E4, not the entry. */
                        /* Clean 30-byte LiveView boot stub @ 0xE0044740 (always
                         * installed when R8_OPEN_MENU is active so both
                         * R8_OPEN_MENU=3 and runtime 'L' key via wake__ can
                         * call StartLiveViewApp cleanly):
                         *   0xE07AB0EE  InitializeViewParamManager (sets the
                         *               [0x00030C44] flag LockCopying checks;
                         *               idempotent, so calling it up front
                         *               closes the boot-order race where
                         *               0xE05ABEE0's own [0x0001EDC8] guard
                         *               skipped the init and
                         *               GUI::ViewParamManager.c:1265 asserted)
                         *   0xE0825718  LV_ACTIVE = 1, LV_PAUSED = 0
                         *   0xE0886C76  populate INFO screen defaults
                         *   0xE052950C  30 ViewParam calculators + SetReady
                         *   0xE064B4F6  StartLiveViewApp(0, 0, 0)
                         */
                        static const uint8_t lv_stub__[30] = {
                            0x10, 0xb5, 0x66, 0xf3, 0xd4, 0xf4, 0xe0, 0xf3,
                            0xe7, 0xf7, 0x42, 0xf0, 0x94, 0xda, 0xe4, 0xf0,
                            0xdd, 0xf6, 0x00, 0x20, 0x00, 0x21, 0x00, 0x22,
                            0x06, 0xf2, 0xcd, 0xf6, 0x10, 0xbd,
                        };
                        static const uint8_t bl_lv__[8] = {
                            0x3c, 0xf4, 0xaa, 0xfb, 0x00, 0xbf, 0x00, 0xbf,
                        };
                        static const uint8_t olc_stub__[24] = {
                            0x10, 0xb5, 0x04, 0x4b, 0x00, 0x20, 0x18, 0x60,
                            0x00, 0x21, 0x00, 0x22, 0x9d, 0xf1, 0xf5, 0xde,
                            0x10, 0xbd, 0x00, 0x00, 0x70, 0xec, 0x01, 0x00,
                        };
                        static const uint8_t bl_olc__[8] = {
                            0x3c, 0xf4, 0x8a, 0xfb, 0x00, 0xbf, 0x00, 0xbf,
                        };
                        const char *m__ = getenv("R8_OPEN_MENU");

                        /* Skip empty-NVRAM INFO jump in 0xE0886C76 (0xE0886C8A:
                         * beq -> nop) and set Screen 0 mask=7 (0xE0886C8C:
                         * movs r1,#7) so full LiveView HUD (Av/ISO/EV) shows. */
                        {
                            static const uint8_t mask7__[4] = {
                                0x00, 0xbf, 0x07, 0x21,
                            };

                            cpu_physical_memory_write(0xE0886C8Au, mask7__, 4);
                        }

                        cpu_physical_memory_write(0xE0044740u, lv_stub__,
                                                  sizeof(lv_stub__));

                        if (m__ && m__[0] == '3') {
                            if (getenv("R8_VPM_BYPASS")) {
                                static const uint8_t nopq__[2] = { 0x00, 0xbf };

                                /* 0xE07ABA72: cbz r1,->assert "Not initialized" */
                                cpu_physical_memory_write(0xE07ABA72u,
                                                          nopq__, 2);
                                fprintf(stderr,
                                    "[r8] VPM: bypassed not-initialized assert\n");
                            }
                            cpu_physical_memory_write(0xE0407FE8u, bl_lv__,
                                                      sizeof(bl_lv__));
                            fprintf(stderr,
                                "[r8] OPEN_MENU: StartLiveViewApp (0xE064B4F6)\n");
                        } else if (m__ && m__[0] == '2') {
                            cpu_physical_memory_write(0xE0044700u, olc_stub__,
                                                      sizeof(olc_stub__));
                            cpu_physical_memory_write(0xE0407FE8u, bl_olc__,
                                                      sizeof(bl_olc__));
                            fprintf(stderr,
                                "[r8] OPEN_MENU: StartShootOlcApp (Quick Control)\n");
                        } else {
                            cpu_physical_memory_write(0xE0407FE8u, open_menu__,
                                                      sizeof(open_menu__));
                        }
                        {
                            /* R8_OLC_FORCE: skip the "already started"
                             * guard in StartShootOlcApp so it really runs
                             * across modes 1, 2, and 3 (e.g. M -> Q switch). */
                            static const uint8_t force__[2] = { 0x07, 0xe0 };

                            if (getenv("R8_OLC_FORCE")) {
                                static const uint8_t nop__[2] = { 0x00, 0xbf };

                                cpu_physical_memory_write(0xE09E2512u,
                                                          force__, 2);
                                /* 0xE09E2550: beq 0xE09E25EC - taken when
                                 * 0xE07C3A88() returns 0, which aborts the
                                 * whole Quick Control screen. */
                                cpu_physical_memory_write(0xE09E2550u,
                                                          nop__, 2);
                                fprintf(stderr,
                                    "[r8] OLC: forced past guard + gate\n");
                            }
                            if (getenv("R8_NO_ALERT")) {
                                static const uint8_t bxlr__[2] = { 0x70, 0x47 };

                                cpu_physical_memory_write(0xE0435CB0u,
                                                          bxlr__, 2);
                                fprintf(stderr,
                                    "[r8] NO_ALERT: type-14 dialog draw off\n");
                            }
                        }
                        /* R8_PAGE=<n>: StartMenuMain ends with
                         *   movs r0,#0 ; bl 0xE0A0813A   (show page 0)
                         * so patching that imm8 selects which menu page /
                         * tab the firmware renders. */
                        {
                            const char *pg__ = getenv("R8_PAGE");

                            if (pg__) {
                                unsigned n__ = (unsigned)strtoul(pg__, NULL, 0);
                                uint8_t mv__[2] = { (uint8_t)(n__ & 0xFF), 0x20 };

                                cpu_physical_memory_write(0xE0B1C6ACu, mv__, 2);
                                fprintf(stderr,
                                    "[r8] PAGE: StartMenuMain -> show page %u\n",
                                    n__);
                            }
                        }
                        static const uint8_t tabget__[12] = {
                            0x01, 0x48, 0x00, 0x68, 0x70, 0x47, 0x00, 0x00,
                            0x00, 0x58, 0x04, 0xe0,
                        };
                        static const uint8_t bl_tabget__[4] = {
                            0xce, 0xf4, 0x8e, 0xd9,
                        };
                        /* R8_TABID=<n>: force which menu tab the tab-bar
                         * update builds. 0xE0B76FE0 calls the current-tab
                         * getter 0xE0962E46; replace it with a constant so the
                         * firmware renders tab <n> (table: 0..9 -> 0x0C..0x15). */
                        {
                            const char *ti__ = getenv("R8_TABID");
                            const char *kb__ = getenv("R8_KB");
                            int kb_on__ = kb__ && kb__[0] && kb__[0] != '0';
                            /* Magic Lantern installs its own hooks at the same
                             * two addresses (GUI main loop 0xE0276478 and
                             * PostEventToGuiMainTask 0xE04746C4), so our
                             * injection stubs would overwrite them and crash
                             * the guest. Skip them whenever ML is loaded unless
                             * explicitly forced. */
                            int ml_on__ = getenv("R8_ML_BIN") != NULL &&
                                          !getenv("R8_KB_FORCE");

                            if (ml_on__ && (ti__ || kb_on__)) {
                                fprintf(stderr,
                                    "[r8] injection stubs DISABLED: ML owns "
                                    "0xE0276478 / 0xE04746C4 (set R8_KB_FORCE=1 "
                                    "to override)\n");
                            }
                            if ((ti__ || kb_on__) && !ml_on__) {
                                unsigned n__ = ti__ ?
                                    (unsigned)strtoul(ti__, NULL, 0) : 0u;
                                uint32_t tv__ = n__;

                                /* Tab index now comes from RAM (0xE0045800) so
                                 * the host can change it at runtime and simply
                                 * re-run the tab-bar update. */
                                cpu_physical_memory_write(0xE0045300u, tabget__,
                                                          sizeof(tabget__));
                                cpu_physical_memory_write(0xE0045800u, &tv__, 4);
                                cpu_physical_memory_write(0xE0B76FE0u,
                                                          bl_tabget__,
                                                          sizeof(bl_tabget__));
                                fprintf(stderr,
                                    "[r8] TABID: tab index <- RAM, initial %u\n",
                                    n__);
                            }
                        }
                        cpu_physical_memory_write(0xE0044640u, draw_late__,
                                                  sizeof(draw_late__));
                        /* R8_KEYSWEEP: the host queues one code in +12 of the
                         * state block together with the event type (+40) and
                         * value (+44); the guest stub repaints and then calls
                         *   PostEventToGuiMainTask(type, code, value, 0)
                         * or, when code == 0xFFFF, calls the tab-bar update
                         * 0xE0B76FDC (which redraws the current menu page). */
                        static const uint8_t key_sweep__[108] = {
                            0x3f, 0xb5, 0x18, 0x4c, 0x20, 0x68, 0x40, 0xb3,
                            0x17, 0x4c, 0x61, 0x68, 0x51, 0xb9, 0x21, 0x68,
                            0x01, 0x31, 0x21, 0x60, 0xa3, 0x68, 0x99, 0x42,
                            0x1f, 0xd3, 0x01, 0x21, 0x61, 0x60, 0xff, 0xf7,
                            0x0f, 0xfb, 0x1a, 0xe0, 0x61, 0x6a, 0x01, 0x31,
                            0x61, 0x62, 0xff, 0xf7, 0x09, 0xfb, 0xe1, 0x68,
                            0x99, 0xb1, 0x00, 0x25, 0xe5, 0x60, 0x4f, 0xf6,
                            0xff, 0x75, 0xa9, 0x42, 0x05, 0xd0, 0xa0, 0x6a,
                            0xe2, 0x6a, 0x00, 0x23, 0x2f, 0xf0, 0xfe, 0xf2,
                            0x07, 0xe0, 0x4a, 0xf6, 0xcd, 0x35, 0x65, 0x63,
                            0x31, 0xf3, 0xc4, 0xdf, 0x4b, 0xf6, 0xef, 0x65,
                            0xa5, 0x63, 0xbd, 0xe8, 0x3f, 0x40, 0xfa, 0xf3,
                            0xdf, 0xb1, 0x00, 0x00, 0x8c, 0x59, 0x14, 0x00,
                            0x00, 0x56, 0x04, 0xe0,
                        };
                        /* GUI-main-loop wake stub @ 0xE0045200:
                         *   0xE0045710 = 1 -> StartMenuMain (0xE0B1C69A)
                         *   0xE0045710 = 2 -> StartShootOlcApp (0xE09E24FA)
                         *   0xE0045710 = 3 -> lv_stub__ (0xE0044740 -> StartLiveViewApp)
                         *   0xE0045700 != 0 -> PostEventToGuiMainTask(6, 0, 0, 0)
                         *   0xE0045714 != 0 -> PostEventToGuiMainTask(0, btn, 0, 0) */
                        static const uint8_t wake__[96] = {
                            0x1f, 0xb5, 0x15, 0x4c, 0x20, 0x68, 0x68, 0xb1,
                            0x00, 0x21, 0x21, 0x60, 0x02, 0x28, 0x04, 0xd0,
                            0x03, 0x28, 0x05, 0xd0, 0xd7, 0xf2, 0x41, 0xda,
                            0x04, 0xe0, 0x9d, 0xf1, 0x6e, 0xd9, 0x01, 0xe0,
                            0xff, 0xf7, 0x8e, 0xfa, 0x0d, 0x4c, 0x20, 0x68,
                            0x50, 0xb1, 0x00, 0x20, 0x20, 0x60, 0x60, 0x68,
                            0x01, 0x30, 0x60, 0x60, 0x06, 0x20, 0x00, 0x21,
                            0x00, 0x22, 0x00, 0x23, 0x2f, 0xf0, 0x02, 0xf2,
                            0x61, 0x69, 0x29, 0xb1, 0x00, 0x20, 0x60, 0x61,
                            0x00, 0x22, 0x00, 0x23, 0x2f, 0xf0, 0xfa, 0xf1,
                            0xbd, 0xe8, 0x1f, 0x40, 0x07, 0xf0, 0xc3, 0x99,
                            0x10, 0x57, 0x04, 0xe0, 0x00, 0x57, 0x04, 0xe0,
                        };
                        static const uint8_t bl_wake__[4] = {
                            0xce, 0xf5, 0xc2, 0xfe,
                        };
                        static const uint8_t bl_sweep__[4] = {
                            0xd0, 0xf7, 0x9c, 0xf4,
                        };

                        if ((getenv("R8_KB") || getenv("R8_AUTO_BTN") ||
                             (getenv("R8_OPEN_MENU") &&
                              getenv("R8_OPEN_MENU")[0] == '3')) &&
                            getenv("R8_ML_BIN") && getenv("R8_ML_XCM")) {
                            /* Extended ML wake stub @ 0xE0045200 with RW SRAM0
                             * mailbox (0xDFFC4E00..0xDFFC4E1F):
                             *   +0x10 app_req (1=Menu, 2=Olc, 3=LV)
                             *   +0x00 wake (PostEventToGuiMainTask(6,0,0,0))
                             *   +0x14 btn_req ((btn | 0x100) so btn==0x00 WHEEL_DOWN works; uxtb masks to 8 bits)
                             *   +0x18 prop_id -> prop_register_master(id, +0x1c, 4, 0, 0, 0, 0, bx_lr) */
                            static const uint8_t wake_ml__[144] = {
                                0x1f, 0xb5, 0x20, 0x4c, 0x20, 0x68, 0x68, 0xb1,
                                0x00, 0x21, 0x21, 0x60, 0x02, 0x28, 0x04, 0xd0,
                                0x03, 0x28, 0x05, 0xd0, 0xd7, 0xf2, 0x41, 0xda,
                                0x04, 0xe0, 0x9d, 0xf1, 0x6e, 0xd9, 0x01, 0xe0,
                                0xff, 0xf7, 0x8e, 0xfa, 0x18, 0x4c, 0x20, 0x68,
                                0x50, 0xb1, 0x00, 0x20, 0x20, 0x60, 0x60, 0x68,
                                0x01, 0x30, 0x60, 0x60, 0x06, 0x20, 0x00, 0x21,
                                0x00, 0x22, 0x00, 0x23, 0x2f, 0xf0, 0x02, 0xf2,
                                0x61, 0x69, 0x31, 0xb1, 0x00, 0x20, 0x60, 0x61,
                                0x00, 0x22, 0x00, 0x23, 0xc9, 0xb2, 0x2f, 0xf0,
                                0xf9, 0xf1, 0xa0, 0x69, 0x88, 0xb1, 0x00, 0x98,
                                0x07, 0xf0, 0xc1, 0xd9, 0x84, 0xb0, 0x00, 0x23,
                                0x00, 0x93, 0x01, 0x93, 0x02, 0x93, 0x09, 0x4a,
                                0x03, 0x92, 0xa0, 0x69, 0xa3, 0x61, 0x04, 0xf1,
                                0x1c, 0x01, 0x04, 0x22, 0x16, 0xf0, 0x1a, 0xd8,
                                0x04, 0xb0, 0xbd, 0xe8, 0x1f, 0x40, 0x07, 0xf0,
                                0xae, 0x99, 0x00, 0xbf, 0x10, 0x4e, 0xfc, 0xdf,
                                0x00, 0x4e, 0xfc, 0xdf, 0xdd, 0xc5, 0x84, 0xe0,
                            };
                            uint32_t wz__[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };

                            cpu_physical_memory_write(0xE0045200u, wake_ml__,
                                                      sizeof(wake_ml__));
                            cpu_physical_memory_write(0xDFFC4E00u, wz__,
                                                      sizeof(wz__));
                            cpu_physical_memory_write(0xE0276478u, bl_wake__,
                                                      sizeof(bl_wake__));
                            fprintf(stderr,
                                "[r8] ML_BTN: wake_ml__ @ 0xE0276478 -> "
                                "PostEvent/prop_register_master (0xDFFC4E00)\n");
                        } else if ((getenv("R8_KEYSWEEP") || getenv("R8_KB")) &&
                            !(getenv("R8_ML_BIN") && !getenv("R8_KB_FORCE"))) {
                            uint32_t st__[12] = { 0, 0, 10u, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
                            const char *et__ = getenv("R8_EVT_TYPE");
                            const char *ev__ = getenv("R8_EVT_VALUE");
                            uint16_t tbl__[256] = { 0 };
                            const char *csv__ = getenv("R8_KEY_CODES");
                            uint32_t n__ = 0;

                            if (csv__) {
                                const char *c__ = csv__;

                                while (*c__ && n__ < 256u) {
                                    char *e__;
                                    unsigned long v__ = strtoul(c__, &e__, 0);

                                    if (e__ == c__) {
                                        break;
                                    }
                                    tbl__[n__++] = (uint16_t)v__;
                                    c__ = e__;
                                    while (*c__ == ',' || *c__ == ' ') {
                                        c__++;
                                    }
                                }
                            }
                            if (n__ == 0) {
                                for (n__ = 0; n__ < 255u; n__++) {
                                    tbl__[n__] = (uint16_t)(n__ + 1);
                                }
                            }
                            st__[5] = n__;
                            st__[10] = et__ ? (uint32_t)strtoul(et__, NULL, 0) : 0u;
                            st__[11] = ev__ ? (uint32_t)strtoul(ev__, NULL, 0) : 0u;
                            cpu_physical_memory_write(0xE0045000u, key_sweep__,
                                                      sizeof(key_sweep__));
                            cpu_physical_memory_write(0xE0045400u, tbl__,
                                                      (size_t)n__ * 2u);
                            cpu_physical_memory_write(0xE0045600u, st__,
                                                      sizeof(st__));
                            cpu_physical_memory_write(0xE04746C4u, bl_sweep__,
                                                      sizeof(bl_sweep__));
                            {
                                uint32_t wz__[6] = { 0, 0, 0, 0, 0, 0 };

                                cpu_physical_memory_write(0xE0045200u, wake__,
                                                          sizeof(wake__));
                                cpu_physical_memory_write(0xE0045700u, wz__,
                                                          sizeof(wz__));
                                cpu_physical_memory_write(0xE0276478u,
                                                          bl_wake__,
                                                          sizeof(bl_wake__));
                            }
                            fprintf(stderr,
                                "[r8] KEYSWEEP%s: %u button codes queued\n",
                                getenv("R8_KB") ? " (KB armed)" : "", n__);
                        } else {
                            uint8_t gmt_ml__[52];
                            uint32_t gmt_st_addr__ = 0xE00446ACu;
                            const char *thr__ = getenv("R8_REDRAW_AT");
                            uint32_t st__[3] = { 0, 0,
                                thr__ ? (uint32_t)strtoul(thr__, NULL, 0) : 400u };

                            memcpy(gmt_ml__, gmt_draw__, sizeof(gmt_ml__));
                            if (getenv("R8_ML_XCM")) {
                                gmt_st_addr__ = 0xDFFC4E20u;
                                gmt_ml__[48] = 0x20; gmt_ml__[49] = 0x4E;
                                gmt_ml__[50] = 0xFC; gmt_ml__[51] = 0xDF;
                            }
                            cpu_physical_memory_write(0xE0044670u, gmt_ml__,
                                                      sizeof(gmt_ml__));
                            cpu_physical_memory_write(gmt_st_addr__, st__,
                                                      sizeof(st__));
                            fprintf(stderr,
                                "[r8] REDRAW_AT: %u GuiMainTask pumps (st=0x%08x)\n",
                                (unsigned)st__[2], gmt_st_addr__);
                            cpu_physical_memory_write(0xE04746C4u, bl_gmt__,
                                                      sizeof(bl_gmt__));
                        }
                        fprintf(stderr,
                            "[r8] OPEN_MENU: StartMenuMain() + Virtual Zico 2D GPU (0xD006F000)\n");
                    }
                    tb_flush(env_cpu(env));
                    fprintf(stderr,
                        "[r8] CCINIT_FEED: patched St0..St6 + GUIGate non-HW waits\n");
                }
            }
            if (getenv("R8_CCINIT_FEED")) {
                if (pc == 0xE031D17AULL &&
                    (uint32_t)env->regs[14] == 0xE01020EBu) {
                    /* Hoan tat 4 bit SubCPU/MPU/DSP cua Stage 3 -> Stage 4. */
                    env->regs[1] |= 0x00200109u;
                } else if (pc == 0xE01005EAULL &&
                           (uint32_t)env->regs[0] == 1u) {
                    /* Hoan tat 0xC0000 (SCS_Initialize) cua Stage 4 -> Stage 5. */
                    env->regs[0] = 0x000C0001u;
                }
            }
        }
        {
            /* R8_SEQTRACE: theo doi Sequencer #1 (7 stage) + subsystem globals. */
            if (getenv("R8_SEQTRACE")) {
                if (pc >= 0xE0B1C69AULL && pc <= 0xE0B1C6B4ULL) {
                    fprintf(stderr, "[menu] pc=0x%08x\n", (unsigned)pc);
                }
                if (getenv("R8_MLBLX") &&
                    pc >= 0x800000ULL && pc < 0x900000ULL) {
                    uint16_t h_[2] = {0};

                    cpu_physical_memory_read(pc, h_, 2);
                    /* Thumb BLX (register): 0100 0111 1xxx xxxx */
                    if ((h_[0] & 0xFF87u) == 0x4780u) {
                        static uint32_t seen_[128];
                        static int nseen__;
                        int rn_ = (h_[0] >> 3) & 0xF;
                        uint32_t tgt_ = (uint32_t)env->regs[rn_];
                        int k__, dup__ = 0;

                        for (k__ = 0; k__ < nseen__; k__++) {
                            if (seen_[k__] == tgt_) { dup__ = 1; break; }
                        }
                        if (!dup__ && nseen__ < 128) {
                            seen_[nseen__++] = tgt_;
                            fprintf(stderr,
                                "[mlblx] pc=0x%08x blx r%d -> 0x%08x\n",
                                (unsigned)pc, rn_, tgt_);
                        }
                    }
                }
                if (getenv("R8_MLTRACE")) {
                    static uint32_t lo__ = 0xFFFFFFFFu, hi__;
                    static int n__;

                    if (pc >= 0x800000ULL && pc < 0x900000ULL) {
                        if ((uint32_t)pc < lo__) lo__ = (uint32_t)pc;
                        if ((uint32_t)pc > hi__) hi__ = (uint32_t)pc;
                        n__++;
                        if ((n__ % 10) == 0 && n__ <= 400) {
                            fprintf(stderr,
                                "[mlt] n=%d range=0x%08x..0x%08x cur=0x%08x\n",
                                n__, lo__, hi__, (unsigned)pc);
                        }
                    }
                }
                if (pc == 0xE027CFAAULL || pc == 0xE062B5B2ULL ||
                    pc == 0xE06291D6ULL || pc == 0xE082D0F2ULL ||
                    pc == 0xE062B19AULL || pc == 0xE062B19EULL ||
                    pc == 0xE0044640ULL || pc == 0xE083C858ULL ||
                    pc == 0xE083BA74ULL || pc == 0xE083BB0CULL ||
                    pc == 0xE083BA44ULL) {
                    static uint32_t dc__;

                    dc__++;
                    if (dc__ <= 60 || (dc__ % 50) == 0) {
                        fprintf(stderr,
                            "[draw] #%u pc=0x%08x r0=0x%08x r1=0x%08x r2=0x%08x r3=0x%08x lr=0x%08x\n",
                            dc__, (unsigned)pc, (unsigned)env->regs[0],
                            (unsigned)env->regs[1], (unsigned)env->regs[2],
                            (unsigned)env->regs[3], (unsigned)env->regs[14]);
                    }
                }
                if (pc == 0xE0100DE4ULL || pc == 0xE01016A0ULL ||
                    pc == 0xE0101B5AULL || pc == 0xE0101CCEULL ||
                    pc == 0xE0102154ULL || pc == 0xE0102244ULL ||
                    pc == 0xE0102678ULL || pc == 0xE04746F2ULL ||
                    pc == 0xE0407D46ULL || pc == 0xE0407F40ULL ||
                    pc == 0xE0407F62ULL || pc == 0xE0407F6CULL ||
                    pc == 0xE0B1C69AULL || pc == 0xE0B1C6B2ULL) {
                    fprintf(stderr, "[seq] STAGE_CB pc=0x%08x\n", (unsigned)pc);
                }
                if (pc == 0xE086C5FCULL) {
                    char f__[64] = {0};
                    uint32_t sp__ = (uint32_t)env->regs[2];

                    cpu_physical_memory_read(sp__, f__, sizeof(f__) - 1);
                    fprintf(stderr,
                        "[dryos-assert] file='%s' line=0x%x lr=0x%08x r4=0x%08x r5=0x%08x\n",
                        f__, (unsigned)env->regs[3], (unsigned)env->regs[14],
                        (unsigned)env->regs[4], (unsigned)env->regs[5]);
                }
                if (pc == 0xE082FD76ULL) {
                    static uint32_t zc__;

                    zc__++;
                    if (zc__ <= 40 || (zc__ % 100) == 0) {
                        fprintf(stderr,
                            "[zico] CreateMsg #%u h=0x%08x r1=%u cmd_id(r2)=%u size(r3)=%u lr=0x%08x\n",
                            zc__, (unsigned)env->regs[0], (unsigned)env->regs[1],
                            (unsigned)env->regs[2], (unsigned)env->regs[3],
                            (unsigned)env->regs[14]);
                    }
                }
                if (pc == 0xE0276480ULL) {
                    static uint32_t lp__, li__, ld__, lw__;
                    uint32_t h__ = 0, pend__ = 0, idx__ = 0;
                    uint32_t done__ = 0, wait__ = 0;

                    cpu_physical_memory_read(0x00004058u + 4, &h__, 4);
                    if (h__) {
                        cpu_physical_memory_read(h__ + 32, &pend__, 4);
                        cpu_physical_memory_read(h__ + 28, &idx__, 4);
                    }
                    cpu_physical_memory_read(0x00005958u + 28, &done__, 4);
                    cpu_physical_memory_read(0x00005958u + 32, &wait__, 4);
                    if (pend__ != lp__ || idx__ != li__ ||
                        done__ != ld__ || wait__ != lw__) {
                        uint32_t pm__ = 0, gf__ = 0, rm__ = 0, cc__ = 0, ws__ = 0, gq__ = 0;

                        lp__ = pend__; li__ = idx__;
                        ld__ = done__; lw__ = wait__;
                        cpu_physical_memory_read(0x4C0Cu, &pm__, 4);
                        cpu_physical_memory_read(0x7FC0u, &gf__, 4);
                        cpu_physical_memory_read(0x6E70u, &rm__, 4);
                        cpu_physical_memory_read(0x5908u, &cc__, 4);
                        cpu_physical_memory_read(0x189FCu + 4, &ws__, 4);
                        cpu_physical_memory_read(0x4ED8u + 0x38, &gq__, 4);
                        fprintf(stderr,
                            "[seq] IDLE: idx=%u pend=0x%08x rom_done=0x%08x rom_wait=0x%08x | Prop=0x%x GUI=0x%x Rsc=0x%x CC=0x%x WS=%u GMTQ=0x%x\n",
                            idx__, pend__, done__, wait__, pm__, gf__, rm__, cc__, ws__, gq__);
                    }
                }
            }
            if (getenv("R8_SEQTRACE") && pc == 0xE031D17AULL) {
                static int st__;
                uint32_t h__ = (uint32_t)env->regs[0];
                uint32_t pend__ = 0, idx__ = 0, tot__ = 0;

                cpu_physical_memory_read(h__ + 32, &pend__, 4);
                cpu_physical_memory_read(h__ + 28, &idx__, 4);
                cpu_physical_memory_read(h__ + 24, &tot__, 4);
                if (st__ < 60) {
                    st__++;
                    fprintf(stderr,
                        "[seq] bits=0x%08x pending=0x%08x idx=%u/%u "
                        "h=0x%08x lr=0x%08x\n",
                        (unsigned)env->regs[1], pend__, idx__, tot__, h__,
                        (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* CALL_INIT_END: patch vong idle ngay luc runtime (sau rom_reset
             * cua QEMU, thuong ghi de moi patch luc reset). Stub doc tu file
             * R8_INITEND_STUB de de thu nghiem khong can rebuild. */
            if (getenv("R8_CALL_INIT_END")) {
                static int cie__;

                if (!cie__ && pc == 0xE0276466ULL) {
                    const char *f__ = getenv("R8_INITEND_STUB");
                    gchar *buf__ = NULL;
                    gsize len__ = 0;

                    cie__ = 1;
                    if (f__ != NULL &&
                        g_file_get_contents(f__, &buf__, &len__, NULL) &&
                        len__ > 0 && len__ <= 512) {
                        uint16_t b__ = 0xE2CA;

                        cpu_physical_memory_write(0xE0276A00u, buf__, len__);
                        cpu_physical_memory_write(0xE0276468u, &b__,
                                                  sizeof(b__));
                        g_free(buf__);
                        tb_flush(env_cpu(env));
                        fprintf(stderr,
                            "[r8] CALL_INIT_END: nap stub %s (%zu byte)\n",
                            f__, (size_t)len__);
                    } else {
                        fprintf(stderr,
                            "[r8] CALL_INIT_END: khong doc duoc stub %s\n",
                            f__ ? f__ : "(null)");
                    }
                }
            }
        }
        {
            /* IDLEPATH: in 64 PC gan nhat ngay truoc lan dau wfi */
            if (getenv("R8_IDLEPATH")) {
                static uint32_t ring__[64];
                static uint32_t ri__;
                static int done__;

                ring__[ri__++ & 63] = (uint32_t)pc;
                if (!done__ && pc == 0xE027647EULL) {
                    int k__;

                    done__ = 1;
                    fprintf(stderr, "[r8] IDLEPATH: 64 PC truoc wfi\n");
                    for (k__ = 64; k__ >= 1; k__--) {
                        fprintf(stderr, "   -%02d 0x%08x\n", k__,
                                ring__[(ri__ - k__) & 63]);
                    }
                    {
                        uint32_t cb__ = 0, st__ = 0;

                        cpu_physical_memory_read(0xE0276468u, &cb__, 4);
                        cpu_physical_memory_read(0xE0276A00u, &st__, 4);
                        fprintf(stderr,
                            "[r8] IDLEPATH bytes: 0xE0276468=%08x 0xE0276A00=%08x\n",
                            cb__, st__);
                    }
                }
            }
        }
        {
            /* IDLECNT: dem vong idle de biet CPU co chay lai khong */
            if (getenv("R8_IDLECNT") && pc == 0xE027647EULL) {
                static uint32_t ic__;

                ic__++;
                if (ic__ == 1 || ic__ == 10 || ic__ == 100 ||
                    ic__ == 1000 || ic__ == 10000) {
                    fprintf(stderr, "[r8] IDLECNT %u\n", ic__);
                }
            }
        }
        {
            /* STUBTRACE: theo doi stub GUI va queue_create */
            if (getenv("R8_STUBTRACE") &&
                (pc == 0x0019A000ULL || pc == 0x00150020ULL ||
                 pc == 0x00150040ULL || pc == 0xE083F340ULL ||
                 pc == 0x00150050ULL)) {
                static int st__;

                if (st__ < 14) {
                    st__++;
                    fprintf(stderr,
                        "[r8] STUBTRACE pc=0x%08x r0=0x%08x r1=0x%08x "
                        "r2=0x%08x r3=0x%08x lr=0x%08x\n",
                        (unsigned)pc, (unsigned)env->regs[0],
                        (unsigned)env->regs[1], (unsigned)env->regs[2],
                        (unsigned)env->regs[3], (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* GUIINIT: ham quyet dinh khoi tao GUI + dieu kien 0xE0407FF6 */
            if (getenv("R8_GUIINIT") &&
                (pc == 0xE0474892ULL || pc == 0xE047489AULL ||
                 pc == 0xE047489EULL || pc == 0xE04748A2ULL ||
                 pc == 0xE04748BEULL || pc == 0xE04748C4ULL ||
                 pc == 0xE0407FF6ULL || pc == 0xE0474644ULL)) {
                static int gi__;

                if (gi__ < 12) {
                    gi__++;
                    fprintf(stderr,
                        "[r8] GUIINIT pc=0x%08x r0=0x%08x r1=0x%08x "
                        "r2=0x%08x lr=0x%08x\n",
                        (unsigned)pc, (unsigned)env->regs[0],
                        (unsigned)env->regs[1], (unsigned)env->regs[2],
                        (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* PROPDBG: cac prop duoc firmware yeu cau thay doi luc boot */
            if (getenv("R8_PROPDBG") &&
                (pc == 0xE085AFDEULL || pc == 0xE085AF08ULL ||
                 pc == 0xE085B500ULL)) {
                static int pp__;

                if (pp__ < 24) {
                    pp__++;
                    fprintf(stderr,
                        "[r8] PROP #%d %s id=0x%08x val=0x%08x lr=0x%08x\n",
                        pp__,
                        pc == 0xE085AFDEULL ? "change" :
                        pc == 0xE085AF08ULL ? "register" : "cleanup",
                        (unsigned)env->regs[0], (unsigned)env->regs[1],
                        (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* PCRING: vong dem 1024 PC gan nhat */
            static int64_t rt__;
            int64_t now__;

            r8_pcring[r8_pcri & (R8_PCRING_N - 1)] = (uint32_t)pc;
            r8_pcri++;
            now__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
            /* GUIWATCH: bat cu thay doi nao cua [0x4F10] trong 800ms dau */
            if (getenv("R8_GUIWATCH2") && now__ < 800) {
                static uint32_t gv__;
                uint32_t cv__ = 0;

                cpu_physical_memory_read(0x00004F10u, &cv__, 4);
                if (cv__ != gv__) {
                    fprintf(stderr,
                        "[r8] GW2 t=%lldms [0x4F10]=0x%08x pc=0x%08x\n",
                        (long long)now__, cv__, (unsigned)pc);
                    gv__ = cv__;
                }
            }
            /* dump som o 1.2s de bat giai doan init, sau do moi 5s */
            if (now__ - rt__ > 30 && now__ > 240 && now__ < 520) {
                int k__;

                rt__ = now__;
                fprintf(stderr, "[r8] PCRING @%lldms:\n", (long long)now__);
                for (k__ = 16; k__ >= 1; k__--) {
                    fprintf(stderr, "   -%02d 0x%08x\n", k__,
                            r8_pcring[(r8_pcri - k__) & (R8_PCRING_N - 1)]);
                }
            }
            /* dump chuoi goi ngay truoc khi chuyen sang idle */
            {
                static int idle_hit__;

                if (!idle_hit__ && pc == 0xE0276478ULL) {
                    int k__;

                    idle_hit__ = 1;
                    fprintf(stderr, "[r8] IDLEJUMP @%lldms (48 PC truoc):\n",
                            (long long)now__);
                    for (k__ = 48; k__ >= 1; k__--) {
                        fprintf(stderr, "   -%02d 0x%08x\n", k__,
                                r8_pcring[(r8_pcri - k__) & (R8_PCRING_N - 1)]);
                    }
                }
            }
        }
        {
            /* PATCH_ON_ENTRY: firmware relocate code vao 0xE0100000 luc boot.
             * Va ngay khi PC vua vao vung do -> patch con hieu luc. */
            static int poe__;

            if (getenv("R8_PATCH_ON_ENTRY") && !poe__ &&
                pc >= 0xE0100000ULL && pc < 0xE0101000ULL) {
                uint16_t bl__[2] = { 0xF159u, 0xFA1Fu };
                const char *tg__ = getenv("R8_POE_TARGET");

                if (tg__ && tg__[0] == '4') {          /* handler 0xE083C4A0 */
                    bl__[0] = 0xF33Bu; bl__[1] = 0xF79Du;
                } else if (tg__ && tg__[0] == '2') {   /* func 0xE083C250 */
                    bl__[0] = 0xF33Bu; bl__[1] = 0xF675u;
                }
                uint16_t rb__[2] = { 0, 0 };

                poe__ = 1;
                /* PRIOFIX: GUI creator truyen prio = sl = 0 -> task_create assert.
                 * Vá 'mov r1, sl' (0x211E thay 0x46CA?) tai 0xE04747CA. */
                if (getenv("R8_PRIOFIX")) {
                    uint16_t pf__ = 0x211Eu;   /* movs r1,#0x1E */
                    uint16_t rb2__ = 0;

                    cpu_physical_memory_write(0xE04747CA, &pf__, 2);
                    cpu_physical_memory_read(0xE04747CA, &rb2__, 2);
                    fprintf(stderr,
                        "[r8] PRIOFIX 0xE04747CA -> 0x%04X (%s)\n",
                        rb2__, rb2__ == pf__ ? "OK" : "FAIL");
                }
                /* seed state cho winsys_init: r6 = 0x00018B2C, check [r6+0x18] */
                {
                    uint32_t sd__ = 0;
                    const char *sv__ = getenv("R8_WINSYS_SEED");

                    if (sv__) {
                        sd__ = (uint32_t)strtoul(sv__, NULL, 0);
                        cpu_physical_memory_write(0x0018B44, &sd__, 4);
                        fprintf(stderr,
                            "[r8] WINSYS_SEED: [0x0018B44] = 0x%08x\n", sd__);
                    }
                }
                if (getenv("R8_TSM_SEED")) {
                    uint32_t tv__ = (uint32_t)strtoul(getenv("R8_TSM_SEED"),
                                                      NULL, 0);
                    cpu_physical_memory_write(0x0001011C, &tv__, 4);
                    fprintf(stderr,
                        "[r8] TSM_SEED: [0x0001011C] = 0x%08x\n", tv__);
                }
                if (getenv("R8_GUI_BOOT")) {
                    static int gb2__;

                    if (!gb2__) {
                        gb2__ = 1;
                        cpu_physical_memory_write(0x0019A000, r8_gb2,
                                                  sizeof(r8_gb2));
                        fprintf(stderr, "[r8] GB2: stub %u byte @0x19A000\n",
                                (unsigned)sizeof(r8_gb2));
                    }
                }
                if (getenv("R8_STUB_GUI")) {
                    /* 22 byte: goi GUI creator (mac dinh 0xE047476A) roi handler */
                    static uint16_t cg__[11] = {
                        0x231Eu, 0x2000u, 0xF374u, 0xF8C4u, 0xF33Bu, 0xF799u,
                        0x2500u, 0xF88Du, 0x5000u, 0xF000u, 0xB803u
                    };
                    const char *gt__ = getenv("R8_GUI_TARGET");

                    if (gt__) {
                        /* tinh lai BL tai 0xE0100566 tro toi dich tuy chon */
                        uint32_t tgt__ = (uint32_t)strtoul(gt__, NULL, 0);
                        int32_t off__ = (int32_t)(tgt__ - 0xE0100566u - 4u);
                        uint32_t S__ = (off__ >> 24) & 1;
                        uint32_t I1__ = (off__ >> 23) & 1;
                        uint32_t I2__ = (off__ >> 22) & 1;
                        uint32_t im10__ = (off__ >> 12) & 0x3FF;
                        uint32_t im11__ = (off__ >> 1) & 0x7FF;

                        cg__[2] = (uint16_t)(0xF000u | (S__ << 10) | im10__);
                        cg__[3] = (uint16_t)(0xD000u |
                                             ((~(I1__ ^ S__) & 1) << 13) |
                                             ((~(I2__ ^ S__) & 1) << 11) | im11__);
                        fprintf(stderr, "[r8] STUB_GUI target=0x%08x "
                                        "BL=%04X %04X\n",
                                tgt__, cg__[2], cg__[3]);
                    }

                    cpu_physical_memory_write(0xE0100562, cg__, sizeof(cg__));
                    fprintf(stderr,
                        "[r8] STUB_GUI: goi GUI creator + handler\n");
                } else if (getenv("R8_STUB_WS")) {
                    static const uint16_t cw__[11] = {
                        0x200Du, 0x2101u, 0xF13Bu, 0xFCFDu, 0xF33Bu, 0xF799u,
                        0x2500u, 0xF88Du, 0x5000u, 0xF000u, 0xB803u
                    };

                    cpu_physical_memory_write(0xE0100562, cw__, sizeof(cw__));
                    fprintf(stderr,
                        "[r8] STUB_WS: 22 byte @0xE0100562 "
                        "(TSM + handler + ve 0xE010057E)\n");
                } else {
                    cpu_physical_memory_write(0xE0100562, bl__, 4);
                }
                cpu_physical_memory_read(0xE0100562, rb__, 4);
                tb_flush(qemu_get_cpu(0));
                fprintf(stderr,
                    "[r8] PATCH_ON_ENTRY: pc=0x%08x -> 0xE0100562 = "
                    "0x%04X 0x%04X (%s)\n",
                    (unsigned)pc, rb__[0], rb__[1],
                    (rb__[0] == bl__[0] && rb__[1] == bl__[1]) ? "OK" : "FAIL");
            }
        }
        {
            /* ASRT2_PROBE: debug_assert THAT o 0xE084C5FC (khong phai 0xE086C5FC) */
            static int a2__;

            if (pc == 0xE084C5FCULL && a2__ < 12) {
                char f__[64] = { 0 };
                char m__[64] = { 0 };
                uint32_t pa__ = env->regs[0], pb__ = env->regs[1];
                uint32_t pc__ = env->regs[2];

                if (pa__ > 0xE0000000u && pa__ < 0xE4000000u) {
                    cpu_physical_memory_read(pa__, f__, 63);
                }
                if (pc__ > 0xE0000000u && pc__ < 0xE4000000u) {
                    cpu_physical_memory_read(pc__, m__, 63);
                }
                a2__++;
                fprintf(stderr,
                    "[r8] ASRT2#%d r0=0x%08x r1=0x%08x r2=0x%08x r3=0x%08x "
                    "lr=0x%08x s0='%s' s2='%s'\n",
                    a2__, pa__, pb__, pc__, (unsigned)env->regs[3],
                    (unsigned)env->regs[14], f__, m__);
            }
        }
        {
            /* MALLOCPROBE: 0xE055E5C0 - dem so lan goi + bao gio tra 0 */
            static int mp__;

            if (pc == 0xE055E5C0ULL && getenv("R8_MALLOCPROBE") && mp__ < 10) {
                mp__++;
                fprintf(stderr,
                    "[r8] MALLOC#%d size=0x%08x lr=0x%08x\n",
                    mp__, (unsigned)env->regs[0], (unsigned)env->regs[14]);
            }
        }
        {
            /* TCFIX: task_create thieu tham so thu 5 -> gan ten task */
            if (getenv("R8_TCFIX") && pc == 0xE086BF26ULL) {
                uint32_t sp__ = env->regs[13];
                uint32_t a5__ = 0;

                cpu_physical_memory_read(sp__ + 32, &a5__, 4);
                if (a5__ == 0) {
                    uint32_t nm__ = env->regs[0];

                    cpu_physical_memory_write(sp__ + 32, &nm__, 4);
                    fprintf(stderr,
                        "[r8] TCFIX: arg5 0 -> 0x%08x\n", nm__);
                }
            }
        }
        {
            /* TCLIM: tham so r4 cua 0xE04BF440 + gioi han [0xE04BF820] */
            if (getenv("R8_TCLIM") && pc == 0xE04BF440ULL) {
                static int lm__;

                if (lm__ < 12) {
                    uint32_t sp__ = env->regs[13];
                    uint32_t r4__ = 0, lim_p__ = 0, lim__ = 0;

                    lm__++;
                    cpu_physical_memory_read(sp__ + 4, &r4__, 4);
                    cpu_physical_memory_read(0xE04BF820ULL, &lim_p__, 4);
                    cpu_physical_memory_read(lim_p__, &lim__, 4);
                    fprintf(stderr,
                        "[r8] TCLIM #%d r4=0x%08x lim_ptr=0x%08x lim=0x%08x "
                        "r1=0x%08x r3=0x%08x lr=0x%08x\n",
                        lm__, r4__, lim_p__, lim__,
                        (unsigned)env->regs[1], (unsigned)env->regs[3],
                        (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* TCHIT: ai nhay toi khoi assert 0xE086BF94 */
            if (getenv("R8_TCHIT") && pc == 0xE086BF94ULL) {
                static int hit__;

                if (hit__ < 12) {
                    uint32_t sp__ = env->regs[13];
                    uint32_t s0__ = 0, s1__ = 0;

                    hit__++;
                    cpu_physical_memory_read(sp__, &s0__, 4);
                    cpu_physical_memory_read(sp__ + 4, &s1__, 4);
                    fprintf(stderr,
                        "[r8] TCHIT #%d lr=0x%08x r0=0x%08x r4=0x%08x "
                        "sp=0x%08x stk=%08x,%08x\n",
                        hit__, (unsigned)env->regs[14], (unsigned)env->regs[0],
                        (unsigned)env->regs[4], sp__, s0__, s1__);
                }
            }
        }
        {
            /* TCBEQ: gia tri r0 ngay truoc nhanh assert cua task_create */
            if (getenv("R8_TCBEQ") && pc == 0xE086BF88ULL) {
                static int bq__;

                if (bq__ < 12) {
                    bq__++;
                    fprintf(stderr,
                        "[r8] TCBEQ #%d r0=0x%08x r4=0x%08x lr=0x%08x\n",
                        bq__, (unsigned)env->regs[0], (unsigned)env->regs[4],
                        (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* TCREAL: ham tao task that 0xE011A4CC + gia tri tra ve */
            if (getenv("R8_TCREAL")) {
                if (pc == 0xE011A4CCULL) {
                    static int rc__;

                    if (rc__ < 24) {
                        uint32_t sp__ = env->regs[13];
                        uint32_t a0__ = 0, a1__ = 0, a2__ = 0, a3__ = 0;

                        rc__++;
                        cpu_physical_memory_read(sp__, &a0__, 4);
                        cpu_physical_memory_read(sp__ + 4, &a1__, 4);
                        cpu_physical_memory_read(sp__ + 8, &a2__, 4);
                        cpu_physical_memory_read(sp__ + 12, &a3__, 4);
                        fprintf(stderr,
                            "[r8] TCREAL in #%d r0=0x%08x r1=0x%08x "
                            "r2=0x%08x r3=0x%08x stk=%08x,%08x,%08x,%08x "
                            "lr=0x%08x\n",
                            rc__, (unsigned)env->regs[0], (unsigned)env->regs[1],
                            (unsigned)env->regs[2], (unsigned)env->regs[3],
                            a0__, a1__, a2__, a3__, (unsigned)env->regs[14]);
                    }
                }
                if (pc == 0xE04BF4B2ULL) {
                    static int rr__;

                    if (rr__ < 24) {
                        uint32_t id__ = 0;

                        rr__++;
                        cpu_physical_memory_read(env->regs[0] + 0x40, &id__, 4);
                        fprintf(stderr,
                            "[r8] TCREAL ret #%d r0=0x%08x id=0x%08x\n",
                            rr__, (unsigned)env->regs[0], id__);
                    }
                }
            }
        }
        {
            /* TCRANGE: 0xE04BF440 roi vao nhanh nao truoc khi tra -1 */
            if (getenv("R8_TCRANGE") && pc >= 0xE04BF47AULL &&
                pc < 0xE04BF560ULL) {
                static int tr__;

                if (tr__ < 40) {
                    tr__++;
                    fprintf(stderr,
                        "[r8] TCRANGE pc=0x%08x r0=0x%08x r4=0x%08x "
                        "r6=0x%08x r1=0x%08x\n",
                        (unsigned)pc, (unsigned)env->regs[0],
                        (unsigned)env->regs[4], (unsigned)env->regs[6],
                        (unsigned)env->regs[1]);
                }
            }
        }
        {
            if (getenv("R8_TC3") && pc == 0xE04BF440ULL) {
                static int t3__;

                if (t3__ < 8) {
                    uint32_t sp__ = env->regs[13];
                    uint32_t s0__ = 0, s1__ = 0, s2__ = 0;

                    t3__++;
                    cpu_physical_memory_read(sp__ + 4, &s0__, 4);
                    cpu_physical_memory_read(sp__ + 8, &s1__, 4);
                    cpu_physical_memory_read(sp__ + 12, &s2__, 4);
                    fprintf(stderr,
                        "[r8] TC3 #%d lr=0x%08x r0=0x%08x r1=0x%08x "
                        "r2=0x%08x r3=0x%08x args=%08x,%08x,%08x\n",
                        t3__, (unsigned)env->regs[14], (unsigned)env->regs[0],
                        (unsigned)env->regs[1], (unsigned)env->regs[2],
                        (unsigned)env->regs[3], s0__, s1__, s2__);
                }
            }
        }
        {
            /* ASRTLR: ai goi debug_assert + tham so */
            static int al__;

            if (pc == 0xE086C6BCULL && al__ < 8) {
                uint32_t sp__ = env->regs[13];
                uint32_t a0__ = 0, a1__ = 0, a2__ = 0;

                al__++;
                cpu_physical_memory_read(sp__, &a0__, 4);
                cpu_physical_memory_read(sp__ + 4, &a1__, 4);
                cpu_physical_memory_read(sp__ + 8, &a2__, 4);
                fprintf(stderr,
                    "[r8] ASRTLR #%d lr=0x%08x r0=0x%08x r1=0x%08x r2=0x%08x "
                    "r3=0x%08x sp=0x%08x [sp]=0x%08x,0x%08x,0x%08x\n",
                    al__, (unsigned)env->regs[14], (unsigned)env->regs[0],
                    (unsigned)env->regs[1], (unsigned)env->regs[2],
                    (unsigned)env->regs[3], sp__, a0__, a1__, a2__);
            }
        }
        {
            /* TCREATE_ARGS: tham so cua ham tao task 0xE04BF440 */
            static int ta__;

            if (pc == 0xE04BF440ULL && getenv("R8_TCARGS2") && ta__ < 6) {
                uint32_t sp__ = env->regs[13];
                uint32_t w0__ = 0, w1__ = 0, w2__ = 0, w3__ = 0;

                ta__++;
                cpu_physical_memory_read(sp__, &w0__, 4);
                cpu_physical_memory_read(sp__ + 4, &w1__, 4);
                cpu_physical_memory_read(sp__ + 8, &w2__, 4);
                cpu_physical_memory_read(sp__ + 12, &w3__, 4);
                fprintf(stderr,
                    "[r8] TCARGS2 #%d r0=0x%08x r1=0x%08x r2=0x%08x r3=0x%08x "
                    "stk=0x%08x,0x%08x,0x%08x,0x%08x lr=0x%08x\n",
                    ta__, (unsigned)env->regs[0], (unsigned)env->regs[1],
                    (unsigned)env->regs[2], (unsigned)env->regs[3],
                    w0__, w1__, w2__, w3__, (unsigned)env->regs[14]);
            }
        }
        {
            /* POOLDBG: trang thai pool truoc khi cap phat */
            static int pd__;

            if (pc == 0xE0140354ULL && getenv("R8_POOLDBG") && pd__ < 10) {
                uint32_t pool__ = env->regs[0];
                uint32_t b__[20];
                int k__;

                pd__++;
                cpu_physical_memory_read(pool__, b__, sizeof(b__));
                fprintf(stderr,
                    "[r8] POOLDBG #%d size=0x%x pool=0x%08x "
                    "+18=0x%x +1c=0x%x +10=0x%x +14=0x%x +20=0x%x\n",
                    pd__, (unsigned)env->regs[1], pool__,
                    b__[6], b__[7], b__[4], b__[5], b__[8]);
                fprintf(stderr, "[r8] POOLDBG   lists:");
                for (k__ = 9; k__ < 19; k__++) {
                    fprintf(stderr, " %x", b__[k__]);
                }
                fprintf(stderr, "\n");
            }
        }
        {
            /* RSCPROBE: firmware co goi RscMgr alloc khong */
            static int rp__[4];
            static const uint64_t ra__[4] = {
                0xE0A3C888ULL, 0xE0A3C8BAULL, 0xE0140354ULL, 0xE055E5C0ULL
            };
            static const char *rn__[4] = {
                "AllocMemRes", "AllocContigMemRes", "pool_alloc", "malloc"
            };
            int ri__;

            for (ri__ = 0; ri__ < 4; ri__++) {
                if (pc == ra__[ri__]) {
                    rp__[ri__]++;
                    if (rp__[ri__] <= 6) {
                        fprintf(stderr,
                            "[r8] RSC %s #%d r0=0x%08x r1=0x%08x r2=0x%08x "
                            "r3=0x%08x lr=0x%08x\n",
                            rn__[ri__], rp__[ri__],
                            (unsigned)env->regs[0], (unsigned)env->regs[1],
                            (unsigned)env->regs[2], (unsigned)env->regs[3],
                            (unsigned)env->regs[14]);
                    }
                }
            }
        }
        {
            /* FIOCNT: dem cac ham FIO + _load_fonts */
            static int fc__[6];
            static const uint64_t fa__[6] = {
                0xE08524F8ULL, 0xE0852A60ULL, 0xE0852E4ELL,
                0xE0853A6EULL, 0xE0853D20ULL, 0x001A16E4ULL
            };
            static const char *fn__[6] = {
                "open", "read", "seek", "close", "size", "load_fonts"
            };
            int fi__;

            for (fi__ = 0; fi__ < 6; fi__++) {
                if (pc == fa__[fi__]) {
                    fc__[fi__]++;
                    if (fc__[fi__] <= 4) {
                        fprintf(stderr, "[r8] FIOCNT %s #%d (r0=0x%08x r1=0x%08x r2=0x%08x)\n",
                                fn__[fi__], fc__[fi__],
                                (unsigned)env->regs[0], (unsigned)env->regs[1],
                                (unsigned)env->regs[2]);
                    }
                }
            }
        }
        {
            /* TCASSERT: in tham so ngay tai nhanh assert cua task_create */
            static int ta2__;

            if ((pc == 0xE086BF5CULL || pc == 0xE086BF5EULL) &&
                getenv("R8_TCASSERT") && ta2__ < 8) {
                ta2__++;
                fprintf(stderr,
                    "[r8] TCASSERT pc=0x%08x r0=0x%08x r1=0x%08x r2=0x%08x "
                    "r3=0x%08x r4=0x%08x r6=0x%08x lr=0x%08x\n",
                    (unsigned)pc, (unsigned)env->regs[0],
                    (unsigned)env->regs[1], (unsigned)env->regs[2],
                    (unsigned)env->regs[3], (unsigned)env->regs[4],
                    (unsigned)env->regs[6], (unsigned)env->regs[14]);
            }
        }
        {
            /* R8_QS_NOP: bien queue_send thanh "return 0" de test cac init
             * can queue ma model chua tao. */
            if (getenv("R8_QS_NOP") && pc == 0xE083F5AEULL) {
                static int qn__;

                if (!qn__) {
                    static const uint8_t nop__[4] = { 0x00, 0x20, 0x70, 0x47 };

                    qn__ = 1;
                    cpu_physical_memory_write(0xE083F5AEu, nop__, 4);
                    tb_flush(env_cpu(env));
                    fprintf(stderr, "[r8] QS_NOP: queue_send -> return 0\n");
                }
            }
        }
        {
            /* SEMLOG: ai goi take/give semaphore voi handle nao */
            if (getenv("R8_SEMLOG") &&
                (pc == 0xE086C40CULL || pc == 0xE086C496ULL)) {
                static int sm__;

                if (sm__ < 20) {
                    sm__++;
                    uint32_t up__ = 0;

                    cpu_physical_memory_read(env->regs[13] + 12, &up__, 4);
                    fprintf(stderr,
                        "[r8] SEMLOG %s sem=0x%08x lr=0x%08x caller=0x%08x\n",
                        (pc == 0xE086C40CULL) ? "take" : "give",
                        (unsigned)env->regs[0], (unsigned)env->regs[14],
                        up__);
                }
            }
        }
        {
            /* QSL2: log cac call vao 0xE083EC78 (queue op) */
            if (getenv("R8_QSL2") && pc == 0xE083EC78ULL) {
                static int q2__;

                if (q2__ < 20) {
                    q2__++;
                    fprintf(stderr,
                        "[r8] QSL2 q=0x%08x msg=0x%08x r2=0x%08x lr=0x%08x\n",
                        (unsigned)env->regs[0], (unsigned)env->regs[1],
                        (unsigned)env->regs[2], (unsigned)env->regs[14]);
                }
            }
        }
        {
        }
        {
        }
        {
        }
        {
        }
        {
        }
        {
        }
        {
        }
        {
            /* R8_BOOTREASON: tren phan cung that, RPC 0xDFFC77A6 doc boot
             * reason tu flash va tra 0. Trong model buoc doc flash that bai
             * nen no tra 1 -> Main::Startup.c thay r5 = 0 va bo qua toan bo
             * boot sequence. Emulate ket qua thanh cong: ep r0 = 0 va ghi
             * reason 0x20 vao out pointer. */
            if (getenv("R8_BOOTREASON") && pc == 0xE0104804ULL &&
                env->regs[0] != 0) {
                static int br__;

                if (br__ < 4) {
                    br__++;
                    fprintf(stderr,
                        "[r8] BOOTREASON: RPC tra 0x%08x -> ep 0, reason 0x20\n",
                        (unsigned)env->regs[0]);
                }
                env->regs[0] = 0;
                {
                    uint16_t rsn__ = 0x20;

                    cpu_physical_memory_write(env->regs[13], &rsn__, 2);
                }
            }
        }
        {
            if (getenv("R8_BRLOG") && pc == 0xE0104804ULL) {
                uint16_t r__ = 0;

                cpu_physical_memory_read(env->regs[13], &r__, 2);
                fprintf(stderr,
                    "[r8] BRLOG r0=0x%08x [sp]=0x%04x sp=0x%08x\n",
                    (unsigned)env->regs[0], r__, (unsigned)env->regs[13]);
            }
        }
        {
            /* PROPSCAN: ham nao trong module prop duoc chay luc boot */
            if (getenv("R8_PROPSCAN") &&
                pc >= 0xE085A000ULL && pc < 0xE085C000ULL) {
                static int ps__;

                if (ps__ < 25) {
                    ps__++;
                    fprintf(stderr, "[r8] PROPSCAN pc=0x%08x lr=0x%08x\n",
                            (unsigned)pc, (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* W4C0C: theo doi thay doi tai prop mgr global 0x4C0C */
            if (getenv("R8_WATCH_4C0C")) {
                static uint32_t w__;
                static uint32_t a__;
                uint32_t v__ = 0;

                if (!a__) {
                    const char *as__ = getenv("R8_WATCH_ADDR");

                    a__ = as__ ? (uint32_t)strtoul(as__, NULL, 0) : 0x00004C0Cu;
                }
                cpu_physical_memory_read(a__, &v__, 4);
                if (v__ != w__) {
                    fprintf(stderr,
                        "[r8] WATCH 0x%08x -> 0x%08x (pc=0x%08x lr=0x%08x)\n",
                        (unsigned)w__, (unsigned)v__, (unsigned)pc,
                        (unsigned)env->regs[14]);
                    w__ = v__;
                }
            }
        }
        {
            /* R8_SKIP_GRAPHICS: patch GRAPHICS init -> return 0 de di tiep */
            if (getenv("R8_SKIP_GRAPHICS") && pc == 0xE0407D70ULL) {
                static int sg__;

                if (!sg__) {
                    static const uint8_t nop2__[4] = { 0x00, 0xBF, 0x00, 0xBF };

                    sg__ = 1;
                    /* chi nop 2 call Graphics (0xE07EEEEC, 0xE07F1106) */
                    cpu_physical_memory_write(0xE0407D80u, nop2__, 4);
                    cpu_physical_memory_write(0xE0407D84u, nop2__, 4);
                    /* bl 0xE0B474C0 (TOMgr) -> nop khi R8_SKIP_TOMGR */
                    if (getenv("R8_SKIP_TOMGR")) {
                        cpu_physical_memory_write(0xE0407DAEu, nop2__, 4);
                    }
                    tb_flush(env_cpu(env));
                    fprintf(stderr,
                        "[r8] SKIP_GRAPHICS: nop 3 call site trong MainFrame init\n");
                }
            }
        }
        {
            /* R8_TCPRIO_FIX: task_create voi prio==0 (bang uu tien chua init)
             * -> ep prio hop le de task duoc tao. */
            if (getenv("R8_TCPRIO_FIX") && pc == 0xE086BF26ULL &&
                env->regs[1] == 0) {
                static int tp__;

                if (tp__ < 10) {
                    char tn__[32] = {0};

                    cpu_physical_memory_read((hwaddr)env->regs[0], tn__, 31);
                    tp__++;
                    fprintf(stderr,
                        "[r8] TCPRIO_FIX: '%s' prio=0 -> 0x10 (stack=0x%x entry=0x%x)\n",
                        tn__, (unsigned)env->regs[2], (unsigned)env->regs[3]);
                }
                env->regs[1] = 0x10;
            }
        }
        {
            /* QSLOG: ai goi queue_send (0xE083F5AE) va voi handle nao */
            if (getenv("R8_QSLOG") && pc == 0xE083F5AEULL) {
                static int qs__;

                if (qs__ < 25) {
                    qs__++;
                    fprintf(stderr,
                        "[r8] QSLOG queue=0x%08x msg=0x%08x lr=0x%08x\n",
                        (unsigned)env->regs[0], (unsigned)env->regs[1],
                        (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* R8_SKIP_AKASHI: TaskMain quet vo han chuoi "akashimorino" tai
             * 0xE0100564..0xE0100580. Ep r4=0 tai dau vong de thoat. */
            if (getenv("R8_SKIP_AKASHI") && pc == 0xE010055CULL) {
                static int sa__;

                if (!sa__) {
                    sa__ = 1;
                    fprintf(stderr, "[r8] SKIP_AKASHI: ep r4=0 de thoat vong quet\n");
                }
                env->regs[4] = 0;
            }
        }
        {
            /* SRDUMP: xem startup-reason check doc gi trong RAM 0x00088xxx */
            if (getenv("R8_SRDUMP") &&
                (pc == 0xE01047F6ULL || pc == 0x00088778ULL ||
                 pc == 0x0008885AULL || pc == 0xE0A2A4ACULL)) {
                static int sd__;

                if (sd__ < 20) {
                    uint32_t w__[4] = {0};

                    cpu_physical_memory_read(0x00088918u, w__, 16);
                    sd__++;
                    fprintf(stderr,
                        "[r8] SRDUMP pc=0x%08x r0=0x%08x r1=0x%08x r2=0x%08x "
                        "[0x88918]=%08x %08x %08x %08x\n",
                        (unsigned)pc, (unsigned)env->regs[0],
                        (unsigned)env->regs[1], (unsigned)env->regs[2],
                        w__[0], w__[1], w__[2], w__[3]);
                }
            }
        }
        {
            /* TCRAW: xac nhan call site 0xE0100C8E co thuc su goi task_create */
            if (getenv("R8_TCRAW") &&
                ((pc >= 0xE0100C80ULL && pc <= 0xE0100C9AULL) ||
                 pc == 0xE086BF26ULL)) {
                static int tr__;

                if (tr__ < 12) {
                    tr__++;
                    fprintf(stderr,
                        "[r8] TCRAW pc=0x%08x r0=0x%08x r1=0x%08x r3=0x%08x lr=0x%08x\n",
                        (unsigned)pc, (unsigned)env->regs[0],
                        (unsigned)env->regs[1], (unsigned)env->regs[3],
                        (unsigned)env->regs[14]);
                }
            }
        }
        {
            /* TCARGS: in tham so task_create truoc khi vao */
            static int ta__;

            if (pc == 0xE086BF26ULL && getenv("R8_TCARGS") && ta__ < 8) {
                uint32_t st__ = 0;
                char tn__[40] = {0};

                cpu_physical_memory_read((hwaddr)env->regs[0], tn__, 39);
                cpu_physical_memory_read(env->regs[13] + 32, &st__, 4);
                (void)tn__;
                ta__++;
                fprintf(stderr,
                    "[r8] TCARGS name=0x%08x prio=0x%08x stack=0x%08x "
                    "entry=0x%08x arg=0x%08x lr=0x%08x name='%s'\n",
                    (unsigned)env->regs[0], (unsigned)env->regs[1],
                    (unsigned)env->regs[2], (unsigned)env->regs[3],
                    st__, (unsigned)env->regs[14], tn__);
            }
        }
        {
            /* ROM1PROBE: firmware co chay code tu ROM1 (0xF0000000) khong */
            static int r1__;

            if (getenv("R8_ROM1PROBE") &&
                pc >= 0xF0000000ULL && pc < 0xF2000000ULL && r1__ < 12) {
                r1__++;
                fprintf(stderr, "[r8] ROM1 pc=0x%08x lr=0x%08x\n",
                        (unsigned)pc, (unsigned)env->regs[14]);
            }
        }
        {
            /* RING2: ghi 512 PC cuoi, dump khi idle da lap lai nhieu lan */
            static uint32_t rg__[512];
            static unsigned ri__;
            static unsigned idle__;
            static int dumped__;

            if (getenv("R8_RING2")) {
                rg__[ri__ & 511] = (uint32_t)pc;
                ri__++;
                if (pc == 0xE0276478ULL) {
                    idle__++;
                    if (idle__ == 200 && !dumped__) {
                        int k__;

                        dumped__ = 1;
                        fprintf(stderr,
                            "[r8] RING2 dump 128 PC truoc idle:\n");
                        for (k__ = 128; k__ >= 1; k__--) {
                            fprintf(stderr, "   -%03d 0x%08x\n", k__,
                                    rg__[(ri__ - k__) & 511]);
                        }
                    }
                }
            }
        }
        {
            /* CHAIN_PROBE: chuoi goi display init co song khong */
            static int ch__[5];
            static const uint64_t ca__[5] = {
                0xE02599A4ULL, 0xE083C28CULL, 0xE083C4A0ULL,
                0xE083C4AEULL, 0xE083C250ULL
            };
            static const char *cn__[5] = {
                "winsys_init", "call1_c28c", "func_c4a0",
                "call2_c4ae", "func_c250"
            };
            int ci__;

            for (ci__ = 0; ci__ < 5; ci__++) {
                if (pc == ca__[ci__] && ch__[ci__] < 3) {
                    ch__[ci__]++;
                    fprintf(stderr, "[r8] CHAIN %s #%d\n",
                            cn__[ci__], ch__[ci__]);
                }
            }
        }
        {
            /* WINSYS_PROBE: display init co duoc chay khong */
            static int w1__, w2__;
            static uint64_t last__;

            if (pc == 0xE0259A34ULL && w1__ < 3) {
                w1__++;
                fprintf(stderr, "[r8] WINSYS 9A34#%d\n", w1__);
            }
            if (pc == 0xE025A32CULL && w2__ < 3) {
                w2__++;
                fprintf(stderr, "[r8] WINSYS A32C#%d\n", w2__);
            }
            (void)last__;
        }
        {
            /* SSCANF_PROBE: 0xE0100562 - xem firmware parse chuoi gi */
            static int sf__;

            if (pc == 0xE0100562ULL && sf__ < 8) {
                uint32_t r0__ = env->regs[0];
                uint32_t sp__ = env->regs[13];
                char s0__[64] = { 0 }, s1__[64] = { 0 };
                uint32_t w0__ = 0, w1__ = 0;

                if (r0__ > 0xE0000000u && r0__ < 0xE4000000u) {
                    cpu_physical_memory_read(r0__, s0__, 63);
                }
                if (sp__ > 0x1000 && sp__ < 0xDF000000u) {
                    cpu_physical_memory_read(sp__, &w0__, 4);
                    cpu_physical_memory_read(sp__ + 4, &w1__, 4);
                    if (w0__ > 0xE0000000u && w0__ < 0xE4000000u) {
                        cpu_physical_memory_read(w0__, s1__, 63);
                    }
                }
                sf__++;
                fprintf(stderr,
                    "[r8] SSCANF#%d r0=0x%08x fmt='%s' [sp]=0x%08x '%s' "
                    "[sp+4]=0x%08x\n",
                    sf__, r0__, s0__, w0__, s1__, w1__);
            }
        }
        {
            /* SPINPROBE: vong cho tai 0xE028A3FA - in dia chi device */
            static int sp__;

            if (pc == 0xE028A3FAULL && sp__ < 6) {
                uint32_t dev__ = 0, val__ = 0;

                dev__ = env->regs[0];
                if (dev__ > 0x1000 && dev__ < 0xDF000000u) {
                    cpu_physical_memory_read(dev__, &val__, 4);
                }
                sp__++;
                fprintf(stderr, "[r8] SPIN dev=0x%08x val=0x%08x r7=0x%08x\n",
                        dev__, val__, (unsigned)env->regs[7]);
            }
        }
        {
            /* STPROBE_V16: start_task 0xE04BF56A - xem CPU affinity + ket qua */
            static int st__;

            if (pc == 0xE04BF56AULL && st__ < 10) {
                st__++;
                fprintf(stderr,
                    "[r8] ST#%d r0=0x%08x r1=0x%08x r2=0x%08x r3=0x%08x "
                    "lr=0x%08x\n",
                    st__, (unsigned)env->regs[0], (unsigned)env->regs[1],
                    (unsigned)env->regs[2], (unsigned)env->regs[3],
                    (unsigned)env->regs[14]);
            }
            if (pc == 0xE04BF56AULL) {
                static uint32_t stk__[4];

                /* luu gia tri vao de in ket qua sau khi return (khong can) */
                (void)stk__;
            }
        }
        {
            /* TCALL_V15: dem TAT CA lan goi task_create 0xE086BF26 */
            static int tc__;

            if (pc == 0xE086BF26ULL) {
                tc__++;
                fprintf(stderr,
                    "[r8] TCALL#%d name=0x%08x prio=0x%08x entry=0x%08x r0=0x%08x\n",
                    tc__, (unsigned)env->regs[1], (unsigned)env->regs[2],
                    (unsigned)env->regs[3], (unsigned)env->regs[0]);
            }
        }
        {
            /* REDRAWTASK_V14: theo doi refresh_yuv_from_rgb_task 0x1A0360..0x1A03A0 */
            static int rt__;

            if (pc >= 0x001A0360ULL && pc < 0x001A03A0ULL && rt__ < 40) {
                rt__++;
                fprintf(stderr, "[r8] RT %02d pc=0x%08x r0=0x%08x\n",
                        rt__, (unsigned)pc, (unsigned)env->regs[0]);
            }
        }
        {
            /* BMPFILL_V13: bat con tro dich cua bmp_fill 0x1A0044 */
            static int bf__;

            if ((pc == 0x001A0044ULL || pc == 0x001A0045ULL) && bf__ < 8) {
                bf__++;
                fprintf(stderr,
                    "[r8] BMPFILL#%d r0=0x%08x r1=0x%08x r2=0x%08x r3=0x%08x "
                    "lr=0x%08x\n",
                    bf__, (unsigned)env->regs[0], (unsigned)env->regs[1],
                    (unsigned)env->regs[2], (unsigned)env->regs[3],
                    (unsigned)env->regs[14]);
            }
        }
        {
            /* HWLOOP_V12: in PC trong my_big_init_task 0x1AE0A4..0x1AE1C4 */
            static int hw__;

            if (pc >= 0x001AE050ULL && pc < 0x001AE1C4ULL && hw__ < 80) {
                hw__++;
                fprintf(stderr, "[r8] HW %02d pc=0x%08x r0=0x%08x\n",
                        hw__, (unsigned)pc, (unsigned)env->regs[0]);
            }
        }
        {
            /* HELLOTRACE_V11: theo doi my_big_init_task -> init_bmp_indexed -> hello_world */
            static int ht__[8];
            static const uint64_t ha__[8] = {
                0x001ADFECULL, 0x001AE050ULL, 0x001AE0A4ULL,
                0x001A0044ULL, 0x0019FF68ULL, 0x001AE1C4ULL,
                0x001A13B4ULL, 0x001A1030ULL
            };
            static const char *hn__[8] = {
                "my_big_init_task", "init_bmp_indexed", "hello_world_loop",
                "bmp_fill", "bmp_printf", "my_big_init_end",
                "rbf_draw_string", "bmp_fill2"
            };
            int i__;

            for (i__ = 0; i__ < 8; i__++) {
                if (pc == ha__[i__] && ht__[i__] < 3) {
                    ht__[i__]++;
                    fprintf(stderr, "[r8] HELLO %s#%d pc=0x%08x\n",
                            hn__[i__], ht__[i__], (unsigned)pc);
                }
            }
        }
        {
            /* MLENTRY_V10: bat su kien task MOI + vung 0x1ADFxx */
            static long ml__;
            static int tn__;

            if (pc == 0x001ADFECULL || pc == 0x001ADFEEULL) {
                ml__++;
                if (ml__ == 1 || ml__ % 200 == 0) {
                    fprintf(stderr, "[r8] MLENTRY: %ld lan\n", ml__);
                }
            }
            (void)tn__;
        }
        {
            /* LRPROBE_V9: xem 0x19F01C..0x19F020 co duoc THUC THI khong */
            static int lp__;

            if (pc >= 0x19F010ULL && pc <= 0x19F02FULL && lp__ < 10) {
                lp__++;
                fprintf(stderr, "[r8] LRPROBE pc=0x%08x lr=0x%08x\n",
                        (unsigned)pc, (unsigned)env->regs[14]);
            }
        }
        {
            /* KT483PROBE_V8 */
            static int kt__;

            if (pc == 0xE086C0DEULL && kt__ < 2) {
                uint32_t sp__ = (uint32_t)env->regs[13];
                int i__;

                kt__++;
                fprintf(stderr,
                    "[r8] KT483 r0=0x%08x r1=0x%08x r2=0x%08x r3=0x%08x "
                    "lr=0x%08x sp=0x%08x\n",
                    (unsigned)env->regs[0], (unsigned)env->regs[1],
                    (unsigned)env->regs[2], (unsigned)env->regs[3],
                    (unsigned)env->regs[14], sp__);
                for (i__ = 0; i__ < 8; i__++) {
                    uint32_t w__ = 0;

                    cpu_physical_memory_read(sp__ + i__ * 4, &w__, 4);
                    fprintf(stderr, "[r8]   kt sp+%02d = 0x%08x\n",
                            i__ * 4, w__);
                }
            }
        }
        {
            /* TABPROBE_V6 */
            static int tb__;

            if (pc == 0xE05F68AEULL && tb__ < 3) {
                uint32_t base__ = 0, w0__ = 0, w1__ = 0, w2__ = 0;

                tb__++;
                cpu_physical_memory_read(0x482C, &base__, 4);
                if (base__ >= 0x1000 && base__ < 0xDF000000u) {
                    cpu_physical_memory_read(base__, &w0__, 4);
                    cpu_physical_memory_read(base__ + 4, &w1__, 4);
                    cpu_physical_memory_read(base__ + 8, &w2__, 4);
                }
                fprintf(stderr,
                    "[r8] TAB [0x482C]=0x%08x  [0]=0x%08x [4]=0x%08x [8]=0x%08x\n",
                    base__, w0__, w1__, w2__);
            }
        }
        {
            /* KQBRANCH_V5 */
            static int kb__;

            if (pc == 0xE083F5B6ULL && kb__ < 3) {
                uint32_t sp__ = (uint32_t)env->regs[13];
                int i__;

                kb__++;
                fprintf(stderr,
                    "[r8] KQB r0=0x%08x r1=0x%08x lr=0x%08x sp=0x%08x\n",
                    (unsigned)env->regs[0], (unsigned)env->regs[1],
                    (unsigned)env->regs[14], sp__);
                {
                    /* KQB_TAB_V7: doc cac field struct LEDDrv 0x4804 */
                    uint32_t f00__ = 0, f28__ = 0, f2c__ = 0, w0__ = 0;

                    cpu_physical_memory_read(0x4804, &f00__, 4);
                    cpu_physical_memory_read(0x482C, &f28__, 4);
                    cpu_physical_memory_read(0x4830, &f2c__, 4);
                    if (f28__ >= 0x1000 && f28__ < 0xDF000000u) {
                        cpu_physical_memory_read(f28__, &w0__, 4);
                    }
                    fprintf(stderr,
                        "[r8] KQTAB [0x4804]=0x%08x [0x482C]=0x%08x [0x4830]=0x%08x tab[0]=0x%08x\n",
                        f00__, f28__, f2c__, w0__);
                }
                for (i__ = 0; i__ < 8; i__++) {
                    uint32_t w__ = 0;

                    cpu_physical_memory_read(sp__ + i__ * 4, &w__, 4);
                    fprintf(stderr, "[r8]   kb sp+%02d = 0x%08x\n", i__ * 4, w__);
                }
            }
        }
        {
            /* KQPROBE_V4 */
            static int kq__;

            if ((pc == 0xE083F5AEULL) && kq__ < 4) {
                uint32_t sp__ = (uint32_t)env->regs[13];
                int i__;

                kq__++;
                fprintf(stderr, "[r8] KQ r0=0x%08x r1=0x%08x lr=0x%08x sp=0x%08x\n",
                        (unsigned)env->regs[0], (unsigned)env->regs[1],
                        (unsigned)env->regs[14], sp__);
                for (i__ = 0; i__ < 8; i__++) {
                    uint32_t w__ = 0;

                    cpu_physical_memory_read(sp__ + i__ * 4, &w__, 4);
                    fprintf(stderr, "[r8]   kq sp+%02d = 0x%08x\n", i__ * 4, w__);
                }
            }
        }
        {
            /* ACQRET_PROBE_V3 */
            static int ar__;

            if ((pc == 0xE086A5BCULL || pc == 0xE086A5BEULL) && ar__ < 12) {
                ar__++;
                fprintf(stderr, "[r8] ACQRET ret=0x%08x\n",
                        (unsigned)env->regs[0]);
            }
            if ((pc == 0xE086A5BEULL) && ar__ < 12) {
                fprintf(stderr, "[r8] RELRET ret=0x%08x\n",
                        (unsigned)env->regs[0]);
            }
        }
        {
            /* RLCALL_PROBE_V2 */
            static int rl2__;

            if ((pc == 0xE086A558ULL || pc == 0xE086A58EULL) && rl2__ < 12) {
                uint32_t lk__ = 0, ct__ = 0, cur__ = 0, own__ = 0;

                rl2__++;
                cpu_physical_memory_read(0x100C, &lk__, 4);
                cpu_physical_memory_read(0x1028, &cur__, 4);
                cpu_physical_memory_read(0x4498, &ct__, 4);
                cpu_physical_memory_read(0x03200010, &own__, 4);
                fprintf(stderr,
                    "[r8] RLCALL %s id=0x%08x lock=%u cur=0x%08x cnt=%u own=0x%08x\n",
                    pc == 0xE086A558ULL ? "REL" : "ACQ",
                    (unsigned)env->regs[0], lk__, cur__, ct__, own__);
            }
        }
        {
            static int k2__;

            if (pc == 0xE083ECE0ULL && k2__ < 2) {
                uint32_t lock__ = 0;

                k2__++;
                cpu_physical_memory_read(0x100C, &lock__, 4);
                fprintf(stderr,
                    "[r8] K215 r0=0x%08x r4=0x%08x r5=0x%08x [0x100C]=0x%08x\n",
                    (unsigned)env->regs[0], (unsigned)env->regs[4],
                    (unsigned)env->regs[5], lock__);
            }
        }
        {
            static int kd__;

            if (pc == 0xE083ECB0ULL && kd__ < 2) {
                uint32_t sp__ = (uint32_t)env->regs[13];
                int i__;

                kd__++;
                fprintf(stderr,
                    "[r8] KRLDUMP r4=0x%08x r5=0x%08x lr=0x%08x sp=0x%08x\n",
                    (unsigned)env->regs[4], (unsigned)env->regs[5],
                    (unsigned)env->regs[14], sp__);
                for (i__ = 0; i__ < 10; i__++) {
                    uint32_t w__ = 0;

                    cpu_physical_memory_read(sp__ + i__ * 4, &w__, 4);
                    fprintf(stderr, "[r8]   sp+%02d = 0x%08x\n",
                            i__ * 4, w__);
                }
            }
        }
        {
            static long h27__;

            if (pc == 0xE013FF74ULL || pc == 0xE013FF75ULL) {
                h27__++;
                if (h27__ == 1 || h27__ % 20 == 0) {
                    fprintf(stderr, "[r8] H27: %ld lan\n", h27__);
                }
            }
        }
        {
            static int isr__;

            if (isr__ < 12 &&
                (pc == 0xE01F6C84ULL || pc == 0xE01F6C85ULL)) {
                isr__++;
                fprintf(stderr, "[r8] ISR6C84#%d r0=0x%08x\n",
                        isr__, (unsigned)env->regs[0]);
            }
            if (pc == 0xE01F6C84ULL) {
                static long isrcnt__;

                isrcnt__++;
                if (isrcnt__ % 200 == 0) {
                    fprintf(stderr, "[r8] ISRC: %ld\n", isrcnt__);
                }
            }
        }
        {
            static int c1__;

            if (c1__ < 10 && (pc == 0xE084C1CAULL || pc == 0xE084C1CBULL)) {
                c1__++;
                fprintf(stderr, "[r8] C1CA#%d r0=0x%08x r1=0x%08x r2=0x%08x\n",
                        c1__, (unsigned)env->regs[0], (unsigned)env->regs[1],
                        (unsigned)env->regs[2]);
            }
        }
        {
            static int st__;

            /* SEMTAKE: take_semaphore 0xE086C40C - neu init_task wait thi se thay */
            if (st__ < 20 && (pc == 0xE086C40CULL || pc == 0xE086C40DULL)) {
                st__++;
                fprintf(stderr, "[r8] SEMTAKE#%d sem=0x%08x r1=0x%08x\n",
                        st__, (unsigned)env->regs[0], (unsigned)env->regs[1]);
            }
        }
        {
            static int pl__;

            /* PCLIST: in PC trong init_task tail 0xE01007F4..0xE0100C00 */
            if (pl__ < 200 && pc >= 0xE0100000ULL && pc < 0xE0104000ULL) {
                pl__++;
                fprintf(stderr, "[r8] PCLIST#%d 0x%08x\n", pl__, (unsigned)pc);
            }
        }
        {
            static long long ic__;
            static int64_t it__;

            /* INITCNT: dem TB trong vung init_task 0xE0100000..0xE0104000 */
            if (pc >= 0xE0100000ULL && pc < 0xE0104000ULL) {
                ic__++;
            }
            if (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) - it__ > 5000) {
                it__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
                fprintf(stderr, "[r8] INITCNT: %lld TB trong 0xE0100000..0xE0104000\n", ic__);
                ic__ = 0;
            }
        }
        {
            static int tx__;

            /* task_create_ex 0xE086C198 - DIGIC X SMP tao task bang ham nay */
            if (tx__ < 30 && (pc == 0xE086C198ULL || pc == 0xE086C199ULL)) {
                char nm2__[48] = {0};

                tx__++;
                cpu_physical_memory_read((hwaddr)env->regs[0], nm2__, 47);
                fprintf(stderr,
                    "[r8] TASKCREATEEX#%d name='%s' r1=0x%08x r2=0x%08x r3=0x%08x\n",
                    tx__, nm2__, (unsigned)env->regs[1], (unsigned)env->regs[2],
                    (unsigned)env->regs[3]);
            }
        }
        {
            static int tc__;

            /* task_create 0xE086BF26 : r0=name, r1=prio, r2=stack, r3=entry */
            if (tc__ < 25 && pc == 0xE086BF26ULL) {
                char nm__[48] = {0};

                tc__++;
                cpu_physical_memory_read((hwaddr)env->regs[0], nm__, 47);
                fprintf(stderr,
                    "[r8] TASKCREATE#%d name='%s' prio=0x%08x stack=0x%08x entry=0x%08x\n",
                    tc__, nm__, (unsigned)env->regs[1], (unsigned)env->regs[2],
                    (unsigned)env->regs[3]);
            }
        }
        {
            static int ms__;

            /* msleep 0xE084C406 */
            if (ms__ < 15 && pc == 0xE084C406ULL) {
                ms__++;
                fprintf(stderr, "[r8] MSLEEP#%d arg=0x%08x\n",
                        ms__, (unsigned)env->regs[0]);
            }
        }
        {
            static int uf__;

            /* uart_printf 0xE086C53C : noi in assert/panic */
            if (uf__ < 60 && pc == 0xE086C53CULL) {
                char b__[128] = {0};

                uf__++;
                cpu_physical_memory_read((hwaddr)env->regs[0], b__, 127);
                {
                    char a1__[96] = {0}, a2__[96] = {0};

                    cpu_physical_memory_read((hwaddr)env->regs[1], a1__, 95);
                    cpu_physical_memory_read((hwaddr)env->regs[2], a2__, 95);
                    fprintf(stderr,
                        "[r8] UARTPRT#%d FMT='%s' arg1='%s' arg2='%s'\n",
                        uf__, b__, a1__, a2__);
                }
            }
        }
        {
            static int pf__;

            /* panic helper 0xE0258F44 */
            if (pf__ < 20 && pc == 0xE0258F44ULL) {
                pf__++;
                fprintf(stderr, "[r8] PANIC#%d: r0=0x%08x r1=0x%08x r2=0x%08x\n",
                        pf__, (unsigned)env->regs[0], (unsigned)env->regs[1],
                        (unsigned)env->regs[2]);
            }
        }
        {
            static int mt__;

            if (mt__ < 60 && pc >= 0x800000ULL && pc < 0x83C000ULL) {
                mt__++;
                fprintf(stderr, "[r8] MLTRACE#%d: 0x%08x\n", mt__, (unsigned)pc);
            }
        }
        {
            static long long mlc__;
            static int64_t mlt__;

            if (pc >= 0x800000ULL && pc < 0x83C000ULL) {
                mlc__++;
            }
            if (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) - mlt__ > 5000) {
                mlt__ = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
                fprintf(stderr, "[r8] MLCOUNT: %lld TB trong image ML / 5s\n", mlc__);
                mlc__ = 0;
            }
        }
        {
            static int mlfirst__;

            /* lan dau CPU chay trong image ML */
            if (!mlfirst__ && pc >= 0x800000ULL && pc < 0x83C000ULL) {
                mlfirst__ = 1;
                fprintf(stderr, "[r8] MLFIRST: PC vao ML tai 0x%08x (t=%lld ms)\n",
                        (unsigned)pc, (long long)qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL));
            }
        }
        {
            static int dm__;

            if (dm__ < 200 && pc == 0xE086A8D8ULL) {
                char f2__[96] = {0}, f3__[96] = {0};

                dm__++;
                cpu_physical_memory_read((hwaddr)env->regs[2], f2__, 95);
                cpu_physical_memory_read((hwaddr)env->regs[3], f3__, 95);
                {
                    uint32_t st__[4] = {0};

                    cpu_physical_memory_read((hwaddr)(env->regs[13] & ~3u),
                                             st__, sizeof(st__));
                    fprintf(stderr,
                        "[r8] DBGMSG#%d ch=%u fmt=0x%08x args=0x%08x,0x%08x,0x%08x,0x%08x\n"
                        "        FMT: %s\n",
                        dm__, (unsigned)env->regs[1], (unsigned)env->regs[2],
                        (unsigned)env->regs[3], st__[0], st__[1], st__[2], f2__);
                }
            }
        }
        {
            static int dp__;

            if (!dp__ && pc == 0xE0289354ULL) {
                dp__ = 1;
                fprintf(stderr, "[r8] DISPHIT: dispatcher chay\n");
            }
        }
        {
            static int a4__;

            if (!a4__ && pc == 0xE086C5FCULL) {
                char b1__[64] = {0}, b2__[64] = {0};

                a4__ = 1;
                cpu_physical_memory_read((hwaddr)env->regs[1], b1__, 63);
                cpu_physical_memory_read((hwaddr)env->regs[2], b2__, 63);
                {
                    int q__;

                    fprintf(stderr, "[r8] REGS:");
                    for (q__ = 0; q__ <= 12; q__++) {
                        fprintf(stderr, " r%d=0x%08x", q__, (unsigned)env->regs[q__]);
                    }
                    fprintf(stderr, "\n");
                }
                {
                    uint32_t a__ = 0, b__ = 0, c__ = 0;
                    int z__;

                    cpu_physical_memory_read(0x100C, &a__, 4);
                    cpu_physical_memory_read(0x102C, &b__, 4);
                    cpu_physical_memory_read(0x1000, &c__, 4);
                    fprintf(stderr, "[r8] ST1000:");
                    for (z__ = 0; z__ < 8; z__++) {
                        uint32_t v__ = 0;

                        cpu_physical_memory_read(0x1000 + z__ * 4, &v__, 4);
                        fprintf(stderr, " +%02x=%08x", z__ * 4, v__);
                    }
                    fprintf(stderr, "\n  [100C]=0x%08x [102C]=0x%08x [1000]=0x%08x\n",
                            a__, b__, c__);
                    {
                        uint32_t p58__ = 0, tbasep__ = 0, tbase__ = 0;
                        uint32_t tcntp__ = 0, tcnt__ = 0;

                        cpu_physical_memory_read(0x58C0, &p58__, 4);
                        cpu_physical_memory_read(0xE0171550, &tbasep__, 4);
                        cpu_physical_memory_read(0xE0171554, &tcntp__, 4);
                        if (tbasep__) {
                            cpu_physical_memory_read(tbasep__, &tbase__, 4);
                        }
                        if (tcntp__) {
                            cpu_physical_memory_read(tcntp__, &tcnt__, 4);
                        }
                        fprintf(stderr,
                            "  TBLDUMP: [0x58C0]=0x%08x basep=0x%08x base=0x%08x cntp=0x%08x cnt=%u\n",
                            p58__, tbasep__, tbase__, tcntp__, tcnt__);
                    }
                }
                {
                    uint32_t p58__ = 0, v58__ = 0, w0__ = 0;

                    cpu_physical_memory_read(0x58C0, &p58__, 4);
                    cpu_physical_memory_read(0x58C4, &w0__, 4);
                    if (p58__) {
                        cpu_physical_memory_read(p58__ & ~3u, &v58__, 4);
                    }
                    fprintf(stderr,
                        "[r8] ASSERT4: lr=0x%08x line=%u\n  msg ='%s'\n  file='%s'\n"
                        "  [0x58C0]=0x%08x  [0x58C4]=0x%08x  [[0x58C0]]=0x%08x\n",
                        (unsigned)env->regs[0], (unsigned)env->regs[3], b1__, b2__,
                        p58__, w0__, v58__);
                }
            }
        }
        {
            static int a3__;

            if (!a3__ && pc == 0xE086C650ULL) {
                char c1__[64] = {0}, c2__[64] = {0};

                a3__ = 1;
                cpu_physical_memory_read((hwaddr)env->regs[0], c1__, 63);
                cpu_physical_memory_read((hwaddr)env->regs[1], c2__, 63);
                fprintf(stderr,
                    "[r8] ASSERT3: line=%u\n  msg ='%s'\n  file='%s'\n",
                    (unsigned)env->regs[2], c1__, c2__);
            }
        }
        {
        static int r4d;
        if (!r4d && pc >= 0xDFFC7300ULL && pc < 0xDFFC7400ULL) {
            r4d = 1;
            fprintf(stderr, "[r8] R4TB: r4=0x%08x r0=0x%08x r1=0x%08x lr=0x%08x\n",
                    (unsigned)env->regs[4], (unsigned)env->regs[0],
                    (unsigned)env->regs[1], (unsigned)env->regs[14]);
        }
        }
        if (!dumped && pc >= 0xE086C5FCULL && pc < 0xE086C600ULL) {
            int i;

            dumped = 1;
            fprintf(stderr, "[TRACE] bad jump -> tb pc=0x%llx, 16 TB truoc:\n",
                    (unsigned long long)pc);
            for (i = 0; i < 512; i++) {
                int idx = (pos - 1 - i) & 511;

                fprintf(stderr, "[TRACE]   -%02d 0x%08llx\n", i,
                        (unsigned long long)ring[idx]);
            }
        }
    }

    log_cpu_exec(itb->pc, cpu, itb);

    qemu_thread_jit_execute();
    ret = tcg_qemu_tb_exec(env, tb_ptr);
    cpu->can_do_io = 1;
    /*
     * TODO: Delay swapping back to the read-write region of the TB
     * until we actually need to modify the TB.  The read-only copy,
     * coming from the rx region, shares the same host TLB entry as
     * the code that executed the exit_tb opcode that arrived here.
     * If we insist on touching both the RX and the RW pages, we
     * double the host TLB pressure.
     */
    last_tb = tcg_splitwx_to_rw((void *)(ret & ~TB_EXIT_MASK));
    *tb_exit = ret & TB_EXIT_MASK;

    trace_exec_tb_exit(last_tb, *tb_exit);

    if (*tb_exit > TB_EXIT_IDX1) {
        /* We didn't start executing this TB (eg because the instruction
         * counter hit zero); we must restore the guest PC to the address
         * of the start of the TB.
         */
        CPUClass *cc = CPU_GET_CLASS(cpu);
        qemu_log_mask_and_addr(CPU_LOG_EXEC, last_tb->pc,
                               "Stopped execution of TB chain before %p ["
                               TARGET_FMT_lx "] %s\n",
                               last_tb->tc.ptr, last_tb->pc,
                               lookup_symbol(last_tb->pc));
        if (cc->tcg_ops->synchronize_from_tb) {
            cc->tcg_ops->synchronize_from_tb(cpu, last_tb);
        } else {
            assert(cc->set_pc);
            cc->set_pc(cpu, last_tb->pc);
        }
    }

    /*
     * If gdb single-step, and we haven't raised another exception,
     * raise a debug exception.  Single-step with another exception
     * is handled in cpu_handle_exception.
     */
    if (unlikely(cpu->singlestep_enabled) && cpu->exception_index == -1) {
        cpu->exception_index = EXCP_DEBUG;
        cpu_loop_exit(cpu);
    }

    return last_tb;
}


static void cpu_exec_enter(CPUState *cpu)
{
    CPUClass *cc = CPU_GET_CLASS(cpu);

    if (cc->tcg_ops->cpu_exec_enter) {
        cc->tcg_ops->cpu_exec_enter(cpu);
    }
}

static void cpu_exec_exit(CPUState *cpu)
{
    CPUClass *cc = CPU_GET_CLASS(cpu);

    if (cc->tcg_ops->cpu_exec_exit) {
        cc->tcg_ops->cpu_exec_exit(cpu);
    }
}

void cpu_exec_step_atomic(CPUState *cpu)
{
    CPUArchState *env = (CPUArchState *)cpu->env_ptr;
    TranslationBlock *tb;
    target_ulong cs_base, pc;
    uint32_t flags, cflags;
    int tb_exit;

    if (sigsetjmp(cpu->jmp_env, 0) == 0) {
        start_exclusive();
        g_assert(cpu == current_cpu);
        g_assert(!cpu->running);
        cpu->running = true;

        cpu_get_tb_cpu_state(env, &pc, &cs_base, &flags);

        cflags = curr_cflags(cpu);
        /* Execute in a serial context. */
        cflags &= ~CF_PARALLEL;
        /* After 1 insn, return and release the exclusive lock. */
        cflags |= CF_NO_GOTO_TB | CF_NO_GOTO_PTR | 1;
        /*
         * No need to check_for_breakpoints here.
         * We only arrive in cpu_exec_step_atomic after beginning execution
         * of an insn that includes an atomic operation we can't handle.
         * Any breakpoint for this insn will have been recognized earlier.
         */

        tb = tb_lookup(cpu, pc, cs_base, flags, cflags);
        if (tb == NULL) {
            mmap_lock();
            tb = tb_gen_code(cpu, pc, cs_base, flags, cflags);
            mmap_unlock();
        }

        cpu_exec_enter(cpu);
        /* execute the generated code */
        trace_exec_tb(tb, pc);
        cpu_tb_exec(cpu, tb, &tb_exit);
        cpu_exec_exit(cpu);
    } else {
        /*
         * The mmap_lock is dropped by tb_gen_code if it runs out of
         * memory.
         */
#ifndef CONFIG_SOFTMMU
        clear_helper_retaddr();
        tcg_debug_assert(!have_mmap_lock());
#endif
        if (qemu_mutex_iothread_locked()) {
            qemu_mutex_unlock_iothread();
        }
        assert_no_pages_locked();
        qemu_plugin_disable_mem_helpers(cpu);
    }

    /*
     * As we start the exclusive region before codegen we must still
     * be in the region if we longjump out of either the codegen or
     * the execution.
     */
    g_assert(cpu_in_exclusive_context(cpu));
    cpu->running = false;
    end_exclusive();
}

struct tb_desc {
    target_ulong pc;
    target_ulong cs_base;
    CPUArchState *env;
    tb_page_addr_t phys_page1;
    uint32_t flags;
    uint32_t cflags;
    uint32_t trace_vcpu_dstate;
};

static bool tb_lookup_cmp(const void *p, const void *d)
{
    const TranslationBlock *tb = p;
    const struct tb_desc *desc = d;

    if (tb->pc == desc->pc &&
        tb->page_addr[0] == desc->phys_page1 &&
        tb->cs_base == desc->cs_base &&
        tb->flags == desc->flags &&
        tb->trace_vcpu_dstate == desc->trace_vcpu_dstate &&
        tb_cflags(tb) == desc->cflags) {
        /* check next page if needed */
        if (tb->page_addr[1] == -1) {
            return true;
        } else {
            tb_page_addr_t phys_page2;
            target_ulong virt_page2;

            virt_page2 = (desc->pc & TARGET_PAGE_MASK) + TARGET_PAGE_SIZE;
            phys_page2 = get_page_addr_code(desc->env, virt_page2);
            if (tb->page_addr[1] == phys_page2) {
                return true;
            }
        }
    }
    return false;
}

TranslationBlock *tb_htable_lookup(CPUState *cpu, target_ulong pc,
                                   target_ulong cs_base, uint32_t flags,
                                   uint32_t cflags)
{
    tb_page_addr_t phys_pc;
    struct tb_desc desc;
    uint32_t h;

    desc.env = (CPUArchState *)cpu->env_ptr;
    desc.cs_base = cs_base;
    desc.flags = flags;
    desc.cflags = cflags;
    desc.trace_vcpu_dstate = *cpu->trace_dstate;
    desc.pc = pc;
    phys_pc = get_page_addr_code(desc.env, pc);
    if (phys_pc == -1) {
        return NULL;
    }
    desc.phys_page1 = phys_pc & TARGET_PAGE_MASK;
    h = tb_hash_func(phys_pc, pc, flags, cflags, *cpu->trace_dstate);
    return qht_lookup_custom(&tb_ctx.htable, &desc, h, tb_lookup_cmp);
}

void tb_set_jmp_target(TranslationBlock *tb, int n, uintptr_t addr)
{
    if (TCG_TARGET_HAS_direct_jump) {
        uintptr_t offset = tb->jmp_target_arg[n];
        uintptr_t tc_ptr = (uintptr_t)tb->tc.ptr;
        uintptr_t jmp_rx = tc_ptr + offset;
        uintptr_t jmp_rw = jmp_rx - tcg_splitwx_diff;
        tb_target_set_jmp_target(tc_ptr, jmp_rx, jmp_rw, addr);
    } else {
        tb->jmp_target_arg[n] = addr;
    }
}

static inline void tb_add_jump(TranslationBlock *tb, int n,
                               TranslationBlock *tb_next)
{
    uintptr_t old;

    qemu_thread_jit_write();
    assert(n < ARRAY_SIZE(tb->jmp_list_next));
    qemu_spin_lock(&tb_next->jmp_lock);

    /* make sure the destination TB is valid */
    if (tb_next->cflags & CF_INVALID) {
        goto out_unlock_next;
    }
    /* Atomically claim the jump destination slot only if it was NULL */
    old = qatomic_cmpxchg(&tb->jmp_dest[n], (uintptr_t)NULL,
                          (uintptr_t)tb_next);
    if (old) {
        goto out_unlock_next;
    }

    /* patch the native jump address */
    tb_set_jmp_target(tb, n, (uintptr_t)tb_next->tc.ptr);

    /* add in TB jmp list */
    tb->jmp_list_next[n] = tb_next->jmp_list_head;
    tb_next->jmp_list_head = (uintptr_t)tb | n;

    qemu_spin_unlock(&tb_next->jmp_lock);

    qemu_log_mask_and_addr(CPU_LOG_EXEC, tb->pc,
                           "Linking TBs %p [" TARGET_FMT_lx
                           "] index %d -> %p [" TARGET_FMT_lx "]\n",
                           tb->tc.ptr, tb->pc, n,
                           tb_next->tc.ptr, tb_next->pc);
    return;

 out_unlock_next:
    qemu_spin_unlock(&tb_next->jmp_lock);
    return;
}

static inline bool cpu_handle_halt(CPUState *cpu)
{
#ifndef CONFIG_USER_ONLY
    /* NO_HALT: cho CPU chay tiep thay vi dung o wfi */
    if (getenv("R8_NO_HALT") && cpu->halted) {
        static int nh__;

        cpu->halted = 0;
        nh__++;
        if (nh__ <= 5 || (nh__ % 2000) == 0) {
            fprintf(stderr, "[r8] NOHALT %d\n", nh__);
        }
        return false;
    }
    if (cpu->halted) {
#if defined(TARGET_I386)
        if (cpu->interrupt_request & CPU_INTERRUPT_POLL) {
            X86CPU *x86_cpu = X86_CPU(cpu);
            qemu_mutex_lock_iothread();
            apic_poll_irq(x86_cpu->apic_state);
            cpu_reset_interrupt(cpu, CPU_INTERRUPT_POLL);
            qemu_mutex_unlock_iothread();
        }
#endif /* TARGET_I386 */
        if (!cpu_has_work(cpu)) {
            return true;
        }

        cpu->halted = 0;
    }
#endif /* !CONFIG_USER_ONLY */

    return false;
}

static inline void cpu_handle_debug_exception(CPUState *cpu)
{
    CPUClass *cc = CPU_GET_CLASS(cpu);
    CPUWatchpoint *wp;

    if (!cpu->watchpoint_hit) {
        QTAILQ_FOREACH(wp, &cpu->watchpoints, entry) {
            wp->flags &= ~BP_WATCHPOINT_HIT;
        }
    }

    if (cc->tcg_ops->debug_excp_handler) {
        cc->tcg_ops->debug_excp_handler(cpu);
    }
}

static inline bool cpu_handle_exception(CPUState *cpu, int *ret)
{
    if (cpu->exception_index < 0) {
#ifndef CONFIG_USER_ONLY
        if (replay_has_exception()
            && cpu_neg(cpu)->icount_decr.u16.low + cpu->icount_extra == 0) {
            /* Execute just one insn to trigger exception pending in the log */
            cpu->cflags_next_tb = (curr_cflags(cpu) & ~CF_USE_ICOUNT) | 1;
        }
#endif
        return false;
    }
    if (cpu->exception_index >= EXCP_INTERRUPT) {
        /* exit request from the cpu execution loop */
        *ret = cpu->exception_index;
        if (*ret == EXCP_DEBUG) {
            cpu_handle_debug_exception(cpu);
        }
        cpu->exception_index = -1;
        return true;
    } else {
#if defined(CONFIG_USER_ONLY)
        /* if user mode only, we simulate a fake exception
           which will be handled outside the cpu execution
           loop */
#if defined(TARGET_I386)
        CPUClass *cc = CPU_GET_CLASS(cpu);
        cc->tcg_ops->fake_user_interrupt(cpu);
#endif /* TARGET_I386 */
        *ret = cpu->exception_index;
        cpu->exception_index = -1;
        return true;
#else
        if (replay_exception()) {
            CPUClass *cc = CPU_GET_CLASS(cpu);
            qemu_mutex_lock_iothread();
            cc->tcg_ops->do_interrupt(cpu);
            qemu_mutex_unlock_iothread();
            cpu->exception_index = -1;

            if (unlikely(cpu->singlestep_enabled)) {
                /*
                 * After processing the exception, ensure an EXCP_DEBUG is
                 * raised when single-stepping so that GDB doesn't miss the
                 * next instruction.
                 */
                *ret = EXCP_DEBUG;
                cpu_handle_debug_exception(cpu);
                return true;
            }
        } else if (!replay_has_interrupt()) {
            /* give a chance to iothread in replay mode */
            *ret = EXCP_INTERRUPT;
            return true;
        }
#endif
    }

    return false;
}

#ifndef CONFIG_USER_ONLY
/*
 * CPU_INTERRUPT_POLL is a virtual event which gets converted into a
 * "real" interrupt event later. It does not need to be recorded for
 * replay purposes.
 */
static inline bool need_replay_interrupt(int interrupt_request)
{
#if defined(TARGET_I386)
    return !(interrupt_request & CPU_INTERRUPT_POLL);
#else
    return true;
#endif
}
#endif /* !CONFIG_USER_ONLY */

static inline bool cpu_handle_interrupt(CPUState *cpu,
                                        TranslationBlock **last_tb)
{
    /*
     * If we have requested custom cflags with CF_NOIRQ we should
     * skip checking here. Any pending interrupts will get picked up
     * by the next TB we execute under normal cflags.
     */
    if (cpu->cflags_next_tb != -1 && cpu->cflags_next_tb & CF_NOIRQ) {
        return false;
    }

    /* Clear the interrupt flag now since we're processing
     * cpu->interrupt_request and cpu->exit_request.
     * Ensure zeroing happens before reading cpu->exit_request or
     * cpu->interrupt_request (see also smp_wmb in cpu_exit())
     */
    qatomic_mb_set(&cpu_neg(cpu)->icount_decr.u16.high, 0);

    if (unlikely(qatomic_read(&cpu->interrupt_request))) {
        int interrupt_request;
        qemu_mutex_lock_iothread();
        interrupt_request = cpu->interrupt_request;
        if (unlikely(cpu->singlestep_enabled & SSTEP_NOIRQ)) {
            /* Mask out external interrupts for this step. */
            interrupt_request &= ~CPU_INTERRUPT_SSTEP_MASK;
        }
        if (interrupt_request & CPU_INTERRUPT_DEBUG) {
            cpu->interrupt_request &= ~CPU_INTERRUPT_DEBUG;
            cpu->exception_index = EXCP_DEBUG;
            qemu_mutex_unlock_iothread();
            return true;
        }
#if !defined(CONFIG_USER_ONLY)
        if (replay_mode == REPLAY_MODE_PLAY && !replay_has_interrupt()) {
            /* Do nothing */
        } else if (interrupt_request & CPU_INTERRUPT_HALT) {
            replay_interrupt();
            cpu->interrupt_request &= ~CPU_INTERRUPT_HALT;
            cpu->halted = 1;
            cpu->exception_index = EXCP_HLT;
            qemu_mutex_unlock_iothread();
            return true;
        }
#if defined(TARGET_I386)
        else if (interrupt_request & CPU_INTERRUPT_INIT) {
            X86CPU *x86_cpu = X86_CPU(cpu);
            CPUArchState *env = &x86_cpu->env;
            replay_interrupt();
            cpu_svm_check_intercept_param(env, SVM_EXIT_INIT, 0, 0);
            do_cpu_init(x86_cpu);
            cpu->exception_index = EXCP_HALTED;
            qemu_mutex_unlock_iothread();
            return true;
        }
#else
        else if (interrupt_request & CPU_INTERRUPT_RESET) {
            replay_interrupt();
            cpu_reset(cpu);
            qemu_mutex_unlock_iothread();
            return true;
        }
#endif /* !TARGET_I386 */
        /* The target hook has 3 exit conditions:
           False when the interrupt isn't processed,
           True when it is, and we should restart on a new TB,
           and via longjmp via cpu_loop_exit.  */
        else {
            CPUClass *cc = CPU_GET_CLASS(cpu);

            if (cc->tcg_ops->cpu_exec_interrupt &&
                cc->tcg_ops->cpu_exec_interrupt(cpu, interrupt_request)) {
                if (need_replay_interrupt(interrupt_request)) {
                    replay_interrupt();
                }
                /*
                 * After processing the interrupt, ensure an EXCP_DEBUG is
                 * raised when single-stepping so that GDB doesn't miss the
                 * next instruction.
                 */
                cpu->exception_index =
                    (cpu->singlestep_enabled ? EXCP_DEBUG : -1);
                *last_tb = NULL;
            }
            /* The target hook may have updated the 'cpu->interrupt_request';
             * reload the 'interrupt_request' value */
            interrupt_request = cpu->interrupt_request;
        }
#endif /* !CONFIG_USER_ONLY */
        if (interrupt_request & CPU_INTERRUPT_EXITTB) {
            cpu->interrupt_request &= ~CPU_INTERRUPT_EXITTB;
            /* ensure that no TB jump will be modified as
               the program flow was changed */
            *last_tb = NULL;
        }

        /* If we exit via cpu_loop_exit/longjmp it is reset in cpu_exec */
        qemu_mutex_unlock_iothread();
    }

    /* Finally, check if we need to exit to the main loop.  */
    if (unlikely(qatomic_read(&cpu->exit_request))
        || (icount_enabled()
            && (cpu->cflags_next_tb == -1 || cpu->cflags_next_tb & CF_USE_ICOUNT)
            && cpu_neg(cpu)->icount_decr.u16.low + cpu->icount_extra == 0)) {
        qatomic_set(&cpu->exit_request, 0);
        if (cpu->exception_index == -1) {
            cpu->exception_index = EXCP_INTERRUPT;
        }
        return true;
    }

    return false;
}

static inline void cpu_loop_exec_tb(CPUState *cpu, TranslationBlock *tb,
                                    TranslationBlock **last_tb, int *tb_exit)
{
    int32_t insns_left;

    trace_exec_tb(tb, tb->pc);
    tb = cpu_tb_exec(cpu, tb, tb_exit);
    if (*tb_exit != TB_EXIT_REQUESTED) {
        *last_tb = tb;
        return;
    }

    *last_tb = NULL;
    insns_left = qatomic_read(&cpu_neg(cpu)->icount_decr.u32);
    if (insns_left < 0) {
        /* Something asked us to stop executing chained TBs; just
         * continue round the main loop. Whatever requested the exit
         * will also have set something else (eg exit_request or
         * interrupt_request) which will be handled by
         * cpu_handle_interrupt.  cpu_handle_interrupt will also
         * clear cpu->icount_decr.u16.high.
         */
        return;
    }

    /* Instruction counter expired.  */
    assert(icount_enabled());
#ifndef CONFIG_USER_ONLY
    /* Ensure global icount has gone forward */
    icount_update(cpu);
    /* Refill decrementer and continue execution.  */
    insns_left = MIN(0xffff, cpu->icount_budget);
    cpu_neg(cpu)->icount_decr.u16.low = insns_left;
    cpu->icount_extra = cpu->icount_budget - insns_left;

    /*
     * If the next tb has more instructions than we have left to
     * execute we need to ensure we find/generate a TB with exactly
     * insns_left instructions in it.
     */
    if (insns_left > 0 && insns_left < tb->icount)  {
        assert(insns_left <= CF_COUNT_MASK);
        assert(cpu->icount_extra == 0);
        cpu->cflags_next_tb = (tb->cflags & ~CF_COUNT_MASK) | insns_left;
    }
#endif
}

/* main execution loop */


int cpu_exec(CPUState *cpu)
{
    int ret;
    SyncClocks sc = { 0 };

    /* replay_interrupt may need current_cpu */
    current_cpu = cpu;

    if (cpu_handle_halt(cpu)) {
        return EXCP_HALTED;
    }

    rcu_read_lock();

    cpu_exec_enter(cpu);

    /* Calculate difference between guest clock and host clock.
     * This delay includes the delay of the last cycle, so
     * what we have to do is sleep until it is 0. As for the
     * advance/delay we gain here, we try to fix it next time.
     */
    init_delay_params(&sc, cpu);

    /* prepare setjmp context for exception handling */
    if (sigsetjmp(cpu->jmp_env, 0) != 0) {
#if defined(__clang__)
        /*
         * Some compilers wrongly smash all local variables after
         * siglongjmp (the spec requires that only non-volatile locals
         * which are changed between the sigsetjmp and siglongjmp are
         * permitted to be trashed). There were bug reports for gcc
         * 4.5.0 and clang.  The bug is fixed in all versions of gcc
         * that we support, but is still unfixed in clang:
         *   https://bugs.llvm.org/show_bug.cgi?id=21183
         *
         * Reload an essential local variable here for those compilers.
         * Newer versions of gcc would complain about this code (-Wclobbered),
         * so we only perform the workaround for clang.
         */
        cpu = current_cpu;
#else
        /* Non-buggy compilers preserve this; assert the correct value. */
        g_assert(cpu == current_cpu);
#endif

#ifndef CONFIG_SOFTMMU
        clear_helper_retaddr();
        tcg_debug_assert(!have_mmap_lock());
#endif
        if (qemu_mutex_iothread_locked()) {
            qemu_mutex_unlock_iothread();
        }
        qemu_plugin_disable_mem_helpers(cpu);

        assert_no_pages_locked();
    }

    /* if an exception is pending, we execute it here */
    while (!cpu_handle_exception(cpu, &ret)) {
        TranslationBlock *last_tb = NULL;
        int tb_exit = 0;

        while (!cpu_handle_interrupt(cpu, &last_tb)) {
            TranslationBlock *tb;
            target_ulong cs_base, pc;
            uint32_t flags, cflags;

            cpu_get_tb_cpu_state(cpu->env_ptr, &pc, &cs_base, &flags);

            /*
             * When requested, use an exact setting for cflags for the next
             * execution.  This is used for icount, precise smc, and stop-
             * after-access watchpoints.  Since this request should never
             * have CF_INVALID set, -1 is a convenient invalid value that
             * does not require tcg headers for cpu_common_reset.
             */
            cflags = cpu->cflags_next_tb;
            if (cflags == -1) {
                cflags = curr_cflags(cpu);
            } else {
                cpu->cflags_next_tb = -1;
            }

            if (check_for_breakpoints(cpu, pc, &cflags)) {
                break;
            }

            tb = tb_lookup(cpu, pc, cs_base, flags, cflags);
            if (tb == NULL) {
                mmap_lock();
                tb = tb_gen_code(cpu, pc, cs_base, flags, cflags);
                mmap_unlock();
                /*
                 * We add the TB in the virtual pc hash table
                 * for the fast lookup
                 */
                qatomic_set(&cpu->tb_jmp_cache[tb_jmp_cache_hash_func(pc)], tb);
            }

#ifndef CONFIG_USER_ONLY
            /*
             * We don't take care of direct jumps when address mapping
             * changes in system emulation.  So it's not safe to make a
             * direct jump to a TB spanning two pages because the mapping
             * for the second page can change.
             */
            if (tb->page_addr[1] != -1) {
                last_tb = NULL;
            }
#endif
            /* See if we can patch the calling TB. */
            if (last_tb) {
                tb_add_jump(last_tb, tb_exit, tb);
            }

            cpu_loop_exec_tb(cpu, tb, &last_tb, &tb_exit);

            /* Try to align the host and virtual clocks
               if the guest is in advance */
            align_clocks(&sc, cpu);
        }
    }

    cpu_exec_exit(cpu);
    rcu_read_unlock();

    return ret;
}

void tcg_exec_realizefn(CPUState *cpu, Error **errp)
{
    static bool tcg_target_initialized;
    CPUClass *cc = CPU_GET_CLASS(cpu);

    if (!tcg_target_initialized) {
        cc->tcg_ops->initialize();
        tcg_target_initialized = true;
    }
    tlb_init(cpu);
    qemu_plugin_vcpu_init_hook(cpu);

#ifndef CONFIG_USER_ONLY
    tcg_iommu_init_notifier_list(cpu);
#endif /* !CONFIG_USER_ONLY */
}

/* undo the initializations in reverse order */
void tcg_exec_unrealizefn(CPUState *cpu)
{
#ifndef CONFIG_USER_ONLY
    tcg_iommu_free_notifier_list(cpu);
#endif /* !CONFIG_USER_ONLY */

    qemu_plugin_vcpu_exit_hook(cpu);
    tlb_destroy(cpu);
}

#ifndef CONFIG_USER_ONLY

void dump_drift_info(GString *buf)
{
    if (!icount_enabled()) {
        return;
    }

    g_string_append_printf(buf, "Host - Guest clock  %"PRIi64" ms\n",
                           (cpu_get_clock() - icount_get()) / SCALE_MS);
    if (icount_align_option) {
        g_string_append_printf(buf, "Max guest delay     %"PRIi64" ms\n",
                               -max_delay / SCALE_MS);
        g_string_append_printf(buf, "Max guest advance   %"PRIi64" ms\n",
                               max_advance / SCALE_MS);
    } else {
        g_string_append_printf(buf, "Max guest delay     NA\n");
        g_string_append_printf(buf, "Max guest advance   NA\n");
    }
}

HumanReadableText *qmp_x_query_jit(Error **errp)
{
    g_autoptr(GString) buf = g_string_new("");

    if (!tcg_enabled()) {
        error_setg(errp, "JIT information is only available with accel=tcg");
        return NULL;
    }

    dump_exec_info(buf);
    dump_drift_info(buf);

    return human_readable_text_from_str(buf);
}

HumanReadableText *qmp_x_query_opcount(Error **errp)
{
    g_autoptr(GString) buf = g_string_new("");

    if (!tcg_enabled()) {
        error_setg(errp, "Opcode count information is only available with accel=tcg");
        return NULL;
    }

    dump_opcount_info(buf);

    return human_readable_text_from_str(buf);
}

#endif /* !CONFIG_USER_ONLY */
