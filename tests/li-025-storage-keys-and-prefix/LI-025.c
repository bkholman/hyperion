/* SPDX-License-Identifier: QPL-1.0
   Copyright 2026 Dezota LLC */

#include "hstdinc.h"
#include "hercules.h"
#include "opcode.h"
#include "inline.h"
#include <assert.h>

static REGS regs;
static _Alignas(4096) BYTE storage[16384];
static BYTE keys[8];
static REGS guest_regs;
static jmp_buf interrupted;
static int interruption;

typedef void (*Instruction)(BYTE *, REGS *);

extern void s370_insert_storage_key_extended(BYTE *, REGS *);
extern void s370_set_storage_key_extended(BYTE *, REGS *);
extern void s370_set_address_space_control(BYTE *, REGS *);
extern void s390_set_address_space_control(BYTE *, REGS *);
extern void s370_set_secondary_asn(BYTE *, REGS *);
extern void s370_program_call(BYTE *, REGS *);

void s370_program_interrupt(REGS *registers, int code)
{
    assert(registers == &regs);
    interruption = code;
    longjmp(interrupted, 1);
}

static int execute(Instruction handler, BYTE instruction[])
{
    interruption = 0;
    if (setjmp(interrupted) == 0)
        handler(instruction, &regs);
    return interruption;
}

static void setup_cpu(void)
{
    memset(&regs, 0, sizeof(regs));
    memset(storage, 0, sizeof(storage));
    memset(keys, 0, sizeof(keys));
    regs.sysblk = &sysblk;
    regs.host = true;
    regs.hostregs = &regs;
    regs.guestregs = &guest_regs;
    regs.arch_mode = ARCH_370_IDX;
    regs.mainstor = storage;
    regs.mainlim = sizeof(storage) - 1;
    regs.storkeys = keys;
    regs.program_interrupt = s370_program_interrupt;
    regs.psw.states = BIT(PSW_EC_BIT);
    regs.psw.AMASK = AMASK24;
    regs.psw.IA_L = 0x200;
    regs.ip = storage + 0x200;
    regs.psw.cc = 2;
    regs.tlbID = 1;
    sysblk.mainstor = storage;
    sysblk.mainsize = sizeof(storage);
    sysblk.storkeys = keys;
    SET_AEA_MODE(&regs);
}

static void verify_keys(void)
{
    setup_cpu();
    regs.GR_L(5) = 0x41234567;
    regs.GR_L(2) = 0;
    keys[0] = 0xa0;
    keys[1] = 0xbc;

    BYTE read_key[] = {0xb2, 0x29, 0, 0x52};
    BYTE set_key[] = {0xb2, 0x2b, 0, 0x12};
    assert(execute(s370_insert_storage_key_extended, read_key) == 0);
    assert(regs.GR_L(5) == 0x412345a4);

    /* The upper half's private bad-frame bit survives the internal
       4 KiB merge, but never appears in a reported architectural key. */
    DEVBLK device = {.storkeys = keys};
    keys[1] |= STORKEY_BADFRM;
    assert(ARCH_DEP(_get_storage_key)(0, 4) == (0xa4 | STORKEY_BADFRM));
    assert(ARCH_DEP(_get_dev_storage_key)(&device, 0, 4) == (0xa4 | STORKEY_BADFRM));
    assert(ARCH_DEP(get_dev_4K_storage_key)(&device, 0) == 0xa4);
    assert(execute(s370_insert_storage_key_extended, read_key) == 0);
    assert(regs.GR_L(5) == 0x412345a4);

    regs.PX = 0x1000;
    keys[0] = 0xa4;
    keys[1] = 0xb0;
    keys[2] = 0x42;
    keys[3] = 0x66;
    keys[4] = 0xe2;
    keys[5] = 0x26;
    regs.GR_L(1) = 0x58;
    assert(execute(s370_set_storage_key_extended, set_key) == 0);
    assert(keys[0] == 0xa4 && keys[1] == 0xb0);
    assert(keys[2] == 0x58 && keys[3] == 0x58);
    assert(keys[4] == 0xe2 && keys[5] == 0x26);
    assert(execute(s370_insert_storage_key_extended, read_key) == 0);
    assert(regs.GR_L(5) == 0x41234558);
    regs.GR_L(2) = 0x1000;
    assert(execute(s370_insert_storage_key_extended, read_key) == 0);
    assert(regs.GR_L(5) == 0x412345a4);
    regs.GR_L(1) = 0x72;
    assert(execute(s370_set_storage_key_extended, set_key) == 0);
    assert(keys[0] == 0x72 && keys[1] == 0x72);
    assert(keys[2] == 0x58 && keys[3] == 0x58);
    assert(keys[4] == 0xe2 && keys[5] == 0x26);
}

