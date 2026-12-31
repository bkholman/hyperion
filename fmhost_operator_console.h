/* Copyright 2026 Dezota LLC. Released under the Q Public License of herclin.c.
 * Correlated operator requests through the native supervisor's private pipe. */
#ifndef FMHOST_OPERATOR_CONSOLE_H
#define FMHOST_OPERATOR_CONSOLE_H

#define FMHOST_OPERATOR_PREFIX "FMHOSTOP1 "
#define FMHOST_OPERATOR_COMMAND_LIMIT 960
#define FMHOST_OPERATOR_OUTPUT_LIMIT (24 * 1024)
#define FMHOST_OPERATOR_CHUNK 768

static const char fmhost_operator_hex[] = "0123456789ABCDEF";

static void fmhost_operator_reject( const char* id, const char* reason )
{
    fmhost_inspection_reply( FMHOST_OPERATOR_PREFIX "%s REJECT %s\n", id, reason );
}

static void fmhost_operator_finish( const char* id, int rc, size_t length, bool clipped )
{
    fmhost_inspection_reply( FMHOST_OPERATOR_PREFIX "%s END %d %zu %u\n",
        id, rc, length, clipped ? 1 : 0 );
}

static void fmhost_operator_capture( const char* id, char* command )
{
    char* response = NULL;
    char frame[ 2 * FMHOST_OPERATOR_CHUNK + 1 ];
    size_t length, offset, bytes, i;
    int rc;

    if (!*command || strlen( command ) > FMHOST_OPERATOR_COMMAND_LIMIT ||
        sysblk.shutdown || sysblk.shutbegin)
    {
        fmhost_operator_reject( id, "engineUnavailable" );
        return;
    }
    if (sysblk.cmdsep && strchr( command, sysblk.cmdsep ))
    {
        fmhost_operator_reject( id, "commandSeparator" );
        return;
    }
    rc = panel_command_capture( command, &response, false );
    length = response ? strnlen( response, FMHOST_OPERATOR_OUTPUT_LIMIT + 1 ) : 0;
    for (offset = 0; offset < MIN( length, FMHOST_OPERATOR_OUTPUT_LIMIT ); offset += bytes)
    {
        bytes = MIN( FMHOST_OPERATOR_CHUNK, MIN( length, FMHOST_OPERATOR_OUTPUT_LIMIT ) - offset );
        for (i = 0; i < bytes; ++i)
        {
            BYTE ch = (BYTE) response[ offset + i ];
            frame[ 2 * i ] = fmhost_operator_hex[ ch >> 4 ];
            frame[ 2 * i + 1 ] = fmhost_operator_hex[ ch & 0x0F ];
        }
        frame[ 2 * bytes ] = 0;
        fmhost_inspection_reply( FMHOST_OPERATOR_PREFIX "%s DATA %zu %s\n", id, offset, frame );
    }
    fmhost_operator_finish( id, rc, MIN( length, FMHOST_OPERATOR_OUTPUT_LIMIT ),
        length > FMHOST_OPERATOR_OUTPUT_LIMIT );
    free( response );
}

static bool fmhost_operator_loadparm( const char* encoded, char* decoded )
{
    size_t i, length = strlen( encoded );

    decoded[0] = 0;
    if (strcmp( encoded, "-" ) == 0)
        return true;
    if (!length || length > 16 || length & 1)
        return false;

    for (i = 0; i < length; i += 2)
    {
        const char* high = strchr( fmhost_operator_hex, encoded[i] );
        const char* low = strchr( fmhost_operator_hex, encoded[i + 1] );
        int ch;
        if (!high || !low)
            return false;
        ch = (int)((high - fmhost_operator_hex) << 4) | (int)(low - fmhost_operator_hex);
        if (ch < 32 || ch > 126)
            return false;
        decoded[ i / 2 ] = (char) ch;
    }
    decoded[ length / 2 ] = 0;
    return true;
}

/* The ordinary console handler owns client teardown and accepts new
   connections. Shut down the old streams so its normal cleanup runs. */
