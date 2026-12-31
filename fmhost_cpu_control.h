/* Copyright 2026 Dezota LLC. Released under the Q Public License of herclin.c.
 * Native Host processor inventory and reviewed mutations. */
#ifndef FMHOST_CPU_CONTROL_H
#define FMHOST_CPU_CONTROL_H

#define FMHOST_CPU_CONTROL_PREFIX "FMHOSTCPU1 "

static const char* fmhost_cpu_architecture( int architecture )
{
    switch (architecture)
    {
    case ARCH_370_IDX: return "s370";
    case ARCH_390_IDX: return "esa390";
    case ARCH_900_IDX: return "zarchitecture";
    default:           return NULL;
    }
}

static bool fmhost_cpu_token( const char* value )
{
    size_t i;
    if (!value || strlen( value ) != 36)
        return false;
    for (i = 0; i < 36; ++i)
    {
        if (i == 8 || i == 13 || i == 18 || i == 23)
        {
            if (value[ i ] != '-')
                return false;
        }
        else if (!strchr( "0123456789ABCDEF", value[ i ] ))
            return false;
    }
    return true;
}

static bool fmhost_cpu_hex( const char* value, size_t width, U64* result )
{
    size_t i;
    U64 number = 0;
    if (!value || strlen( value ) != width)
        return false;
    for (i = 0; i < width; ++i)
    {
        char ch = value[ i ];
        if (ch >= '0' && ch <= '9')
            number = (number << 4) | (ch - '0');
        else if (ch >= 'A' && ch <= 'F')
            number = (number << 4) | (ch - 'A' + 10);
        else
            return false;
    }
    *result = number;
    return true;
}

static void fmhost_cpu_inventory( const char* token )
{
    unsigned int cpu, slots;
    char rows[ MAX_CPU_ENGS * 33 + 1 ] = "";
    size_t used = 0;

    OBTAIN_INTLOCK( NULL );
    slots = sysblk.maxcpu;
    for (cpu = 0; cpu < slots && cpu < MAX_CPU_ENGS; ++cpu)
    {
        const REGS* regs = sysblk.regs[ cpu ];
        const char* architecture = fmhost_cpu_architecture( regs ? regs->arch_mode : sysblk.arch_mode );
        const char* state = "offline";
        int percent = 0;
        if (regs)
        {
            state = regs->cpustate == CPUSTATE_STOPPED ? "stopped" :
                    regs->cpustate == CPUSTATE_STOPPING ? "stopping" : "running";
            percent = regs->cpupct;
        }
        if (!architecture || percent < 0 || percent > 100)
            break;
        {
            int written = snprintf( rows + used, sizeof( rows ) - used, " %02X:%s:%s:%d",
                cpu, architecture, state, percent );
            if (written < 0 || (size_t) written >= sizeof( rows ) - used)
                break;
            used += (size_t) written;
        }
    }
    RELEASE_INTLOCK( NULL );

    if (cpu == slots)
        fmhost_inspection_reply( FMHOST_CPU_CONTROL_PREFIX "%s inventory%s\n", token, rows );
    else
        fmhost_inspection_reply( FMHOST_CPU_CONTROL_PREFIX "%s inventory unavailable\n", token );
}

static const char* fmhost_cpu_configure( unsigned int cpu, const char* expected, const char* requested )
{
    const bool online = strcmp( requested, "online" ) == 0;
    const bool expected_online = strcmp( expected, "online" ) == 0;
    const char* result = "unavailable";
    if ((!online && strcmp( requested, "offline" )) ||
        (!expected_online && strcmp( expected, "offline" )) || online == expected_online)
        return "invalid";

    OBTAIN_INTLOCK( NULL );
    if (cpu < MAX_CPU_ENGS && cpu < (unsigned int) sysblk.maxcpu && !sysblk.shutdown && !sysblk.shutbegin)
    {
        if (!!IS_CPU_ONLINE( cpu ) != expected_online)
            result = "changed";
        else
        {
            int status = online ? configure_cpu( cpu ) : deconfigure_cpu( cpu );
            result = status == 0 && !!IS_CPU_ONLINE( cpu ) == online ? "applied" : "failed";
        }
    }
    RELEASE_INTLOCK( NULL );
    return result;
}

static void fmhost_cpu_register_refresh( REGS* regs, int architecture )
{
    /* Control and access banks feed cached translation, address-space and
     * interrupt state. Refresh the stopped CPU's derived state before resume. */
    switch (architecture)
    {
#if defined( _370 )
    case ARCH_370_IDX:
        s370_purge_tlb( regs );
        s370_set_aea_common( regs );
        s370_set_aea_mode( regs );
        s370_set_ic_mask( regs );
        break;
#endif
#if defined( _390 )
    case ARCH_390_IDX:
        s390_purge_tlb( regs );
        s390_purge_alb( regs );
        s390_set_aea_common( regs );
        s390_set_aea_mode( regs );
        s390_set_ic_mask( regs );
        break;
#endif
#if defined( _900 )
    case ARCH_900_IDX:
        z900_purge_tlb( regs );
        z900_purge_alb( regs );
        z900_set_aea_common( regs );
        z900_set_aea_mode( regs );
        z900_set_ic_mask( regs );
        break;
#endif
    default:
        break;
    }
}

