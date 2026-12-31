/*
 * Copyright 2026 Dezota LLC.
 * This file is released under the Q Public License used by herclin.c.
 */
#ifndef FMHOST_POWER_OFF_H
#define FMHOST_POWER_OFF_H

#define FMHOST_POWER_OFF_PREFIX "FMHOSTPOWER1 "
#define FMHOST_POWER_OFF_READY FMHOST_POWER_OFF_PREFIX "READY\n"

static bool fmhost_power_off( const char* command )
{
    enum { token_width = 36 };
    static const char digits[] = "0123456789ABCDEF";
    const char* token;
    unsigned int i;

    if (strncmp( command, FMHOST_POWER_OFF_PREFIX, sizeof( FMHOST_POWER_OFF_PREFIX ) - 1 ))
        return false;
    token = command + sizeof( FMHOST_POWER_OFF_PREFIX ) - 1;
    if (strlen( token ) != token_width)
        return true;
    for (i = 0; i < token_width; ++i)
        if (i == 8 || i == 13 || i == 18 || i == 23 ? token[i] != '-' : !strchr( digits, token[i] ))
            return true;

    /* Same emulator shutdown path as a panel quit, without its force option.
     * Bypass the configurable panel command separator for this fixed request.
     * The Host runtime attests exit only after observing child termination. */
    if (!sysblk.shutbegin && !sysblk.shutdown)
        quit_cmd( 0, NULL, NULL );
    return true;
}

#endif