static void fmhost_operator_end_terminal_sessions( void )
{
    DEVBLK* device;

    obtain_lock( &sysblk.config );
    for (device = sysblk.firstdev; device; device = device->nextdev)
        if (device->devtype == 0x3270 && device->console)
        {
            OBTAIN_DEVLOCK( device );
            if (device->connected && device->tn)
                shutdown( device->tn->csock, SHUT_RDWR );
            RELEASE_DEVLOCK( device );
        }
    release_lock( &sysblk.config );
}

static void fmhost_operator_ipl( const char* id, const char* arguments, bool preflight )
{
    char cpu_field[5], device_field[5], encoded[17], value[9], extra;
    U64 cpu, device;
    DEVBLK* dev;
    const char* rejection = NULL;
    int result = -1;
    typedef int (*reset_load_ipl)( U16, int, void (*)(void) );
    reset_load_ipl load_with_session_reset = (reset_load_ipl) dlsym( RTLD_DEFAULT, "fmhost_load_operator_ipl" );
    const char* managed = getenv( "FMHOST_DIRECT_TSO" );
    bool managed_guest = managed && !strcmp( managed, "1" );

    if (sscanf( arguments, "%4s %4s %16s %c", cpu_field, device_field, encoded, &extra ) != 3 ||
        strlen( cpu_field ) != 4 || strlen( device_field ) != 4 ||
        !fmhost_storage_parse_hex( cpu_field, 4, &cpu ) || !fmhost_storage_parse_hex( device_field, 4, &device ) ||
        !fmhost_operator_loadparm( encoded, value ))
    {
        fmhost_operator_reject( id, "engineUnavailable" );
        return;
    }

    // Match the Hercules web IPL's channel subsystem and hardware lock.
    // Validate before load_ipl, which can reset the machine before checking its device.
    OBTAIN_INTLOCK( NULL );
    if (sysblk.shutdown || sysblk.shutbegin || sysblk.sfcmd || (managed_guest && !load_with_session_reset))
        rejection = "engineUnavailable";
    else if (cpu >= (U64) sysblk.maxcpu || cpu >= MAX_CPU_ENGS || !IS_CPU_ONLINE( cpu ) ||
             sysblk.ptyp[cpu] == SCCB_PTYP_ZAAP || sysblk.ptyp[cpu] == SCCB_PTYP_ZIIP)
        rejection = "cpuOffline";
    else if (!(dev = find_device_by_devnum( 0, (U16) device )) || !(dev->pmcw.flag5 & PMCW5_V))
        rejection = "deviceMissing";
    else if (!preflight)
    {
        fmhost_inspection_reply( FMHOST_OPERATOR_PREFIX "%s BEGIN\n", id );
        if (fmhost_exec.owns_break)
            fmhost_exec_clear();
        fmhost_exec.pause_pending = fmhost_exec.paused = false;
        set_loadparm( value );
        sysblk.haveiplparm = false; // This request supplies LOADPARM only.
        result = load_with_session_reset
            ? load_with_session_reset( (U16) device, (int) cpu, fmhost_operator_end_terminal_sessions )
            : load_ipl( 0, (U16) device, (int) cpu, 0 );
    }
    else
        result = 0;
    RELEASE_INTLOCK( NULL );

    if (rejection)
        fmhost_operator_reject( id, rejection );
    else
        fmhost_operator_finish( id, result, 0, false );
}

static bool fmhost_operator_console( char* command )
{
    const char* prefix = FMHOST_OPERATOR_PREFIX;
    char id[37];
    char* input;
    char action;

    if (strncmp( command, prefix, strlen( prefix )) != 0)
        return false;

    input = command + strlen( prefix );
    if (strlen( input ) < 40 || input[1] != ' ' || input[38] != ' ')
        return true;
    action = input[0];
    memcpy( id, input + 2, 36 );
    id[36] = 0;
    if (!fmhost_device_request_id( id ))
        return true;

    switch (action)
    {
        case 'C': fmhost_operator_capture( id, input + 39 ); break;
        case 'P': fmhost_operator_ipl( id, input + 39, true ); break;
        case 'I': fmhost_operator_ipl( id, input + 39, false ); break;
        default:  break;
    }
    return true;
}
#endif
