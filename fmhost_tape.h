/* Copyright 2026 Dezota LLC. Released under the Q Public License of herclin.c.
 * Local, read-only AWS tape mounting for the FrameMaestro Host supervisor. */
#ifndef FMHOST_TAPE_H
#define FMHOST_TAPE_H

#define FMHOST_TAPE_PREFIX "FMHOSTTAPE1 "

#if defined(__APPLE__)
#include "tapedev.h"

#define FMHOST_TAPE_READY FMHOST_TAPE_PREFIX "READY\n"
#define FMHOST_TAPE_DIRECTORY "tapes"
#define FMHOST_TAPE_NAME "fmhost-"
#define FMHOST_TAPE_ID_SIZE 32
#define FMHOST_TAPE_NAME_SIZE (sizeof(FMHOST_TAPE_NAME) - 1 + FMHOST_TAPE_ID_SIZE + sizeof(".aws"))
#define FMHOST_TAPE_PATH_SIZE (sizeof(FMHOST_TAPE_DIRECTORY) + FMHOST_TAPE_NAME_SIZE)
#define FMHOST_TAPE_SIZE_LIMIT ((off_t)512 * 1024 * 1024)

static bool fmhost_tape_decode_hex( const char* text, size_t width, bool lower, U16* value )
{
    U16 number = 0;
    size_t i;
    for (i = 0; i < width; ++i)
    {
        unsigned byte = (unsigned char) text[ i ];
        unsigned start = lower ? 'a' : 'A';
        if (byte >= '0' && byte <= '9')
            number = (U16)((number << 4) | (byte - '0'));
        else if (byte >= start && byte <= start + 5)
            number = (U16)((number << 4) | (byte - start + 10));
        else
            return false;
    }
    if (value)
        *value = number;
    return true;
}

static bool fmhost_tape_owned_path( const char* filename )
{
    static const char prefix[] = FMHOST_TAPE_DIRECTORY "/" FMHOST_TAPE_NAME;
    const size_t token = sizeof(prefix) - 1;
    return strlen(filename) == token + FMHOST_TAPE_ID_SIZE + sizeof(".aws") - 1
        && !strncmp(filename, prefix, token)
        && fmhost_tape_decode_hex(filename + token, FMHOST_TAPE_ID_SIZE, true, NULL)
        && !strcmp(filename + token + FMHOST_TAPE_ID_SIZE, ".aws");
}

/* Hercules opens media lazily at the guest's first I/O. Validate the private
 * staged file now, including the first AWS block and its allocated length. */
