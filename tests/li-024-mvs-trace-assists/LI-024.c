/* SPDX-License-Identifier: QPL-1.0
   Copyright 2026 Dezota LLC */

/* Direct trace-assist fixture with synthetic CPU state and storage. The
   clock and interruption delivery are deterministic test replacements. */
#include "hstdinc.h"
#include "hercules.h"
#include "opcode.h"

#include <assert.h>
#include <setjmp.h>

static REGS cpu[2];
static _Alignas(4096) BYTE storage[16384];
static BYTE keys[sizeof(storage) / 2048];
static _Thread_local jmp_buf interruption;
typedef void (*Handler)(BYTE *, REGS *);

TOD etod_clock(REGS *regs, ETOD *clock, ETOD_format format)
{
    assert(regs == &cpu[0] || regs == &cpu[1]);
    assert(format == ETOD_standard);
    clock->high = 0xD06A72B36C5D4EULL;
    clock->low = 0x2300000000000000ULL;
    return ETOD2TOD(*clock);
}

void s370_program_interrupt(REGS *regs, int code)
{
    RELEASE_MAINLOCK_UNCONDITIONAL(regs);
    longjmp(interruption, code);
}

static int run(Handler handler, BYTE operation, REGS *regs)
{
    BYTE instruction[] = {0xE5, operation, 0x07, 0x00, 0x07, 0x20};
    int code;
    regs->ip = instruction;
    code = setjmp(interruption);
    if (!code)
        handler(instruction, regs);
    assert(regs->ip == instruction + sizeof(instruction));
    return code;
}

static void reset(void)
{
    sysblk.mainowner = LOCK_OWNER_NONE;
    sysblk.started_mask = 3;
    memset(cpu, 0, sizeof(cpu));
    memset(storage, 0, sizeof(storage));
    memset(keys, 0, sizeof(keys));
    sysblk.storkeys = keys;


    for (unsigned i = 0; i < 2; i++) {
        REGS *regs = &cpu[i];
        regs->arch_mode = ARCH_370_IDX;
        regs->sysblk = &sysblk;
        regs->hostregs = regs;
        regs->cpuad = i;
        regs->cpubit = (CPU_BITMAP)1 << i;
        regs->mainstor = storage;
        regs->mainlim = sizeof(storage) - 1;
        regs->storkeys = keys;
        regs->program_interrupt = s370_program_interrupt;
        regs->psw.states = BIT(PSW_EC_BIT);
        regs->psw.cc = 3;
        regs->psw.AMASK = 0xFFFFFF;
        regs->GR_L(0) = 0xF1000781;
        regs->GR_L(1) = 0x55667788;
        regs->GR_L(3) = 0xAC000740;
        regs->GR_L(15) = 0x11223344;
    }

    STORE_FW(storage + 0x54, 0x500);
    STORE_DW(storage + 0x40, 0x9DA5D17F0C000456ULL);
    STORE_DW(storage + 0x88, 0x0004001D00060015ULL);
    STORE_FW(storage + 0x90, 0x0012345A);
    STORE_FW(storage + 0xB8, 0xA0CE953A);
    STORE_FW(storage + 0x21C, 0x90123456);
    STORE_HW(storage + 0x414, 0x004D);
    STORE_FW(storage + 0x500, 0x600);
    STORE_FW(storage + 0x504, 0x5E0);
    STORE_FW(storage + 0x508, 0x660);
    STORE_HW(storage + 0x700, 0xFACA);
    STORE_DW(storage + 0x720, 0x83A1A7CDCC54A2BCULL);
    storage[0x70D] = 0x06;
    storage[0x70F] = 0x46;
    storage[0x73D] = 0x02;
    storage[0x73F] = 0x3C;
    STORE_HW(storage + 0x78F, 0xEC97);
    STORE_FW(storage + 0x791, 0xF234567A);
}

