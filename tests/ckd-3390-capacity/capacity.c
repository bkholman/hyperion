/* Copyright (c) 2026 Dezota LLC
 * SPDX-License-Identifier: QPL-1.0
 */

#include "hstdinc.h"
#include "hercules.h"
#include "devtype.h"
#include "opcode.h"
#include "chsc.h"
#include <assert.h>
#include <dlfcn.h>
#include "dasdblks.h"
#include "dasdtab.h"

extern void s370_start_io(BYTE inst[], REGS *registers);
extern DEVHND ckd_dasd_device_hndinfo;
extern void s370_test_io(BYTE inst[], REGS *registers);

static DEVBLK *disk;
static REGS regs;
static BYTE storage[8192];
static BYTE keys[4];
enum { NORMAL = CSW_CE | CSW_DE };

static U32 device_requested;
static U32 device_residual;
static BYTE device_more;
static BYTE device_status;
static unsigned data_commands;

static void record_execute(DEVBLK *dev, BYTE code, BYTE flags, BYTE chained, U32 count,
                           BYTE previous, int sequence, BYTE *data, BYTE *more,
                           BYTE *status, U32 *residual)
{
    ckd_dasd_device_hndinfo.exec(dev, code, flags, chained, count, previous, sequence,
                                data, more, status, residual);
    if (code == 0x1d)
    {
        device_requested = count;
        device_residual = *residual;
        device_more = *more;
        device_status = *status;
        ++data_commands;
    }
}

static void wait_worker_exit(void)
{
    for (unsigned poll = 0; poll < 5000; ++poll)
    {
        bool done;
        OBTAIN_IOQLOCK();
        done = !sysblk.devtnbr;
        RELEASE_IOQLOCK();
        if (done)
            return;
        struct timespec delay = {0, 1000000};
        nanosleep(&delay, NULL);
    }
    assert(!"channel worker did not exit");
}

static void init_channel(void)
{
    initialize_lock(&sysblk.intlock);
    initialize_lock(&sysblk.config);

    initialize_lock(&sysblk.iointqlk);
    initialize_lock(&sysblk.ioqlock);
    initialize_condition(&sysblk.ioqcond);
    sysblk.intowner = LOCK_OWNER_NONE;
    sysblk.arch_mode = ARCH_370_IDX;
    sysblk.maxcpu = 1;
    sysblk.devtmax = -1; /* Exit this worker when its queue is empty. */
    sysblk.devprio = get_thread_priority();
    sysblk.regs[0] = &regs;
    sysblk.mainstor = storage;
    sysblk.mainsize = sizeof(storage);
    sysblk.storkeys = keys;

    regs.arch_mode = ARCH_370_IDX;
    regs.cpumodel = 0x3033;
    regs.hostregs = &regs;
    regs.mainstor = storage;
    regs.mainlim = sizeof(storage) - 1;
    regs.PX = 0x1000;

    initialize_lock(&disk->lock);
    disk->typname = "3390";
    disk->allocated = 1;
    disk->pmcw.flag5 = PMCW5_V;
    disk->devnum = 0x0390;
    disk->chptype[0] = CHP_TYPE_EIO;
    disk->mainstor = storage;
    disk->mainlim = sizeof(storage) - 1;
    disk->storkeys = keys;
    disk->devprio = sysblk.devprio;
    disk->ioint.dev = disk;
    disk->ioint.pending = 1;
    disk->pciioint.dev = disk;
    disk->pciioint.pcipending = 1;
    disk->attnioint.dev = disk;
    disk->attnioint.attnpending = 1;
    sysblk.firstdev = disk;
}

enum { START = 0x700, SEEK = 0x600, COMPARE = 0x610, SOURCE = 0x400 };

static void write_ccw(BYTE *destination, BYTE code, U32 address, BYTE flags, U16 length)
{
    STORE_FW(destination, address);
    destination[0] = code;
    destination[4] = flags;
    destination[5] = 0;
    STORE_HW(destination + 6, length);
}

