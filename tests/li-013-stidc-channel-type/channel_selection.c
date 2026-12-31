/* SPDX-License-Identifier: QPL-1.0
 * Copyright 2026 Dezota LLC
 */

#include "hstdinc.h"
#include "hercules.h"
#include "devtype.h"
#include "opcode.h"
#include "chsc.h"
#include <assert.h>

/* One CPU and inert channels. The fixture never starts a device worker. */
SYSBLK sysblk;
static DEVBLK disk;
static DEVBLK console;
static DEVHND handler;
static REGS regs;
static BYTE storage[8192];
static BYTE keys[4];

extern void s370_connect_channel_set(BYTE inst[], REGS *registers);
extern void s370_disconnect_channel_set(BYTE inst[], REGS *registers);

DEVBLK *find_device_by_devnum(U16 chanset, U16 devnum)
{
    for (DEVBLK *dev = sysblk.firstdev; dev; dev = dev->nextdev)
        if (dev->chanset == chanset && dev->devnum == devnum && IS_DEV(dev))
            return dev;
    return NULL;
}

static void init_device(DEVBLK *dev, U16 address, BYTE path)
{
    initialize_lock(&dev->lock);
    dev->allocated = 1;
    dev->pmcw.flag5 = PMCW5_V;
    dev->devnum = address;
    dev->chptype[0] = path;
    dev->mainstor = storage;
    dev->mainlim = sizeof(storage) - 1;
    dev->storkeys = keys;
    dev->hnd = &handler;
    dev->ioint.dev = dev;
    dev->ioint.pending = 1;
    dev->pciioint.dev = dev;
    dev->pciioint.pcipending = 1;
#if defined(OPTION_SHARED_DEVICES)
    dev->shioactive = DEV_SYS_LOCAL;
#endif
}

int main(int argc, char *argv[])
{
    bool expect_connect = false;
    bool expect_disconnect = false;
    bool expect_identification = false;
    for (int index = 1; index < argc; index++)
    {
        if (strcmp(argv[index], "H-005") == 0)
            expect_connect = true;
        else if (strcmp(argv[index], "H-006") == 0)
            expect_disconnect = true;
        else if (strcmp(argv[index], "H-007") == 0)
            expect_identification = true;
        else
            return 2;
    }

    hthreads_internal_init();
    initialize_lock(&sysblk.intlock);
    initialize_lock(&sysblk.iointqlk);
    sysblk.intowner = LOCK_OWNER_NONE;
    sysblk.arch_mode = ARCH_370_IDX;
    sysblk.maxcpu = 1;
    sysblk.regs[0] = &regs;
    regs.arch_mode = ARCH_370_IDX;
    regs.cpumodel = 0x3033;
    regs.hostregs = &regs;
    regs.mainstor = storage;
    regs.PX = 0x1000;
    regs.GR_L(1) = 0xffff;
    regs.GR_L(2) = 0xff0000;
    init_device(&disk, 0x0390, CHP_TYPE_EIO);
    init_device(&console, 0x0009, CHP_TYPE_EIO);
    sysblk.firstdev = &disk;
    disk.nextdev = &console;

    PSA_3XX *prefix = (PSA_3XX *)(storage + regs.PX);


    s370_connect_channel_set((BYTE[]){0xb2, 0, 0x10, 0}, &regs);
    const int connect_cc = regs.psw.cc;
    const int channel_after_connect = testch(&regs, 0x0300);
    printf("H-005 invalid CONCS cc=%d TEST CHANNEL cc=%d\n", connect_cc, channel_after_connect);
    assert(connect_cc == 3 && channel_after_connect == (expect_connect ? 3 : 0));

    s370_connect_channel_set((BYTE[]){0xb2, 0, 0, 0}, &regs);
    assert(regs.psw.cc == 0 && testch(&regs, 0x0300) == 0);
    s370_disconnect_channel_set((BYTE[]){0xb2, 1, 0x20, 0}, &regs);
    const int disconnect_cc = regs.psw.cc;
    const int channel_after_disconnect = testch(&regs, 0x0300);
    printf("H-006 high bits DISCS cc=%d TEST CHANNEL cc=%d\n",
           disconnect_cc, channel_after_disconnect);
    assert(disconnect_cc == (expect_disconnect ? 0 : 3));
    assert(channel_after_disconnect == (expect_disconnect ? 3 : 0));

    s370_connect_channel_set((BYTE[]){0xb2, 0, 0, 0}, &regs);
    assert(regs.psw.cc == 0);
    s370_disconnect_channel_set((BYTE[]){0xb2, 1, 0, 0}, &regs);
    assert(regs.psw.cc == 0 && testch(&regs, 0x0300) == 3);
    s370_connect_channel_set((BYTE[]){0xb2, 0, 0, 0}, &regs);
    assert(regs.psw.cc == 0);

    const BYTE path_types[] = {CHP_TYPE_BLOCK, CHP_TYPE_EIO};
    for (unsigned i = 0; i < sizeof(path_types); i++)
    {
        disk.chptype[0] = path_types[i];
        regs.CR_L(0) = 0;
        assert(stchan_id(&regs, 0x0300) == 0);
        const U32 disabled = fetch_fw(prefix->chanid);
        regs.CR_L(0) = CR0_BMPX;
        assert(stchan_id(&regs, 0x0300) == 0);
        const U32 enabled = fetch_fw(prefix->chanid);
        printf("H-007 %s CR0.BMPX off=%08x on=%08x\n",
               i == 0 ? "block" : "3033 EIO", disabled, enabled);
        assert(disabled == (expect_identification ? CHANNEL_SEL : CHANNEL_BMX));
        assert(enabled == CHANNEL_BMX);
    }
    assert(stchan_id(&regs, 0) == 0 && fetch_fw(prefix->chanid) == CHANNEL_MPX);
    regs.cpumodel = 0x3090;
    regs.CR_L(0) = 0;
    assert(stchan_id(&regs, 0x0300) == 0 && fetch_fw(prefix->chanid) == CHANNEL_BMX);
    return 0;
}