static void layouts(void)
{
    static const Handler handlers[] = {s370_trace_svc_interruption,
        s370_trace_program_interruption, s370_trace_initial_srb_dispatch,
        s370_trace_io_interruption, s370_trace_task_dispatch, s370_trace_svc_return};
    static const U32 expected[][8] = {
        {0x83A1201D, 0xCC54A2BC, 0x11223344, 0xF1000781,
         0x55667788, 0xA700FACA, 0x90123456, 0xB36C5D4E},
        {0x83A13015, 0xCC54A2BC, 0x11223344, 0x0012345A,
         0x55667788, 0xE700FACA, 0x90123456, 0xB36C5D4E},
        {0x83A14000, 0xCC54A2BC, 0x0000EC97, 0xF1000781,
         0x55667788, 0x0000FACA, 0xF234567A, 0xB36C5D4E},
        {0x83A1553A, 0xCC54A2BC, 0x9DA5D17F, 0x0C000456,
         0x00000000, 0xA7D0FACA, 0x90123456, 0xB36C5D4E},
        {0x83A1703C, 0xCC54A2BC, 0x11223344, 0xF1000781,
         0x55667788, 0x6700FACA, 0x90123456, 0xB36C5D4E},
        {0x83A18046, 0xCC54A2BC, 0x11223344, 0xF1000781,
         0x55667788, 0xE700FACA, 0x90123456, 0xB36C5D4E},
    };

    for (unsigned i = 0; i < sizeof(handlers) / sizeof(handlers[0]); i++) {
        for (unsigned wrap = 0; wrap <= 1; wrap++) {
            reset();
            unsigned entry = wrap ? 0x5E0 : 0x620;
            if (wrap)
                STORE_FW(storage + 0x508, 0x620);
            assert(run(handlers[i], 8 + i, &cpu[0]) == 0);
            assert(cpu[0].psw.cc == wrap);
            assert(fetch_fw(storage + 0x500) == entry);
            for (unsigned word = 0; word < 8; word++)
                assert(fetch_fw(storage + entry + 4 * word) == expected[i][word]);
            assert(!fetch_fw(storage + (wrap ? 0x620 : 0x5E0)));
            assert(sysblk.mainowner == LOCK_OWNER_NONE);
        }
    }
}

static void interruptions(void)
{
    reset();
    cpu[0].psw.states |= BIT(PSW_PROB_BIT);
    assert(run(s370_trace_svc_interruption, 8, &cpu[0]) == PGM_PRIVILEGED_OPERATION_EXCEPTION);
    assert(fetch_fw(storage + 0x500) == 0x600);
    assert(fetch_fw(storage + 0x620) == 0);

    reset();
    STORE_FW(storage + 0x54, 0x504);
    assert(run(s370_trace_svc_interruption, 8, &cpu[0]) == PGM_SPECIFICATION_EXCEPTION);
    assert(fetch_fw(storage + 0x500) == 0x600);

    reset();
    STORE_FW(storage + 0x500, 0x604);
    assert(run(s370_trace_svc_interruption, 8, &cpu[0]) == PGM_SPECIFICATION_EXCEPTION);
    assert(fetch_fw(storage + 0x500) == 0x604);
    assert(fetch_fw(storage + 0x624) == 0);
    assert(sysblk.mainowner == LOCK_OWNER_NONE);

    reset();
    cpu[0].psw.pkey = 0x10;
    keys[0] = 0x10;
    keys[1] = 0x20;
    STORE_FW(storage + 0x500, 0x800);
    STORE_FW(storage + 0x508, 0x880);
    memset(storage + 0x820, 0xAC, 32);
    assert(run(s370_trace_svc_interruption, 8, &cpu[0]) == PGM_PROTECTION_EXCEPTION);
    assert(cpu[0].psw.cc == 3);
    assert(fetch_fw(storage + 0x500) == 0x800);
    assert(fetch_fw(storage + 0x820) == 0xACACACAC);
    assert(sysblk.mainowner == LOCK_OWNER_NONE);
    keys[1] = 0x10;
    assert(run(s370_trace_svc_interruption, 8, &cpu[0]) == 0);
    assert(fetch_fw(storage + 0x500) == 0x820);
    assert(fetch_fw(storage + 0x820) == 0x83A1201D);
}

