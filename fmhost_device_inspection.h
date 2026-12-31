/* Copyright 2026 Dezota LLC. Released under the Q Public License of herclin.c.
 * Read-only device observations for the local FrameMaestro Host supervisor. */
#ifndef FMHOST_DEVICE_INSPECTION_H
#define FMHOST_DEVICE_INSPECTION_H
#define FMHOST_DEVICE_PREFIX "FMHOSTDEV1 "
#define FMHOST_DEVICE_DETAIL_PREFIX "FMHOSTDEV2 "
#define FMHOST_DEVICE_PAGE_PREFIX "FMHOSTDEV3 "
#define FMHOST_DEVICE_PAGE_SIZE 64
#define FMHOST_DEVICE_SLOT_COUNT (FEATURE_LCSS_MAX * 65536U)
#define FMHOST_DEVICE_LIMIT 128
#define FMHOST_DEVICE_NAME_LIMIT 128
#define FMHOST_DEVICE_CLASS_LIMIT 8
#define FMHOST_DEVICE_PMCW_BYTES 28

_Static_assert( sizeof( PMCW ) == FMHOST_DEVICE_PMCW_BYTES, "Unexpected PMCW layout" );

typedef struct
{
    U16 lcss, address, subchannel, type;
    unsigned flags;
    char media[ FMHOST_DEVICE_NAME_LIMIT * 2 + 1 ];
    char devclass[ FMHOST_DEVICE_CLASS_LIMIT + 1 ];
    char pmcw[ FMHOST_DEVICE_PMCW_BYTES * 2 + 1 ];
}
FMHOST_DEVICE_SAMPLE;

static bool fmhost_device_request_id( const char* token )
{
    size_t i;
    if (strlen( token ) != 36)
        return false;
    for (i = 0; i < 36; ++i)
    {
        if (i == 8 || i == 13 || i == 18 || i == 23)
        {
            if (token[ i ] != '-')
                return false;
        }
        else if (!strchr( "0123456789ABCDEF", token[ i ] ))
            return false;
    }
    return true;
}

static void fmhost_device_media( const DEVBLK* dev, char* hex )
{
    static const char digits[] = "0123456789ABCDEF";
    const char* leaf = dev->filename;
    const char* end = memchr( leaf, 0, sizeof( dev->filename ));
    const char* cursor;
    size_t i, length;

    hex[ 0 ] = '-';
    hex[ 1 ] = 0;
    if (!end || end == leaf || dev->console || *leaf == '|' || *leaf == '*')
        return;
    for (cursor = leaf; cursor < end; ++cursor)
        if (*cursor == '/' || *cursor == '\\')
            leaf = cursor + 1;
    length = end - leaf;
    if (!length || length > FMHOST_DEVICE_NAME_LIMIT)
        return;
    for (i = 0; i < length; ++i)
    {
        unsigned char byte = (unsigned char) leaf[ i ];
        if (byte < 32 || byte == 127)
            return;
    }
    for (i = 0; i < length; ++i)
    {
        unsigned char byte = (unsigned char) leaf[ i ];
        hex[ 2 * i ] = digits[ byte >> 4 ];
        hex[ 2 * i + 1 ] = digits[ byte & 0x0F ];
    }
    hex[ 2 * length ] = 0;
}

