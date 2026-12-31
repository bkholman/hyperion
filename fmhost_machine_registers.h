/*
 * Copyright 2026 Dezota LLC.
 * This file is released under the Q Public License used by herclin.c.
 */
#ifndef FMHOST_MACHINE_REGISTERS_H
#define FMHOST_MACHINE_REGISTERS_H

#define FMHOST_MACHINE_REGISTERS_PREFIX "FMHOSTMREG1 "
#define FMHOST_MACHINE_REGISTERS_READY FMHOST_MACHINE_REGISTERS_PREFIX "READY\n"

static bool fmhost_inspect_machine_registers( const char* command )
{
    enum { token_width = 36 };
    static const char digits[] = "0123456789ABCDEF";
    const char* token;
    unsigned int i;
    U64 measurement;
    U64 address_limit;
    unsigned int key;
#if defined(_FEATURE_SIE)
    ZPBLK zones[FEATURE_SIE_MAXZONES];
    char encoded_zones[FEATURE_SIE_MAXZONES * 94 + 1];
    size_t offset = 0;
#endif

    if (strncmp( command, FMHOST_MACHINE_REGISTERS_PREFIX, sizeof( FMHOST_MACHINE_REGISTERS_PREFIX ) - 1 ))
        return false;
    token = command + sizeof( FMHOST_MACHINE_REGISTERS_PREFIX ) - 1;
    if (strlen( token ) != token_width)
        return true;
    for (i = 0; i < token_width; ++i)
        if (i == 8 || i == 13 || i == 18 || i == 23 ? token[i] != '-' : !strchr( digits, token[i] ))
            return true;

    if (TRY_OBTAIN_INTLOCK( NULL ))
    {
        fmhost_inspection_reply( FMHOST_MACHINE_REGISTERS_PREFIX "%s busy\n", token );
        return true;
    }
    if (sysblk.syncing || sysblk.shutbegin || sysblk.shutdown)
    {
        RELEASE_INTLOCK( NULL );
        fmhost_inspection_reply( FMHOST_MACHINE_REGISTERS_PREFIX "%s busy\n", token );
        return true;
    }

    // SAL, SCHM and SZP change these registers from guest instructions.
    // Copy at the normal Hercules CPU synchronization point, then format the
    // complete sample after releasing the interrupt lock.
    SYNCHRONIZE_CPUS( NULL );
    measurement = sysblk.mbo;
    key = sysblk.mbk;
    address_limit = sysblk.addrlimval;
#if defined(_FEATURE_SIE)
    memcpy( zones, sysblk.zpb, sizeof( zones ));
#endif
    RELEASE_INTLOCK( NULL );

#if defined(_FEATURE_SIE)
    encoded_zones[0] = 0;
    for (i = 0; i < FEATURE_SIE_MAXZONES; ++i)
    {
        const ZPBLK* zone = &zones[i];
        char expanded[34];
        if (zone->eso == (RADR) -1 || zone->esl == (RADR) -1)
            STRLCPY( expanded, "-:-" );
        else
            MSGBUF( expanded, "%016" PRIX64 ":%016" PRIX64,
                    (U64) zone->eso << SHIFT_MEGABYTE,
                    ((U64) zone->esl << SHIFT_MEGABYTE) | 0xFFFFF );
        offset += (size_t) snprintf( encoded_zones + offset, sizeof( encoded_zones ) - offset,
            " %02X:%016" PRIX64 ":%016" PRIX64 ":%s:%016" PRIX64 ":%02X", i,
            (U64) zone->mso << SHIFT_MEGABYTE, ((U64) zone->msl << SHIFT_MEGABYTE) | 0xFFFFF,
            expanded, (U64) zone->mbo, (unsigned int) zone->mbk );
    }
    fmhost_inspection_reply( FMHOST_MACHINE_REGISTERS_PREFIX "%s ok %016" PRIX64
        " %02X %016" PRIX64 " %02X%s\n",
        token, measurement, key, address_limit, FEATURE_SIE_MAXZONES, encoded_zones );
#else
    fmhost_inspection_reply( FMHOST_MACHINE_REGISTERS_PREFIX "%s ok %016" PRIX64
        " %02X %016" PRIX64 " 00\n", token, measurement, key, address_limit );
#endif
    return true;
}

#endif