static const char* fmhost_cpu_alter( unsigned int cpu, const char* architecture,
    const char* bank, const char* index_field, const char* expected_field, const char* requested_field )
{
    U64 index, expected, requested, current;
    const bool general = strcmp( bank, "general" ) == 0;
    const bool control = strcmp( bank, "control" ) == 0;
    const bool access = strcmp( bank, "access" ) == 0;
    const bool wide = strcmp( architecture, "zarchitecture" ) == 0 && !access;
    const size_t width = wide ? 16 : 8;
    const char* result = "unavailable";
    if ((!general && !control && !access) || !fmhost_cpu_hex( index_field, 1, &index ) ||
        !fmhost_cpu_hex( expected_field, width, &expected ) ||
        !fmhost_cpu_hex( requested_field, width, &requested ) || expected == requested)
        return "invalid";

    OBTAIN_INTLOCK( NULL );
    if (cpu < MAX_CPU_ENGS && cpu < (unsigned int) sysblk.maxcpu && !sysblk.shutdown && !sysblk.shutbegin &&
        IS_CPU_ONLINE( cpu ))
    {
        REGS* regs = sysblk.regs[ cpu ];
        const int arch = regs->arch_mode;
        const char* actual = fmhost_cpu_architecture( arch );
        if (!actual || strcmp( actual, architecture ) || (access && arch == ARCH_370_IDX))
            result = "changed";
        else if (regs->cpustate != CPUSTATE_STOPPED || regs->loadstate)
            result = "running";
        else
        {
            if (general)
                current = wide ? regs->GR_G( index ) : regs->GR_L( index );
            else if (control)
                current = wide ? regs->CR_G( index ) : regs->CR_L( index );
            else
                current = regs->AR( index );
            if (current != expected)
                result = "changed";
            else
            {
                if (general)
                {
                    if (wide)
                        regs->GR_G( index ) = requested;
                    else
                        regs->GR_L( index ) = (U32) requested;
                }
                else
                {
                    if (control)
                    {
                        if (wide)
                            regs->CR_G( index ) = requested;
                        else
                            regs->CR_L( index ) = (U32) requested;
                    }
                    else
                        regs->AR( index ) = (U32) requested;
                    fmhost_cpu_register_refresh( regs, arch );
                }
                result = "applied";
            }
        }
    }
    RELEASE_INTLOCK( NULL );
    return result;
}

static bool fmhost_cpu_control( const char* command )
{
    char line[ 160 ], *fields[ 8 ], *field, *save;
    size_t count = 0;
    U64 cpu;
    const char* result = "invalid";

    if (strncmp( command, FMHOST_CPU_CONTROL_PREFIX, sizeof( FMHOST_CPU_CONTROL_PREFIX ) - 1 ) != 0)
        return false;
    command += sizeof( FMHOST_CPU_CONTROL_PREFIX ) - 1;
    if (strlen( command ) >= sizeof( line ))
        return true;
    STRLCPY( line, command );
    for (field = strtok_r( line, " ", &save ); field; field = strtok_r( NULL, " ", &save ))
    {
        if (count == _countof( fields ))
            return true;
        fields[ count++ ] = field;
    }
    if (count < 2 || !fmhost_cpu_token( fields[ 0 ] ))
        return true;
    if (count == 2 && strcmp( fields[ 1 ], "inventory" ) == 0)
    {
        fmhost_cpu_inventory( fields[ 0 ] );
        return true;
    }
    if (count < 3 || !fmhost_cpu_hex( fields[ 2 ], 2, &cpu ))
        return true;
    if (count == 5 && strcmp( fields[ 1 ], "configure" ) == 0)
        result = fmhost_cpu_configure( (unsigned int) cpu, fields[ 3 ], fields[ 4 ] );
    else if (count == 8 && strcmp( fields[ 1 ], "alter" ) == 0)
        result = fmhost_cpu_alter( (unsigned int) cpu, fields[ 3 ], fields[ 4 ],
            fields[ 5 ], fields[ 6 ], fields[ 7 ] );
    else
        return true;
    fmhost_inspection_reply( FMHOST_CPU_CONTROL_PREFIX "%s %s %02X %s\n",
        fields[ 0 ], fields[ 1 ], (unsigned int) cpu, result );
    return true;
}
#endif
