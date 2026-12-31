/*
 * Copyright 2026 Dezota LLC.
 * Private read-only main storage observation for the Hercules Host frontend.
 * This file is released under the Q Public License used by herclin.c.
 */

#ifndef FMHOST_STORAGE_INSPECTION_H
#define FMHOST_STORAGE_INSPECTION_H

#define FMHOST_STORAGE_PREFIX "FMHOSTMEM1 "
#define FMHOST_MEASURED_STORAGE_PREFIX "FMHOSTMEM2 "
#define FMHOST_STORAGE_LIMIT 256
#define FMHOST_STORAGE_DEVICE_LIMIT 256

static bool fmhost_storage_parse_hex( const char* field, size_t width, U64* number )
{
    U64 value = 0;
    size_t offset;

    for (offset = 0; offset < width; ++offset)
    {
        const unsigned char digit = (unsigned char) field[ offset ];
        if (digit >= '0' && digit <= '9')
            value = (value << 4) | (digit - '0');
        else if (digit >= 'A' && digit <= 'F')
            value = (value << 4) | (digit - 'A' + 10);
        else
            return false;
    }
    *number = value;
    return true;
}

typedef struct
{
    DEVBLK* locked[ FMHOST_STORAGE_DEVICE_LIMIT ];
    size_t count;
    U64 size;
}
FMHOST_STORAGE_GUARD;

static void fmhost_storage_end( FMHOST_STORAGE_GUARD* guard )
{
    while (guard->count)
        release_lock( &guard->locked[ --guard->count ]->lock );
    RELEASE_INTLOCK( NULL );
    release_lock( &sysblk.config );
}

/* NULL means the guard is held. Other outcomes leave all locks released. A
 * zero byte count is used by observers that independently check each access. */
static const char* fmhost_storage_begin( FMHOST_STORAGE_GUARD* guard, U64 address, size_t count )
{
    const char* result;

    guard->count = 0;
    guard->size = 0;
    // The configuration lock stabilizes the device chain. The interrupt lock
    // stabilizes the CPU stop boundary. Neither lock is waited on from the UI.
    if (try_obtain_lock( &sysblk.config ) != 0)
        return "busy";
    if (TRY_OBTAIN_INTLOCK( NULL ) != 0)
    {
        release_lock( &sysblk.config );
        return "busy";
    }

    guard->size = sysblk.mainsize;
    if (sysblk.shutbegin || sysblk.shutdown || !sysblk.mainstor)
        result = "unavailable";
    else if (sysblk.started_mask || !are_all_cpus_stopped_intlock_held())
        result = "running";
    else if (count > sysblk.mainsize || address > sysblk.mainsize - count)
        result = "out-of-range";
    else
    {
        DEVBLK* dev;

        // A stopped CPU alone does not stop channel programs. Hold each
        // allocated device's lock and refuse active or queued I/O. QDIO can
        // move bytes even when no traditional channel operation is active.
        for (dev = sysblk.firstdev; dev; dev = dev->nextdev)
        {
            if (!dev->allocated)
                continue;
            if (guard->count == _countof( guard->locked ))
            {
                result = "unavailable";
                break;
            }
            if (try_obtain_lock( &dev->lock ) != 0)
            {
                result = "busy";
                break;
            }
            guard->locked[ guard->count++ ] = dev;
            if (dev->busy || dev->startpending || dev->halting || dev->resumesuspended ||
                (dev->scsw.flag2 & (SCSW2_Q | SCSW2_AC_START | SCSW2_AC_RESUM | SCSW2_AC_HALT | SCSW2_AC_CLEAR)) ||
                (dev->scsw.flag3 & (SCSW3_AC_SCHAC | SCSW3_AC_DEVAC)))
            {
                result = "busy";
                break;
            }
        }
        if (!dev)
            return NULL;
    }
    fmhost_storage_end( guard );
    return result;
}

static const char* fmhost_storage_snapshot( U64 address, size_t count, BYTE* bytes, U64* size )
{
    FMHOST_STORAGE_GUARD guard;
    const char* result = fmhost_storage_begin( &guard, address, count );
    *size = guard.size;
    if (result)
        return result;
    memcpy( bytes, sysblk.mainstor + (size_t) address, count );
    fmhost_storage_end( &guard );
    return "ok";
}

