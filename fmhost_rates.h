/* Copyright 2026 Dezota LLC. Released under the Q Public License of herclin.c.
 * Observational CPU and I/O rates for the local FrameMaestro Host supervisor. */
#ifndef FMHOST_RATES_H
#define FMHOST_RATES_H

#define FMHOST_RATES_PREFIX "FMHOSTRATE1 "
#define FMHOST_RATES_ENGINE "ENGINE1"

typedef struct
{
    U64 instructions, io;
    unsigned busy_percent, online_cpus, running_cpus;
    const char* architecture;
    U32 engine_instructions, engine_io, interval;
    U32 current_instructions, current_io, previous_instructions, previous_io;
    U64 current_start, previous_start, observed;
}
FMHOST_RATE_SAMPLE;

static const char* fmhost_rates_snapshot( FMHOST_RATE_SAMPLE* result )
{
    unsigned busy_total = 0;
    const char* state = NULL;
    int cpu;

    if (TRY_OBTAIN_INTLOCK( NULL ))
        return "busy";
    if (sysblk.shutbegin || sysblk.shutdown || sysblk.hicpu > MAX_CPU_ENGS)
    {
        RELEASE_INTLOCK( NULL );
        return "unavailable";
    }

    for (cpu = 0; cpu < sysblk.hicpu; ++cpu)
    {
        REGS* regs = sysblk.regs[ cpu ];

        if (!regs)
            continue;
        ++result->online_cpus;
        if (regs->cpustate == CPUSTATE_STOPPED)
            continue;
        if (regs->cpustate != CPUSTATE_STARTED || try_obtain_lock( &sysblk.cpulock[ cpu ] ))
        {
            state = "busy";
            break;
        }
        /* timer_thread publishes these three measurements under cpulock.
         * The interrupt lock protects the current CPU and its online state.
         * Read only those counters belonging to the started CPU threads. */
        result->instructions += regs->mipsrate;
        result->io += regs->siosrate;
        busy_total += max( 0, min( 100, regs->cpupct ));
        ++result->running_cpus;
        release_lock( &sysblk.cpulock[ cpu ] );
    }
    /* timer_thread also publishes the machine-wide counters and the
     * corresponding interval peaks under the interrupt lock. */
    if (!state)
    {
        const time_t now = time( NULL );
        result->architecture = sysblk.arch_mode == ARCH_370_IDX ? "s370" :
                               sysblk.arch_mode == ARCH_390_IDX ? "esa390" :
                               sysblk.arch_mode == ARCH_900_IDX ? "zarchitecture" : NULL;
        result->engine_instructions = sysblk.mipsrate;
        result->engine_io = sysblk.siosrate;
        result->interval = maxrates_rpt_intvl;
        if (curr_int_start_time > 0 && now >= curr_int_start_time)
        {
            result->current_start = curr_int_start_time;
            result->observed = now;
            result->current_instructions = curr_high_mips_rate;
            result->current_io = curr_high_sios_rate;
            if (prev_int_start_time > 0 && prev_int_start_time < curr_int_start_time)
            {
                result->previous_start = prev_int_start_time;
                result->previous_instructions = prev_high_mips_rate;
                result->previous_io = prev_high_sios_rate;
            }
        }
    }
    RELEASE_INTLOCK( NULL );

    if (result->online_cpus)
        result->busy_percent = (busy_total + result->online_cpus / 2) / result->online_cpus;
    return state;
}

static bool fmhost_inspect_rates( const char* command )
{
    const char* arguments;
    const char* failure;
    char token[37];
    bool wants_engine;
    FMHOST_RATE_SAMPLE sample = {0};

    if (strncmp( command, FMHOST_RATES_PREFIX, sizeof( FMHOST_RATES_PREFIX ) - 1 ))
        return false;
    arguments = command + sizeof( FMHOST_RATES_PREFIX ) - 1;
    if (strlen( arguments ) < sizeof( token ) - 1)
        return true;
    memcpy( token, arguments, sizeof( token ) - 1 );
    token[sizeof( token ) - 1] = 0;
    arguments += sizeof( token ) - 1;
    wants_engine = !strcmp( arguments, " " FMHOST_RATES_ENGINE );
    if ((!wants_engine && *arguments) || !fmhost_device_request_id( token ))
        return true;

    failure = fmhost_rates_snapshot( &sample );
    if (!failure && (wants_engine ? !sample.architecture || !sample.interval : !sample.online_cpus))
        failure = "unavailable";
    if (failure)
        fmhost_inspection_reply( FMHOST_RATES_PREFIX "%s %s\n", token, failure );
    else if (wants_engine)
        fmhost_inspection_reply( FMHOST_RATES_PREFIX "%s %s %016" PRIX64 " %016" PRIX64 " %02X %04X %04X "
            FMHOST_RATES_ENGINE " %s %08" PRIX32 " %08" PRIX32 " %08" PRIX32 " %016" PRIX64 " %016" PRIX64
            " %08" PRIX32 " %08" PRIX32 " %016" PRIX64 " %08" PRIX32 " %08" PRIX32 "\n",
            token, sample.running_cpus ? "running" : "stopped", sample.instructions, sample.io,
            sample.busy_percent, sample.online_cpus, sample.running_cpus,
            sample.architecture, sample.engine_instructions, sample.engine_io, sample.interval,
            sample.current_start, sample.observed, sample.current_instructions, sample.current_io,
            sample.previous_start, sample.previous_instructions, sample.previous_io );
    else
        fmhost_inspection_reply( FMHOST_RATES_PREFIX "%s %s %016" PRIX64 " %016" PRIX64 " %02X %04X %04X\n",
            token, sample.running_cpus ? "running" : "stopped", sample.instructions, sample.io,
            sample.busy_percent, sample.online_cpus, sample.running_cpus );
    return true;
}

#endif
