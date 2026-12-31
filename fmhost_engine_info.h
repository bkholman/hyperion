/* Copyright 2026 Dezota LLC. Released under the Q Public License of herclin.c.
 * Immutable, boot-scoped build information for the local supervisor. */
#ifndef FMHOST_ENGINE_INFO_H
#define FMHOST_ENGINE_INFO_H

#define FMHOST_ENGINE_INFO_PREFIX "FMHOSTENGINE1 "
#define FMHOST_ENGINE_INFO_MAX_TEXT 512
#define FMHOST_ENGINE_INFO_MAX_LINES 64

static bool fmhost_engine_info_hex( const char* value, char* encoded )
{
    static const char digits[] = "0123456789ABCDEF";
    size_t length = value ? strlen( value ) : 0;
    size_t i;
    if (!length || length > FMHOST_ENGINE_INFO_MAX_TEXT)
        return false;
    for (i = 0; i < length; ++i)
    {
        unsigned char byte = (unsigned char) value[ i ];
        encoded[ 2 * i     ] = digits[ byte >> 4 ];
        encoded[ 2 * i + 1 ] = digits[ byte & 15 ];
    }
    encoded[ 2 * length ] = 0;
    return true;
}

static void fmhost_engine_info_ready( void )
{
    char version[ 2 * FMHOST_ENGINE_INFO_MAX_TEXT + 1 ];
    char copyright[ 2 * FMHOST_ENGINE_INFO_MAX_TEXT + 1 ];
    char build[ 2 * FMHOST_ENGINE_INFO_MAX_TEXT + 1 ];
    char extra[ 2 * FMHOST_ENGINE_INFO_MAX_TEXT + 1 ];
    const char** info = NULL;
    const char* running_version = NULL;
    const char* built_on = NULL;
    const char* custom = NULL;
    const char** banner;
    unsigned int modes = 0;
    int count = get_buildinfo_strings( &info );
    int i;

#if defined( _370 )
    modes |= 1;
#endif
#if defined( _390 )
    modes |= 2;
#endif
#if defined( _900 )
    modes |= 4;
#endif

    /* Use the banner from the loaded core for the core's actual build date.
     * The adapter and core can have separate compilation times. */
    if (sysblk.vers_info)
        for (banner = sysblk.vers_info; *banner; ++banner)
        {
            const char* banner_version = strstr( *banner, "HHC01413I " FM_ENGINE_NAME " version " );
            const char* stamp = strstr( *banner, "HHC01415I Build date: " );
            const char* build_string = strstr( *banner, "HHC01417I " );
            if (banner_version)
                running_version = banner_version + sizeof( "HHC01413I " FM_ENGINE_NAME " version " ) - 1;
            if (stamp)
                built_on = stamp + sizeof( "HHC01415I Build date: " ) - 1;
            if (build_string)
                custom = build_string + sizeof( "HHC01417I " ) - 1;
        }

    if (count <= 0 || count + (custom != NULL) > FMHOST_ENGINE_INFO_MAX_LINES ||
        !fmhost_engine_info_hex( running_version, version ) ||
        !fmhost_engine_info_hex( HERCULES_COPYRIGHT, copyright ) ||
        !fmhost_engine_info_hex( built_on, build ))
        return;

    fmhost_inspection_reply( FMHOST_ENGINE_INFO_PREFIX "INFO %u %u %d %s %s %s\n",
        (unsigned) MAX_CPU_ENGS, modes, count + (custom != NULL), version, copyright, build );
    for (i = 0; i < count; ++i)
        if (fmhost_engine_info_hex( info[ i ], extra ))
            fmhost_inspection_reply( FMHOST_ENGINE_INFO_PREFIX "LINE %d %s\n", i, extra );
    if (custom && fmhost_engine_info_hex( custom, extra ))
        fmhost_inspection_reply( FMHOST_ENGINE_INFO_PREFIX "LINE %d %s\n", count, extra );
}

#endif