/* Keep allocation and lifetime stable without stopping CPUs or channel I/O.
 * Individual byte loads cannot be coalesced into a supposedly coherent read. */
static const char* fmhost_live_storage_sample( U64 address, size_t count, BYTE* bytes, U64* size )
{
    const char* result;
    size_t offset;

    if (try_obtain_lock( &sysblk.config ) != 0)
        return "busy";
    if (TRY_OBTAIN_INTLOCK( NULL ) != 0)
    {
        release_lock( &sysblk.config );
        return "busy";
    }
    *size = sysblk.mainsize;
    if (sysblk.shutbegin || sysblk.shutdown || !sysblk.mainstor || !*size)
        result = "unavailable";
    else if (count > *size || address > *size - count)
        result = "out-of-range";
    else
    {
        for (offset = 0; offset < count; ++offset)
            bytes[ offset ] = __atomic_load_n( sysblk.mainstor + (size_t) address + offset, __ATOMIC_RELAXED );
        result = "ok";
    }
    RELEASE_INTLOCK( NULL );
    release_lock( &sysblk.config );
    return result;
}

static bool fmhost_inspect_storage( const char* command )
{
    enum { token_width = 36, address_width = 16, count_width = 4,
           legacy_width = token_width + 1 + address_width + 1 + count_width };
    static const char digits[] = "0123456789ABCDEF";
    BYTE bytes[ FMHOST_STORAGE_LIMIT ];
    char encoded[ FMHOST_STORAGE_LIMIT * 2 + 1 ];
    const char* token;
    const char* address_field;
    const char* count_field;
    const char* result;
    U64 address;
    U64 count;
    U64 size = 0;
    size_t offset;
    bool live = false;
    bool measured = strncmp( command, FMHOST_MEASURED_STORAGE_PREFIX, sizeof( FMHOST_MEASURED_STORAGE_PREFIX ) - 1 ) == 0;
    const char* prefix = measured ? FMHOST_MEASURED_STORAGE_PREFIX : FMHOST_STORAGE_PREFIX;
    size_t width;

    if (strncmp( command, prefix, strlen( prefix ) ) != 0)
        return false;
    token = command + strlen( prefix );
    width = strlen( token );
    if (width < legacy_width || token[ token_width ] != ' ' ||
        token[ token_width + 1 + address_width ] != ' ')
        return true;
    if (measured)
    {
        if (!strcmp( token + legacy_width, " LIVE" ))
            live = true;
        else if (strcmp( token + legacy_width, " STOPPED" ))
            return true;
    }
    else if (width != legacy_width)
        return true;
    for (offset = 0; offset < token_width; ++offset)
    {
        if (offset == 8 || offset == 13 || offset == 18 || offset == 23)
        {
            if (token[ offset ] != '-')
                return true;
        }
        else if (!strchr( digits, token[ offset ] ))
            return true;
    }
    address_field = token + token_width + 1;
    count_field = address_field + address_width + 1;
    if (!fmhost_storage_parse_hex( address_field, address_width, &address ) ||
        !fmhost_storage_parse_hex( count_field, count_width, &count ) ||
        !count || count > FMHOST_STORAGE_LIMIT)
        return true;

    result = live ? fmhost_live_storage_sample( address, (size_t) count, bytes, &size )
                  : fmhost_storage_snapshot( address, (size_t) count, bytes, &size );
    if (strcmp( result, "ok" ) == 0)
    {
        for (offset = 0; offset < count; ++offset)
        {
            encoded[ 2 * offset ] = digits[ bytes[ offset ] >> 4 ];
            encoded[ 2 * offset + 1 ] = digits[ bytes[ offset ] & 15 ];
        }
        encoded[ count * 2 ] = 0;
        if (measured)
            fmhost_inspection_reply( "%s%s ok %016"PRIX64" %s\n", prefix, token, (uint64_t) size, encoded );
        else
            fmhost_inspection_reply( "%s%s ok %s\n", prefix, token, encoded );
    }
    else if (measured && size && strcmp( result, "out-of-range" ) == 0)
        fmhost_inspection_reply( "%s%s out-of-range %016"PRIX64"\n", prefix, token, (uint64_t) size );
    else
        fmhost_inspection_reply( "%s%s %s\n", prefix, token, result );
    return true;
}

#endif
