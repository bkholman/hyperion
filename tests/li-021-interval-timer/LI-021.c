/* SPDX-License-Identifier: QPL-1.0
   Copyright 2026 Dezota LLC */

#include "hstdinc.h"
#include "hercules.h"
#include "opcode.h"
#include "inline.h"
#include "hinlines.h"

static REGS regs;
static _Alignas(4096) BYTE storage[4096];
static BYTE keys[2];

int main(int argc, char **argv)
{
    const bool priority = argc == 2 && !strcmp(argv[1], "priority");
    const bool ec = priority || (argc == 2 && !strcmp(argv[1], "ec"));
    PSA *psa = (PSA *) storage;
    if (argc != 2 || (!ec && strcmp(argv[1], "bc")))
        return 2;

    hthreads_internal_init();
    initialize_lock(&sysblk.intlock);
    initialize_lock(&sysblk.todlock);
    sysblk.intowner = LOCK_OWNER_NONE;
    sysblk.mainstor = storage;
    sysblk.mainsize = sizeof(storage);
    sysblk.storkeys = keys;
    regs.sysblk = &sysblk;
    regs.arch_mode = ARCH_370_IDX;
    regs.mainstor = storage;
    regs.psa = psa;
    regs.mainlim = sizeof(storage) - 1;
    regs.storkeys = keys;
    regs.host = true;
    regs.hostregs = &regs;
    regs.psw.AMASK = AMASK24;
    regs.psw.IA_L = 0x400;
    regs.psw.states = ec ? BIT(PSW_EC_BIT) : 0;
    STORE_HW(psa->extcpad, 0xcafe);
    STORE_HW(psa->extint, 0xd00d);
    ON_IC_ITIMER(&regs);
    regs.ints_mask |= BIT(IC_ITIMER);
    if (priority) {
        regs.extccpu = 1;
        ON_IC_EXTCALL(&regs);
        regs.ints_mask |= BIT(IC_EXTCALL);
    }

    const int code = setjmp(regs.progjmp);
    if (!code) {
        OBTAIN_INTLOCK(&regs);
        s370_perform_external_interrupt(&regs);
        RELEASE_INTLOCK(&regs);
        return 2;
    }

    if (code != SIE_NO_INTERCEPT)
        return 2;
    const U16 cpu_address = fetch_hw(psa->extcpad);
    const U16 reason = ec ? fetch_hw(psa->extint) : fetch_hw(psa->extold + 2);
    if (reason != EXT_INTERVAL_TIMER_INTERRUPT || cpu_address != (ec ? 0 : 0xcafe)
        || (!ec && fetch_hw(psa->extint) != 0xd00d)
        || (priority && !(regs.ints_state & BIT(IC_EXTCALL)))) {
        fprintf(stderr, "external interruption: code %04x, CPU address %04x, pending %08x\n",
                reason, cpu_address, regs.ints_state);
        return 1;
    }
    return 0;
}