static void fmhost_device_details( DEVBLK* dev, FMHOST_DEVICE_SAMPLE* sample, bool include_unassigned )
{
    static const char digits[] = "0123456789ABCDEF";
    const BYTE* pmcw = (const BYTE*) &dev->pmcw;
    char* devclass = NULL;
    size_t i;

    memcpy( sample->devclass, "-", 2 );
    memcpy( sample->pmcw, "-", 2 );
    if (!(dev->pmcw.flag5 & PMCW5_V) && !include_unassigned)
        return;

    /* Read the class with the same handler as the web console. */
    if (dev->allocated && (dev->pmcw.flag5 & PMCW5_V) && dev->hnd && dev->hnd->query)
        dev->hnd->query( dev, &devclass, 0, NULL );
    if (devclass)
    {
        size_t length = strnlen( devclass, FMHOST_DEVICE_CLASS_LIMIT + 1 );
        if (length && length <= FMHOST_DEVICE_CLASS_LIMIT &&
            strspn( devclass, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789" ) == length)
            memcpy( sample->devclass, devclass, length + 1 );
    }

    /* PMCW contains only architectural byte arrays. Clear reserved fields. */
    for (i = 0; i < FMHOST_DEVICE_PMCW_BYTES; ++i)
    {
        BYTE byte = pmcw[i];
        if (i == 4) byte &= PMCW4_Q | PMCW4_ISC | PMCW4_A;
        if (i == 25) byte &= PMCW25_VISC | PMCW25_TYPE;
        if (i == 26) byte = 0;
        if (i == 27) byte &= PMCW27_I | PMCW27_S;
        sample->pmcw[2 * i] = digits[byte >> 4];
        sample->pmcw[2 * i + 1] = digits[byte & 0x0F];
    }
    sample->pmcw[2 * FMHOST_DEVICE_PMCW_BYTES] = 0;
}

static void fmhost_fill_device_sample( DEVBLK* dev, FMHOST_DEVICE_SAMPLE* sample,
                                       bool details, bool include_unassigned )
{
    sample->lcss = SSID_TO_LCSS( dev->ssid );
    sample->address = dev->devnum;
    sample->subchannel = dev->subchan;
    sample->type = dev->devtype;
    sample->flags = (dev->fd >= 0 ? 1 : 0) | (dev->busy ? 2 : 0) |
        (IOPENDING( dev ) ? 4 : 0) | ((dev->pmcw.flag5 & PMCW5_E) ? 8 : 0);
    if (include_unassigned && !(dev->pmcw.flag5 & PMCW5_V))
    {
        sample->flags &= 8U; /* Only the PMCW enable bit describes a detached slot. */
        memcpy( sample->media, "-", 2 );
    }
    else
    {
        fmhost_device_media( dev, sample->media );
        if (include_unassigned)
            sample->flags |= 16U; /* The slot has a valid device number. */
    }
    if (details)
        fmhost_device_details( dev, sample, include_unassigned );
}

static void fmhost_device_assignment( DEVBLK* dev, char* hex )
{
    static const char digits[] = "0123456789ABCDEF";
    char assignment[ MAX_PATH ] = {0};
    char* devclass = NULL;
    size_t length;

    memcpy( hex, "-", 2 );
    if (!dev->allocated || !(dev->pmcw.flag5 & PMCW5_V) || !dev->hnd || !dev->hnd->query)
        return;

    /* Only an explicit, local detail request includes the handler's assignment.
     * It can contain host paths and is never emitted into the Hercules log. */
    dev->hnd->query( dev, &devclass, sizeof( assignment ), assignment );
    for (length = 0; length < sizeof( assignment ); ++length)
    {
        unsigned char byte = (unsigned char) assignment[ length ];
        if (byte < 32 || byte == 127)
            break;
        hex[ 2 * length ] = digits[ byte >> 4 ];
        hex[ 2 * length + 1 ] = digits[ byte & 15 ];
    }
    if (length)
        hex[ 2 * length ] = 0;
}

static bool fmhost_device_hex( const char* field, size_t width, unsigned* result )
{
    const char* alphabet = "0123456789ABCDEF";
    unsigned value = 0;
    size_t offset;
    for (offset = 0; offset < width; ++offset)
    {
        const char* digit = strchr( alphabet, field[ offset ] );
        if (!digit || *digit == 0)
            return false;
        value = (value << 4) | (unsigned)(digit - alphabet);
    }
    *result = value;
    return true;
}

static bool fmhost_inspect_device_page( const char* command )
{
    enum { token_width = 36, selector_width = 9 };
    FMHOST_DEVICE_SAMPLE samples[ FMHOST_DEVICE_PAGE_SIZE ];
    char assignment[ (MAX_PATH * 2) + 1 ] = "-";
    char token[ token_width + 1 ];
    const char* selector;
    DEVBLK* dev;
    unsigned lcss = 0, identifier = 0, offset = 0, index, count = 0;
    bool page;
    bool has_more = false;

    if (strncmp( command, FMHOST_DEVICE_PAGE_PREFIX, sizeof( FMHOST_DEVICE_PAGE_PREFIX ) - 1 ))
        return false;
    command += sizeof( FMHOST_DEVICE_PAGE_PREFIX ) - 1;
    if (strlen( command ) != token_width + 1 + selector_width || command[ token_width ] != ' ')
        return true;
    memcpy( token, command, token_width );
    token[ token_width ] = 0;
    if (!fmhost_device_request_id( token ))
        return true;

    selector = command + token_width + 1;
    page = selector[ 0 ] == 'P';
    if (page)
    {
        if (!fmhost_device_hex( selector + 1, 8, &offset ) || offset >= FMHOST_DEVICE_SLOT_COUNT ||
            offset % FMHOST_DEVICE_PAGE_SIZE)
            return true;
    }
    else if ((selector[ 0 ] != 'D' && selector[ 0 ] != 'S') ||
             !fmhost_device_hex( selector + 1, 4, &lcss ) || lcss >= FEATURE_LCSS_MAX ||
             !fmhost_device_hex( selector + 5, 4, &identifier ))
        return true;

    if (try_obtain_lock( &sysblk.config ))
    {
        fmhost_inspection_reply( FMHOST_DEVICE_PAGE_PREFIX "%s %s BUSY\n", token, selector );
        return true;
    }
    if (page)
    {
        /* Hercules appends DEVBLKs and reuses detached slots in place. The
         * linked-chain offset stays valid when a device is attached or detached. */
        dev = sysblk.firstdev;
        for (index = 0; dev && index < offset; ++index)
            dev = dev->nextdev;
    }
    else
    {
        for (dev = sysblk.firstdev; dev; dev = dev->nextdev)
        {
            unsigned value = selector[ 0 ] == 'D' ? dev->devnum : dev->subchan;
            if (SSID_TO_LCSS( dev->ssid ) == lcss && value == identifier &&
                (selector[ 0 ] == 'S' || (dev->pmcw.flag5 & PMCW5_V)))
                break;
        }
    }
    for (; dev && count < (page ? FMHOST_DEVICE_PAGE_SIZE : 1U); dev = dev->nextdev)
    {
        if (try_obtain_lock( &dev->lock ))
        {
            release_lock( &sysblk.config );
            fmhost_inspection_reply( FMHOST_DEVICE_PAGE_PREFIX "%s %s BUSY\n", token, selector );
            return true;
        }
        fmhost_fill_device_sample( dev, &samples[ count++ ], true, true );
        if (!page)
            fmhost_device_assignment( dev, assignment );
        RELEASE_DEVLOCK( dev );
    }
    has_more = page && dev;
    release_lock( &sysblk.config );

    for (index = 0; index < count; ++index)
    {
        const FMHOST_DEVICE_SAMPLE* sample = &samples[ index ];
        fmhost_inspection_reply( FMHOST_DEVICE_PAGE_PREFIX "%s %s ROW %04X %04X %04X %04X %02X %s %s %s %s\n",
            token, selector, (unsigned) sample->lcss, (unsigned) sample->address,
            (unsigned) sample->subchannel, (unsigned) sample->type, sample->flags,
            sample->media, sample->devclass, sample->pmcw, assignment );
    }
    fmhost_inspection_reply( FMHOST_DEVICE_PAGE_PREFIX "%s %s END %04X %u\n",
        token, selector, count, has_more ? 1U : 0U );
    return true;
}

static bool fmhost_inspect_devices( const char* command )
{
    const char *token, *prefix;
    FMHOST_DEVICE_SAMPLE samples[ FMHOST_DEVICE_LIMIT ];
    DEVBLK* dev;
    unsigned count = 0, visited = 0, i;
    bool partial = false, details;

    if (fmhost_inspect_device_page( command ))
        return true;

    details = strncmp( command, FMHOST_DEVICE_DETAIL_PREFIX, sizeof( FMHOST_DEVICE_DETAIL_PREFIX ) - 1 ) == 0;
    prefix = details ? FMHOST_DEVICE_DETAIL_PREFIX : FMHOST_DEVICE_PREFIX;
    if (strncmp( command, prefix, strlen( prefix ) ))
        return false;
    token = command + strlen( prefix );
    if (!fmhost_device_request_id( token ))
        return true;
    if (try_obtain_lock( &sysblk.config ))
    {
        fmhost_inspection_reply( "%s%s BUSY\n", prefix, token );
        return true;
    }
    for (dev = sysblk.firstdev; dev; dev = dev->nextdev)
    {
        FMHOST_DEVICE_SAMPLE* sample;
        if (++visited > 4096)
        {
            partial = true;
            break;
        }
        if (!dev->allocated)
            continue;
        if (count == FMHOST_DEVICE_LIMIT)
        {
            partial = true;
            break;
        }
        if (try_obtain_lock( &dev->lock ))
        {
            partial = true;
            continue;
        }
        sample = &samples[ count++ ];
        fmhost_fill_device_sample( dev, sample, details, false );
        RELEASE_DEVLOCK( dev );
    }
    release_lock( &sysblk.config );

    for (i = 0; i < count; ++i)
    {
        FMHOST_DEVICE_SAMPLE* sample = &samples[ i ];
        fmhost_inspection_reply( "%s%s ROW %04X %04X %04X %04X %X %s%s%s%s%s\n",
            prefix, token, (unsigned) sample->lcss, (unsigned) sample->address,
            (unsigned) sample->subchannel, (unsigned) sample->type, sample->flags, sample->media,
            details ? " " : "", details ? sample->devclass : "",
            details ? " " : "", details ? sample->pmcw : "" );
    }
    fmhost_inspection_reply( "%s%s END %04X %u\n", prefix, token, count, partial ? 1U : 0U );
    return true;
}
#endif