static void format_track(unsigned keylen, unsigned datalen, unsigned cells, bool sli)
{
    BYTE *ccw = storage + START;
    BYTE *data = storage + SOURCE;
    PSA_3XX *prefix = (PSA_3XX *)(storage + regs.PX);
    BYTE tio[] = {0x9d, 0, 3, 0x90};
    memset(storage + SEEK, 0, 6);
    storage[SEEK + 5] = 1;
    memcpy(storage + COMPARE, (BYTE[]){0, 0, 0, 1, 1}, 5);
    const U16 count = CKD_RECHDR_SIZE + keylen + datalen;
    memcpy(data, (BYTE[]){0, 0, 0, 1, 2, keylen, 0, datalen}, CKD_RECHDR_SIZE);
    memset(data + CKD_RECHDR_SIZE, 0x5a, keylen + datalen);
    write_ccw(ccw, 0x07, SEEK, CCW_FLAGS_CC, 6);
    write_ccw(ccw + 8, 0x31, COMPARE, CCW_FLAGS_CC, 5);
    write_ccw(ccw + 16, 0x08, START + 8, 0, 0);
    write_ccw(ccw + 24, 0x1d, SOURCE, sli ? CCW_FLAGS_SLI : 0, count);
    STORE_FW(prefix->caw, START);
    memset(prefix->csw, 0xa5, sizeof(prefix->csw));
    regs.ip = storage + 0x200;

    s370_start_io((BYTE[]){0x9c, 1, 3, 0x90}, &regs);
    assert(regs.psw.cc == 0);
    wait_worker_exit();
    s370_test_io(tio, &regs);
    assert(regs.psw.cc == 1);
    printf("case cells=%u sli=%u handler=%02X/%u/%u/%u csw=",
           cells, sli, device_status, device_requested, device_residual, device_more);
    for (size_t index = 0; index < sizeof(prefix->csw); ++index)
        printf("%02X", prefix->csw[index]);
    printf(" sense=%02X%02X%02X%02X\n", disk->sense[0], disk->sense[1], disk->sense[2], disk->sense[3]);
    fflush(stdout);
    assert(data_commands == 1);
    BYTE expected_csw[] = {0, 0, 7, 0x20, NORMAL, 0, 0, 0};
    if (cells > 1749)
    {
        expected_csw[4] |= CSW_UC;
        assert(device_requested == count && device_residual == count && !device_more &&
               device_status == (NORMAL | CSW_UC) && (disk->sense[1] & SENSE1_ITF));
    }
    else
    {
        assert(device_requested == count && !device_residual && !device_more && device_status == NORMAL);
    }
    assert(memcmp(prefix->csw, expected_csw, sizeof(expected_csw)) == 0);
    s370_test_io(tio, &regs);
    assert(regs.psw.cc == 0 && !sysblk.iointq);
}

static void probe_media(char *path, unsigned keylen, unsigned datalen, unsigned cells, bool sli)
{
    CIFBLK *image = open_ckd_image(path, NULL, O_RDWR, IMAGE_OPEN_QUIET);
    assert(image);
    disk = &image->devblk;
    init_channel();
    disk->shareable = 0;
    DEVHND attached = *disk->hnd;
    attached.exec = record_execute;
    disk->hnd = &attached;
    format_track(keylen, datalen, cells, sli);
    assert(close_ckd_image(image) == 0);
}

int main(int argc, char *argv[])
{
    assert(argc == 4);
    assert(initialize_utility(argc, argv, "ckd-channel", "scratch CKD channel fixture", NULL) == argc);
    Dl_info image;
    assert(dladdr((const void *)s370_start_io, &image));
    printf("engine=%s\n", image.dli_fname);
    assert(dladdr((const void *)ckd_dasd_device_hndinfo.exec, &image));
    printf("device=%s\n", image.dli_fname);
    const bool sli = strcmp(argv[3], "set") == 0;
    assert(sli || strcmp(argv[3], "clear") == 0);
    if (strcmp(argv[2], "under") == 0)
        probe_media(argv[1], 0, 22, 1739, sli);
    else if (strcmp(argv[2], "fit") == 0)
        probe_media(argv[1], 3, 22, 1749, sli);
    else
    {
        assert(strcmp(argv[2], "reject") == 0);
        probe_media(argv[1], 3, 23, 1750, sli);
    }
    return 0;
}
