/* SPDX-License-Identifier: QPL-1.0
   Copyright 2026 Dezota LLC */

#include "hstdinc.h"
#include "hercules.h"
#include "opcode.h"
#include "inline.h"
#include <dlfcn.h>

static REGS regs;
static _Alignas(4096) BYTE storage[4096];
static BYTE keys[2];

typedef void (*Instruction)(BYTE *, REGS *);

int main(int argc, char **argv)
{
    /* SHA-512 Hash_DRBG without a nonce. Seed bytes are 00 through 1f.
       This vector checks the instruction's defined output and visible state. */
    static const BYTE expected[64] = {
        0xbe, 0x45, 0x1a, 0x28, 0xad, 0x1d, 0x46, 0x1b, 0x1b, 0xa6, 0xd5, 0xb3, 0x5b, 0xda, 0x04, 0xf6,
        0x90, 0x8f, 0x04, 0x4b, 0xbf, 0xb1, 0xd8, 0x7d, 0x0a, 0xff, 0x2f, 0x29, 0xf1, 0xfa, 0xa9, 0x88,
        0x55, 0x63, 0xd2, 0x18, 0xb1, 0xfa, 0x17, 0x67, 0xda, 0xed, 0x08, 0xef, 0xf3, 0x6b, 0xab, 0x42,
        0x94, 0x50, 0x21, 0x01, 0xec, 0x02, 0x10, 0x9a, 0xb0, 0x7e, 0xa9, 0x35, 0x5e, 0xb7, 0x11, 0xef,
    };
    enum { PARAM = 0x400, SEED = 0x600, OUTPUT = 0x700 };
    BYTE prno[] = { 0xb9, 0x3c, 0, 0x24 };
    if (argc != 2)
        return 2;
    void *module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!module) {
        fprintf(stderr, "%s\n", dlerror());
        return 2;
    }
    Instruction execute = (Instruction) dlsym(module, "z900_dyn_perform_random_number_operation");
    if (!execute) {
        fprintf(stderr, "%s\n", dlerror());
        return 2;
    }

    regs.sysblk = &sysblk;
    regs.mainstor = storage;
    regs.mainlim = sizeof(storage) - 1;
    regs.storkeys = keys;
    regs.arch_mode = ARCH_900_IDX;
    regs.host = true;
    regs.hostregs = &regs;
    regs.psw.AMASK = AMASK24;
    regs.facility_list[57 / 8] = 0x80 >> (57 % 8);
    regs.tlbID = 1;
    SET_AEA_MODE(&regs);
    sysblk.mainstor = storage;
    sysblk.mainsize = sizeof(storage);
    sysblk.storkeys = keys;

    for (int i = 0; i < 32; ++i)
        storage[SEED + i] = i;
    memset(storage + OUTPUT - 1, 0xa5, sizeof(expected) + 2);
    regs.GR_L(0) = 0x83;
    regs.GR_L(1) = PARAM;
    regs.GR_L(4) = SEED;
    regs.GR_L(5) = 32;
    execute(prno, &regs);
    if (regs.psw.cc || regs.GR_L(4) != SEED || regs.GR_L(5) != 32
        || fetch_fw(storage + PARAM + 4) != 1 || fetch_dw(storage + PARAM + 8)) {
        fprintf(stderr, "PRNO seed: CC %u, input %08x/%u, reseed counter %u\n",
                regs.psw.cc, regs.GR_L(4), regs.GR_L(5), fetch_fw(storage + PARAM + 4));
        return 1;
    }

    regs.GR_L(0) = 3;
    regs.GR_L(2) = OUTPUT;
    regs.GR_L(3) = sizeof(expected);
    execute(prno, &regs);
    if (regs.psw.cc || regs.GR_L(2) != OUTPUT || regs.GR_L(3)
        || memcmp(storage + OUTPUT, expected, sizeof(expected))
        || storage[OUTPUT - 1] != 0xa5 || storage[OUTPUT + sizeof(expected)] != 0xa5
        || fetch_fw(storage + PARAM + 4) != 2
        || fetch_dw(storage + PARAM + 8) != sizeof(expected)) {
        fprintf(stderr, "PRNO generate: CC %u, output %08x/%u, reseed counter %u\n",
                regs.psw.cc, regs.GR_L(2), regs.GR_L(3), fetch_fw(storage + PARAM + 4));
        return 1;
    }
    return 0;
}