static void setup_das(void)
{
    setup_cpu();
    regs.psw.sysmask = 0x04;
    regs.CR_L(0) = 0x04400000;
    regs.CR_L(1) = 0x800;
    regs.CR_L(3) = 0xe0f09753;
    regs.CR_L(4) = 0x00052468;
    regs.CR_L(5) = 0x80000b00;
    regs.CR_L(7) = 0x900;
    regs.CR_L(14) = 0x00080001;
    STORE_FW(storage + 0x800, 0xf0000ac0);
    STORE_FW(storage + 0x900, 0xf0000ad0);
    STORE_FW(storage + 0xa00, 0xf0000ae0);
    STORE_FW(storage + 0xac0, 0x00000010);
    STORE_FW(storage + 0xad0, 0x00000018);
    STORE_FW(storage + 0xae0, 0x00000008);
    STORE_FW(storage + 0x1004, 0x00001400);
    STORE_FW(storage + 0x1420, 0x1600);
    STORE_FW(storage + 0x1424, 0x5e050000);
    STORE_FW(storage + 0x1428, 0xa00);
    STORE_FW(storage + 0x142c, 0x80000b80);
    STORE_FW(storage + 0xb04, 0x00000c01);
    STORE_FW(storage + 0xc30, 0x80000000);
    STORE_FW(storage + 0xc34, 0x260);
    STORE_FW(storage + 0xc38, 0x99112233);
    STORE_FW(storage + 0xc3c, 0x00180000);
    storage[0x1601] = 0x30;
    SET_AEA_MODE(&regs);
}

static void verify_sac(void)
{
    setup_das();
    for (BYTE mode = 2; mode <= 3; mode++)
    {
        assert(execute(s370_set_address_space_control, (BYTE[]){0xb2, 0x19, mode, 0}) == 6);
        assert(regs.psw.asc == 0 && regs.psw.cc == 2);
    }
    assert(execute(s370_set_address_space_control, (BYTE[]){0xb2, 0x19, 1, 0}) == 0);
    assert(regs.psw.asc == 0x80);
    assert(execute(s370_set_address_space_control, (BYTE[]){0xb2, 0x19, 0, 0}) == 0);
    assert(regs.psw.asc == 0);

    setup_das();
    regs.arch_mode = ARCH_390_IDX;
    assert(execute(s390_set_address_space_control, (BYTE[]){0xb2, 0x19, 3, 0}) == 0);
    assert(regs.psw.asc == 0xc0);
}

static void verify_ssar(void)
{
    BYTE instruction[] = {0xb2, 0x25, 0, 0x10};
    const U32 aft[] = {0x01001400, 0x00001400, 0x00100000, 0x00001400};
    const U32 ast[] = {0x80000b80, 0x40000000, 0x80000b80, 0x80000b80};
    const int expected[] = {0x17, 0x17, 5, 0};
    for (size_t index = 0; index < sizeof(expected) / sizeof(expected[0]); index++)
    {
        setup_das();
        regs.GR_L(1) = 0x42;
        STORE_FW(storage + 0x1004, aft[index]);
        STORE_FW(storage + 0x142c, ast[index]);
        assert(execute(s370_set_secondary_asn, instruction) == expected[index]);
        assert(regs.CR_L(3) == (expected[index] ? 0xe0f09753 : 0xe0f00042));
        assert(regs.CR_L(7) == (expected[index] ? 0x900 : 0xa00));
    }
}

static void verify_linkage(void)
{
    BYTE pc[] = {0xb2, 0x18, 0x01, 0x03};
    const U32 linkage[] = {0x01000c01, 0x00004001, 0x80000c01};
    const int pc_status[] = {0x1f, 5, 0x22};
    for (size_t index = 0; index < sizeof(linkage) / sizeof(linkage[0]); index++)
    {
        setup_das();
        STORE_FW(storage + 0xb04, linkage[index]);
        assert(execute(s370_program_call, pc) == pc_status[index]);
        assert(regs.CR_L(1) == 0x800 && regs.CR_L(4) == 0x52468);
    }
}

extern void s370_set_prefix(BYTE *, REGS *);

static void verify_prefix(void)
{
    setup_cpu();
    STORE_FW(storage + 0x400, 0x01001000);
    assert(execute(s370_set_prefix, (BYTE[]){0xb2, 0x10, 0x04, 0x00}) == 0);
    assert(regs.PX == 0x1000);
}

static void verify_trace(void)
{
    setup_das();
    regs.GR_L(1) = 0x42;
    STORE_FW(storage + 0x54, 0x80000500);
    STORE_FW(storage + 0x500, 0x600);
    STORE_FW(storage + 0x504, 0x600);
    STORE_FW(storage + 0x508, 0x660);
    storage[795] = 0x07;
    memset(storage + 0x620, 0x5a, 32);
    assert(execute(s370_set_secondary_asn, (BYTE[]){0xb2, 0x25, 0, 0x10}) == 0);
    assert(fetch_fw(storage + 0x500) == 0x620);
    assert(storage[0x622] == 0xb0);
    assert(fetch_hw(storage + 0x628) == 0x2468);
    assert(fetch_hw(storage + 0x62a) == 0x42);
    assert(storage[0x635] == 0x07);
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    hthreads_internal_init();
    initialize_lock(&sysblk.intlock);
    initialize_lock(&sysblk.mainlock);
    initialize_lock(&sysblk.todlock);
    sysblk.intowner = LOCK_OWNER_NONE;
    sysblk.mainowner = LOCK_OWNER_NONE;
    sysblk.arch_mode = ARCH_370_IDX;
    sysblk.maxcpu = 1;
    if (!strcmp(argv[1], "keys"))
        verify_keys();
    else if (!strcmp(argv[1], "prefix"))
        verify_prefix();
    else if (!strcmp(argv[1], "sac"))
        verify_sac();
    else if (!strcmp(argv[1], "ssar"))
        verify_ssar();
    else if (!strcmp(argv[1], "trace"))
        verify_trace();
    else if (!strcmp(argv[1], "linkage"))
        verify_linkage();
    else
        return 2;
    return 0;
}
