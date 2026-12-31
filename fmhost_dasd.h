/* Copyright 2026 Dezota LLC. Released under the Q Public License of herclin.c.
 * Read-only compressed DASD metrics for the local FrameMaestro Host supervisor. */
#ifndef FMHOST_DASD_H
#define FMHOST_DASD_H

#include "dasdblks.h"
#include "cckddasd.h"

#define FMHOST_DASD_PREFIX "FMHOSTDASD1 "

typedef struct
{
    unsigned lcss, address, reads, writes;
    U64 readbytes, writebytes;
    char media[ FMHOST_DEVICE_NAME_LIMIT * 2 + 1 ];
}
FMHOST_DASD_VOLUME;

static void fmhost_dasd_volumes( const char* token )
{
    FMHOST_DASD_VOLUME volumes[ FMHOST_DEVICE_LIMIT ];
    char reply[ FMHOST_DEVICE_LIMIT * (FMHOST_DEVICE_NAME_LIMIT * 2 + 64) + 1 ];
    unsigned count = 0, visited = 0, i;
    bool partial = false;
    size_t length = 0;
    DEVBLK* dev;

    if (try_obtain_lock( &sysblk.config ))
    {
        fmhost_inspection_reply( FMHOST_DASD_PREFIX "%s busy\n", token );
        return;
    }
    for (dev = sysblk.firstdev; dev; dev = dev->nextdev)
    {
        FMHOST_DASD_VOLUME* volume;
        if (++visited > 4096 || count == FMHOST_DEVICE_LIMIT)
        {
            partial = true;
            break;
        }
        if (!dev->allocated)
            continue;
        if (try_obtain_lock( &dev->lock ))
        {
            partial = true;
            continue;
        }
        if (dev->cckd_ext)
        {
            volume = &volumes[ count++ ];
            volume->lcss = SSID_TO_LCSS( dev->ssid );
            volume->address = dev->devnum;
            if (dev->cckd64)
            {
                const CCKD64_EXT* cckd = dev->cckd_ext;
                volume->reads = CCKD_STAT_READ( cckd->totreads );
                volume->writes = CCKD_STAT_READ( cckd->totwrites );
                volume->readbytes = CCKD_STAT_READ( cckd->totreadbytes );
                volume->writebytes = CCKD_STAT_READ( cckd->totwritebytes );
            }
            else
            {
                const CCKD_EXT* cckd = dev->cckd_ext;
                volume->reads = CCKD_STAT_READ( cckd->totreads );
                volume->writes = CCKD_STAT_READ( cckd->totwrites );
                volume->readbytes = CCKD_STAT_READ( cckd->totreadbytes );
                volume->writebytes = CCKD_STAT_READ( cckd->totwritebytes );
            }
            fmhost_device_media( dev, volume->media );
        }
        RELEASE_DEVLOCK( dev );
    }
    release_lock( &sysblk.config );

    reply[0] = 0;
    for (i = 0; i < count; ++i)
    {
        const FMHOST_DASD_VOLUME* volume = &volumes[i];
        int written = snprintf( reply + length, sizeof( reply ) - length, " %04X:%04X:%08X:%08X:%016" PRIX64 ":%016" PRIX64 ":%s",
            volume->lcss, volume->address, volume->reads, volume->writes,
            volume->readbytes, volume->writebytes, volume->media );
        if (written < 0 || (size_t) written >= sizeof( reply ) - length)
        {
            fmhost_inspection_reply( FMHOST_DASD_PREFIX "%s unavailable\n", token );
            return;
        }
        length += (size_t) written;
    }
    fmhost_inspection_reply( FMHOST_DASD_PREFIX "%s VOLUMES %u%s\n", token, partial ? 1U : 0U, reply );
}

static bool fmhost_inspect_dasd( const char* command )
{
    char token[37];
    const char* body;

    if (strncmp( command, FMHOST_DASD_PREFIX, sizeof( FMHOST_DASD_PREFIX ) - 1 ))
        return false;
    body = command + sizeof( FMHOST_DASD_PREFIX ) - 1;
    if (strlen( body ) != 38 || body[36] != ' ' || (body[37] != 'S' && body[37] != 'V'))
        return true;
    memcpy( token, body, 36 );
    token[36] = 0;
    if (!fmhost_device_request_id( token ))
        return true;
    if (body[37] == 'V')
        fmhost_dasd_volumes( token );
    else
        fmhost_inspection_reply( FMHOST_DASD_PREFIX "%s SUMMARY"
            " %016" PRIX64 " %016" PRIX64 " %016" PRIX64 " %016" PRIX64
            " %016" PRIX64 " %016" PRIX64 " %016" PRIX64 " %016" PRIX64 "\n",
            token, CCKD_STAT_READ( cckdblk.stats_reads ), CCKD_STAT_READ( cckdblk.stats_writes ),
            CCKD_STAT_READ( cckdblk.stats_readbytes ), CCKD_STAT_READ( cckdblk.stats_writebytes ),
            CCKD_STAT_READ( cckdblk.stats_cachehits ), CCKD_STAT_READ( cckdblk.stats_cachemisses ),
            CCKD_STAT_READ( cckdblk.stats_iowaits ), CCKD_STAT_READ( cckdblk.stats_cachewaits ));
    return true;
}
#endif