static void translated_storage(void)
{
    reset();
    REGS *regs = &cpu[0];
    regs->psw.sysmask |= PSW_DATMODE;
    regs->CR(0) = CR0_PAGE_SZ_4K | CR0_SEG_SZ_1M;
    regs->CR(1) = 0x1000;
    regs->AEA_AR(USE_PRIMARY_SPACE) = 1;
    regs->tlbID = 1;

    memcpy(storage + 0x2000, storage, 0x800);
    STORE_FW(storage + 0x54, 0xDEADBEEF);  /* Real lowcore is a decoy. */
    STORE_FW(storage + 0x1000, 0x1100);
    STORE_HW(storage + 0x1100, 0x0020); /* Virtual page 0 -> real X'2000'. */
    STORE_HW(storage + 0x1102, PAGETAB_INV_4K);
    STORE_FW(storage + 0x2500, 0x0FE0);
    STORE_FW(storage + 0x2508, 0x1040);
    memset(storage + 0x3000, 0xAC, 32);

    assert(run(s370_trace_svc_interruption, 8, regs) == PGM_PAGE_TRANSLATION_EXCEPTION);
    assert(fetch_fw(storage + 0x2500) == 0x0FE0);
    assert(fetch_fw(storage + 0x3000) == 0xACACACAC);
    assert(sysblk.mainowner == LOCK_OWNER_NONE);

    STORE_HW(storage + 0x1102, 0x0030);
    assert(run(s370_trace_svc_interruption, 8, regs) == 0);
    assert(fetch_fw(storage + 0x500) == 0x600);
    assert(fetch_fw(storage + 0x2500) == 0x1000);
    assert(fetch_fw(storage + 0x3000) == 0x83A1201D);
    assert(fetch_fw(storage + 0x3014) == 0xA700FACA);
    assert(sysblk.mainowner == LOCK_OWNER_NONE);
}

static void *write_entries(void *arg)
{
    REGS *regs = arg;
    for (unsigned i = 0; i < 32; i++)
        assert(run(s370_trace_svc_interruption, 8, regs) == 0);
    return NULL;
}

static void concurrent_allocation(void)
{
    reset();
    STORE_FW(storage + 0x500, 0x1000);
    STORE_FW(storage + 0x508, 0x1840);

    pthread_t threads[2];
    for (unsigned i = 0; i < 2; i++)
        assert(!pthread_create(&threads[i], NULL, write_entries, &cpu[i]));
    for (unsigned i = 0; i < 2; i++)
        assert(!pthread_join(threads[i], NULL));

    unsigned entries_by_cpu[] = {0, 0};
    assert(fetch_fw(storage + 0x500) == 0x1800);
    for (unsigned slot = 0x1020; slot <= 0x1800; slot += 32) {
        assert(fetch_fw(storage + slot) == 0x83A1201D);
        assert(storage[slot + 21] < 2);
        entries_by_cpu[storage[slot + 21]]++;
    }
    assert(entries_by_cpu[0] == 32 && entries_by_cpu[1] == 32);
    assert(sysblk.mainowner == LOCK_OWNER_NONE);
}


static void full_frr_stack(void)
{
    BYTE instruction[] = {0xb2, 0x42, 0, 0x12};
    for (U32 prefix = 0; prefix <= 0x1000; prefix += 0x1000) {
        reset();
        REGS *regs = &cpu[0];
        BYTE *lowcore = storage + prefix;
        regs->PX = prefix;
        regs->ip = storage + 0x200;
        regs->psw.IA_L = 0x200;
        regs->GR_L(1) = 0x12345678;
        regs->GR_L(2) = 0x00000500;
        STORE_FW(lowcore + 0x380, 0xc00);
        STORE_FW(lowcore + 0xc04, 0xe20);
        STORE_FW(lowcore + 0xc08, 32);
        STORE_FW(lowcore + 0xc0c, 0xe20);
        STORE_FW(lowcore + 0x3f4, 0x581003f0);
        const int code = setjmp(interruption);
        if (!code)
            s370_add_frr(instruction, regs);
        assert(code == 0);
        assert(regs->psw.IA_L == 0x3f4);
        assert(regs->GR_L(1) == 0x12345678);
        assert(fetch_fw(lowcore + 0xc0c) == 0xe20);
    }
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    hthreads_internal_init();
    initialize_lock(&sysblk.mainlock);
    if (!strcmp(argv[1], "trace")) {
        layouts();
        interruptions();
        translated_storage();
        concurrent_allocation();
    } else if (!strcmp(argv[1], "frr")) {
        full_frr_stack();
    } else {
        return 2;
    }
    destroy_lock(&sysblk.mainlock);
    return 0;
}