static bool fmhost_tape_valid_image( const char* name )
{
    struct stat info, candidate;
    BYTE header[6];
    int dir, file = -1;
    unsigned bytes;
    bool valid = false;

    dir = open(FMHOST_TAPE_DIRECTORY, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dir < 0)
        return false;
    if (!fstat(dir, &info) && S_ISDIR(info.st_mode) && info.st_uid == geteuid() &&
        (info.st_mode & 0777) == 0700 && !fstatat(dir, name, &candidate, AT_SYMLINK_NOFOLLOW) &&
        S_ISREG(candidate.st_mode))
        file = openat(dir, name, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (file >= 0 &&
        !fstat(file, &info) && S_ISREG(info.st_mode) && info.st_uid == geteuid() && info.st_nlink == 1 &&
        info.st_dev == candidate.st_dev && info.st_ino == candidate.st_ino &&
        (info.st_mode & 0777) == 0400 && info.st_size >= (off_t)sizeof(header) &&
        info.st_size <= FMHOST_TAPE_SIZE_LIMIT && pread(file, header, sizeof(header), 0) == sizeof(header))
    {
        bytes = (unsigned) header[0] | ((unsigned) header[1] << 8);
        if (!header[2] && !header[3] && !header[5])
        {
            if (!bytes)
                valid = header[4] == AWSTAPE_FLAG1_TAPEMARK;
            else
                valid = (header[4] == AWSTAPE_FLAG1_NEWREC ||
                         header[4] == (AWSTAPE_FLAG1_NEWREC | AWSTAPE_FLAG1_ENDREC)) &&
                        (off_t)bytes <= info.st_size - (off_t)sizeof(header);
        }
    }
    if (file >= 0)
        close(file);
    close(dir);
    return valid;
}

static const char* fmhost_tape_change( U16 lcss, U16 address, U16 subchannel, bool mount,
                                     char* filename, char* name )
{
    DEVBLK* dev;
    const char* result = "missing";
    char empty[] = TAPE_UNLOADED;
    char readonly[] = "ro";
    char noautomount[] = "noautomount";
    char* mount_args[] = {filename, readonly, noautomount};
    char* eject_args[] = {empty};
    int rc;

    if (mount && !fmhost_tape_valid_image(name))
        return "invalid";
    if (try_obtain_lock(&sysblk.config))
        return "busy";
    dev = sysblk.shutbegin || sysblk.shutdown ? NULL : find_device_by_devnum(lcss, address);
    if (!dev)
        goto config_done;
    if (try_obtain_lock(&dev->lock))
    {
        result = "busy";
        goto config_done;
    }
    if (!dev->allocated || dev->devnum != address || SSID_TO_LCSS(dev->ssid) != lcss ||
        dev->subchan != subchannel)
        goto device_done;
    if ((dev->devtype != 0x3420 && dev->devtype != 0x3480) ||
        dev->als || !dev->hnd || !dev->hnd->init || dev->tapedevt != TAPEDEVT_AWSTAPE)
    {
        result = "unsupported";
        goto device_done;
    }
    if (dev->busy || dev->startpending || dev->suspended || dev->resumesuspended ||
        dev->halting || IOPENDING(dev) || (dev->scsw.flag3 & SCSW3_SC_PEND))
    {
        result = "busy";
        goto device_done;
    }
    if (!strcmp(dev->filename, empty))
    {
        if (!mount)
        {
            result = "unloaded";
            goto device_done;
        }
        if (dev->fd >= 0)
        {
            result = "busy";
            goto device_done;
        }
    }
    else if (mount)
    {
        result = "occupied";
        goto device_done;
    }
    else if (!fmhost_tape_owned_path(dev->filename) || !dev->tdparms.logical_readonly)
    {
        result = "unsupported";
        goto device_done;
    }
    else if (strcmp(dev->filename, filename))
    {
        result = "occupied";
        goto device_done;
    }

    /* This is the same typed initialization that devinit uses. Existing
     * startup arguments stay available for the operator and the next IPL. */
    dev->reinit = 1;
    rc = (dev->hnd->init)(dev, mount ? (int)_countof(mount_args) : (int)_countof(eject_args),
                          mount ? mount_args : eject_args);
    dev->reinit = 0;
    result = "failed";
    if (rc >= 0 && dev->tapedevt == TAPEDEVT_AWSTAPE)
    {
        if (mount && !strcmp(dev->filename, filename) && dev->tdparms.logical_readonly)
            result = "mounted";
        else if (!mount && !strcmp(dev->filename, empty) && dev->fd < 0)
            result = "unloaded";
    }

device_done:
    RELEASE_DEVLOCK(dev);
config_done:
    release_lock(&sysblk.config);
    return result;
}

static bool fmhost_change_tape( const char* command )
{
    enum { id_size = 36, verb_at = 52 };
    const char* body;
    const char* verb;
    const char* stage;
    const char* result;
    char id[id_size + 1];
    char name[FMHOST_TAPE_NAME_SIZE];
    char filename[FMHOST_TAPE_PATH_SIZE];
    U16 lcss, address, subchannel;
    bool mount;
    size_t i;

    if (strncmp(command, FMHOST_TAPE_PREFIX, sizeof(FMHOST_TAPE_PREFIX) - 1))
        return false;
    body = command + sizeof(FMHOST_TAPE_PREFIX) - 1;
    if (strlen(body) != verb_at + 6 + FMHOST_TAPE_ID_SIZE ||
        body[36] != ' ' || body[41] != ' ' || body[46] != ' ' || body[51] != ' ')
        return true;
    memcpy(id, body, id_size);
    id[id_size] = 0;
    if (!fmhost_device_request_id(id) ||
        !fmhost_tape_decode_hex(body + 37, 4, false, &lcss) || lcss >= FEATURE_LCSS_MAX ||
        !fmhost_tape_decode_hex(body + 42, 4, false, &address) ||
        !fmhost_tape_decode_hex(body + 47, 4, false, &subchannel))
        return true;
    verb = body + verb_at;
    stage = verb + 6;
    mount = !strncmp(verb, "MOUNT ", 6);
    if ((!mount && strncmp(verb, "EJECT ", 6)) ||
        !fmhost_tape_decode_hex(stage, FMHOST_TAPE_ID_SIZE, false, NULL))
        return true;
    memcpy(name, FMHOST_TAPE_NAME, sizeof(FMHOST_TAPE_NAME) - 1);
    for (i = 0; i < FMHOST_TAPE_ID_SIZE; ++i)
        name[sizeof(FMHOST_TAPE_NAME) - 1 + i] = (char)tolower((unsigned char)stage[i]);
    memcpy(name + sizeof(FMHOST_TAPE_NAME) - 1 + FMHOST_TAPE_ID_SIZE, ".aws", sizeof(".aws"));
    snprintf(filename, sizeof(filename), "%s/%s", FMHOST_TAPE_DIRECTORY, name);
    result = fmhost_tape_change(lcss, address, subchannel, mount, filename, name);
    fmhost_inspection_reply(FMHOST_TAPE_PREFIX "%s %04X %04X %04X %s\n",
                            id, (unsigned)lcss, (unsigned)address, (unsigned)subchannel, result);
    return true;
}

#else
#define FMHOST_TAPE_READY ""
static bool fmhost_change_tape( const char* command )
{
    return !strncmp(command, FMHOST_TAPE_PREFIX, sizeof(FMHOST_TAPE_PREFIX) - 1);
}
#endif
#endif
