/* Copyright 2026 Dezota LLC. Released under the Q Public License of herclin.c.
 * Typed CPU 00 controls for the local FrameMaestro Host frontend. */
#ifndef FMHOST_EXECUTION_H
#define FMHOST_EXECUTION_H

#include "fmhost_break_scope.h"

#define FMHOST_EXECUTION_PREFIX "FMHOSTEXEC1 "
#define FMHOST_CONTEXT_PREFIX "FMHOSTEXEC2 "

static U32 (*fmhost_exec_epoch)( void );
static bool (*fmhost_exec_scope)( U32 epoch, U32 scope );

static void fmhost_exec_context_ready( void )
{
#if defined( FMHOST_CORE_BREAK_CONTEXT )
    fmhost_exec_epoch = (U32 (*)(void)) dlsym( RTLD_DEFAULT, "fmhost_core_break_epoch" );
    fmhost_exec_scope = (bool (*)(U32, U32)) dlsym( RTLD_DEFAULT, "fmhost_core_set_break_scope" );
    if (fmhost_exec_epoch && fmhost_exec_scope)
        fmhost_inspection_reply( FMHOST_CONTEXT_PREFIX "READY\n" );
    else
    {
        fmhost_exec_epoch = NULL;
        fmhost_exec_scope = NULL;
    }
#endif
}

/* herclin serializes these controls. Engine CPU and breakpoint fields always
 * use the interrupt lock, matching Hercules's native start/stop/trace commands. */
static struct
{
    U64 saved_range[2];
    U16 saved_asid;
    U64 armed;
    U32 armed_scope;
    U32 epoch;
    bool owns_break;
    bool stepping;
    bool suppress_hit;
    bool pause_pending;
    bool paused;
    U32 stopped_at_count;
    U64 stopped_at_address;
}
fmhost_exec;

static REGS* fmhost_exec_cpu( void )
{
    REGS* regs = sysblk.regs[ 0 ];
    if (!regs || sysblk.shutdown || sysblk.shutbegin || sysblk.maxcpu != 1 ||
        sysblk.config_mask != 1 || sysblk.arch_mode != ARCH_370_IDX ||
        regs->arch_mode != ARCH_370_IDX || regs->loadstate)
        return NULL;
    return regs;
}

static U64 fmhost_exec_address( REGS* regs )
{
    /* The pinned processor uses the fetch address while awaiting a breakpoint.
     * Ordinary manual stop invalidates the AIA, leaving the address in the PSW. */
    if (!regs->psw.zeroilc && VALID_AIE( regs ))
        return PSW_IA24( regs, 0 );
    return regs->psw.IA & AMASK24;
}

static void fmhost_exec_remember_stop( REGS* regs )
{
    fmhost_exec.pause_pending = false;
    fmhost_exec.paused = true;
    fmhost_exec.stopped_at_count = regs->instcount;
    fmhost_exec.stopped_at_address = fmhost_exec_address( regs );
}

static bool fmhost_exec_hit( REGS* regs )
{
    return regs && regs->cpustate == CPUSTATE_STOPPED && regs->stepwait &&
        fmhost_exec.owns_break && fmhost_exec.armed && !fmhost_exec.stepping && !fmhost_exec.suppress_hit &&
        fmhost_exec_address( regs ) == fmhost_exec.armed &&
        (!fmhost_exec.armed_scope || FMHOST_370_BREAK_SCOPE( regs ) == fmhost_exec.armed_scope);
}

static void fmhost_exec_abandon_break( void )
{
    fmhost_exec.armed = 0;
    fmhost_exec.armed_scope = FMHOST_BREAK_ANY;
    fmhost_exec.owns_break = false;
    fmhost_exec.stepping = false;
    fmhost_exec.suppress_hit = false;
}

static void fmhost_exec_companion_state( REGS* regs )
{
    U64 expected = fmhost_exec.stepping ? 0 : fmhost_exec.armed;
    /* If an expert changes the shared native breakpoint, stop claiming it. */
    if (fmhost_exec.owns_break && (!sysblk.instbreak || sysblk.breakasid ||
        (fmhost_exec_epoch && fmhost_exec.epoch != fmhost_exec_epoch()) ||
        sysblk.breakaddr[0] != expected || sysblk.breakaddr[1] != expected))
    {
        if (fmhost_exec_scope)
            fmhost_exec_scope( fmhost_exec.epoch, FMHOST_BREAK_ANY );
        fmhost_exec_abandon_break();
    }
    if (!regs || regs->cpustate != CPUSTATE_STOPPED)
        fmhost_exec.suppress_hit = false;
    if (regs && regs->cpustate == CPUSTATE_STOPPED && fmhost_exec.pause_pending)
        fmhost_exec_remember_stop( regs );
    if (fmhost_exec.paused && (!regs || regs->cpustate != CPUSTATE_STOPPED ||
        fmhost_exec.stopped_at_count != regs->instcount ||
        fmhost_exec.stopped_at_address != fmhost_exec_address( regs )))
        fmhost_exec.paused = false;
}

static bool fmhost_exec_break( U64 address, U32 scope )
{
    if (!fmhost_exec.owns_break)
    {
        fmhost_exec.saved_range[0] = sysblk.breakaddr[0];
        fmhost_exec.saved_range[1] = sysblk.breakaddr[1];
        fmhost_exec.saved_asid = sysblk.breakasid;
        if (fmhost_exec_epoch)
            fmhost_exec.epoch = fmhost_exec_epoch();
    }
    if (fmhost_exec_scope && !fmhost_exec_scope( fmhost_exec.epoch, scope ))
    {
        fmhost_exec_abandon_break();
        return false;
    }
    fmhost_exec.owns_break = true;
    sysblk.breakaddr[0] = sysblk.breakaddr[1] = address;
    sysblk.breakasid = 0;
    sysblk.instbreak = 1;
    SET_IC_TRACE;
    return true;
}

static bool fmhost_exec_clear( void )
{
    if (!fmhost_exec.owns_break)
        return true;
    if (fmhost_exec_scope && !fmhost_exec_scope( fmhost_exec.epoch, FMHOST_BREAK_ANY ))
    {
        fmhost_exec_abandon_break();
        return false;
    }
    sysblk.instbreak = 0;
    sysblk.breakaddr[0] = fmhost_exec.saved_range[0];
    sysblk.breakaddr[1] = fmhost_exec.saved_range[1];
    sysblk.breakasid = fmhost_exec.saved_asid;
    fmhost_exec_abandon_break();
    SET_IC_TRACE;
    return true;
}

static void fmhost_exec_start( REGS* regs )
{
    fmhost_exec.paused = false;
    fmhost_exec.pause_pending = false;
    fmhost_exec.suppress_hit = false;
    regs->opinterv = 0;
    regs->cpustate = CPUSTATE_STARTED;
    ON_IC_INTERRUPT( regs );
    WAKEUP_CPU( regs );
}

static void fmhost_exec_stop( REGS* regs )
{
    fmhost_exec.pause_pending = true;
    regs->opinterv = 1;
    regs->cpustate = CPUSTATE_STOPPING;
    ON_IC_INTERRUPT( regs );
    WAKEUP_CPU( regs );
}

/* Called with the interrupt lock. Return with it held only on success.
 * Two phases let a normal manual stop enter Hercules's trace wait without
 * executing first, then release exactly the instruction waiting there. */
static REGS* fmhost_exec_wait_for_stop( bool require_trace_wait )
{
    int attempt;
    RELEASE_INTLOCK( NULL );
    for (attempt = 0; attempt < 400; ++attempt)
    {
        REGS* regs;
        usleep( 2000 );
        if (TRY_OBTAIN_INTLOCK( NULL ))
            continue;
        regs = fmhost_exec_cpu();
        if (regs && regs->cpustate == CPUSTATE_STOPPED &&
            (!require_trace_wait || regs->stepwait))
            return regs;
        RELEASE_INTLOCK( NULL );
    }
    return NULL;
}

static void fmhost_exec_finish_step( REGS* regs )
{
    if (!fmhost_exec.stepping || !regs || regs->cpustate != CPUSTATE_STOPPED)
        return;
    fmhost_exec.stepping = false;
    if (fmhost_exec.armed)
    {
        if (!fmhost_exec_break( fmhost_exec.armed, fmhost_exec.armed_scope ))
            return;
        /* Stopping after an explicit step is not a hit at a newly restored
         * address, even if the stopped instruction happens to match it. */
        fmhost_exec.suppress_hit = true;
    }
    else if (!fmhost_exec_clear())
        return;
    fmhost_exec_remember_stop( regs );
}

static const char* fmhost_exec_state( REGS* regs )
{
    if (!regs || regs->checkstop)
        return "unavailable";
    if (fmhost_exec_hit( regs ))
        return "breakpoint";
    switch (regs->cpustate)
    {
        case CPUSTATE_STARTED:  return "running";
        case CPUSTATE_STOPPING: return "stopping";
        case CPUSTATE_STOPPED:  return "stopped";
        default:                return "unavailable";
    }
}

static bool fmhost_exec_parse_arm( const char* field, U64* address )
{
    U64 value = 0;
    const char* digits = "0123456789ABCDEF";
    int i;
    for (i = 0; i < 16; ++i)
    {
        const char* digit = strchr( digits, field[i] );
        if (!digit)
            return false;
        value = (value << 4) | (U64)(digit - digits);
    }
    /* Hercules reserves range 0..0 to mean every instruction. */
    if (!value || (value & 1) || value > 0xFFFFFE)
        return false;
    *address = value;
    return true;
}

static bool fmhost_exec_parse_scope( const char* field, U32* scope )
{
    if (!strcmp( field, "ANY" ))
        *scope = FMHOST_BREAK_ANY;
    else if (!strcmp( field, "REAL" ))
        *scope = FMHOST_BREAK_REAL;
    else
    {
        U32 origin = 0;
        const char* digits = "0123456789ABCDEF";
        int i;
        if (strlen( field ) != 9 || strncmp( field, "DAT", 3 ))
            return false;
        for (i = 3; i < 9; ++i)
        {
            const char* digit = strchr( digits, field[i] );
            if (!digit)
                return false;
            origin = (origin << 4) | (U32) (digit - digits);
        }
        if (origin & ~STD_370_STO)
            return false;
        *scope = FMHOST_BREAK_DAT | origin;
    }
    return true;
}

static void fmhost_exec_write_scope( char field[10], U32 scope )
{
    if (scope == FMHOST_BREAK_ANY)
        memcpy( field, "ANY", sizeof( "ANY" ) );
    else if (scope == FMHOST_BREAK_REAL)
        memcpy( field, "REAL", sizeof( "REAL" ) );
    else
        snprintf( field, 10, "DAT%06" PRIX32, scope & STD_370_STO );
}

static bool fmhost_execute_debugger( const char* command )
{
    enum { token_width = 36 };
    const char* token;
    const char* field;
    const char* separator;
    const char* outcome = "ok";
    const char* state = "unavailable";
    char action[8];
    char armed[17] = "-";
    char armed_scope[10] = "-";
    char current_scope[10] = "-";
    U64 address = 0;
    U32 scope = FMHOST_BREAK_ANY;
    size_t length, i;
    REGS* regs;
    bool is_state, prepare, with_context;

    with_context = !strncmp( command, FMHOST_CONTEXT_PREFIX, sizeof( FMHOST_CONTEXT_PREFIX ) - 1 );
    if (with_context)
        token = command + sizeof( FMHOST_CONTEXT_PREFIX ) - 1;
    else if (!strncmp( command, FMHOST_EXECUTION_PREFIX, sizeof( FMHOST_EXECUTION_PREFIX ) - 1 ))
        token = command + sizeof( FMHOST_EXECUTION_PREFIX ) - 1;
    else
        return false;
    if (strlen( token ) <= token_width || token[ token_width ] != ' ')
        return true;
    for (i = 0; i < token_width; ++i)
    {
        if (i == 8 || i == 13 || i == 18 || i == 23)
        {
            if (token[ i ] != '-')
                return true;
        }
        else if (!strchr( "0123456789ABCDEF", token[ i ] ))
            return true;
    }

    field = token + token_width + 1;
    separator = strchr( field, ' ' );
    length = separator ? (size_t)(separator - field) : strlen( field );
    if (!length || length >= sizeof( action ))
        return true;
    memcpy( action, field, length );
    action[ length ] = 0;
    is_state = strcmp( action, "STATE" ) == 0;
    prepare = strcmp( action, "PREPARE" ) == 0;
    if (strcmp( action, "ARM" ) == 0)
    {
        const char* operand = separator ? separator + 1 : "";
        length = strlen( operand );
        if ((!with_context && length != 16) ||
            (with_context && (length <= 17 || operand[16] != ' ' ||
                !fmhost_exec_parse_scope( operand + 17, &scope ))) ||
            !fmhost_exec_parse_arm( operand, &address ))
        {
            outcome = "invalid";
            goto reply;
        }
    }
    else if (separator || (!is_state && !prepare && strcmp( action, "PAUSE" ) &&
        strcmp( action, "RESUME" ) && strcmp( action, "STEP" ) && strcmp( action, "CLEAR" )))
        return true;

    if (with_context && !fmhost_exec_scope)
    {
        outcome = "unsupported";
        goto reply;
    }
    if (TRY_OBTAIN_INTLOCK( NULL ))
    {
        outcome = "busy";
        goto reply;
    }
    regs = fmhost_exec_cpu();
    fmhost_exec_companion_state( regs );
    fmhost_exec_finish_step( regs );

    if (prepare)
    {
        bool resume = regs && !regs->checkstop && (!sysblk.instbreak || fmhost_exec.owns_break) &&
            (fmhost_exec.paused || fmhost_exec_hit( regs ));
        if (fmhost_exec.pause_pending || fmhost_exec.stepping)
            outcome = "busy";
        else if (!fmhost_exec_clear())
            outcome = "busy";
        else if (resume)
            fmhost_exec_start( regs );
    }
    else if (!regs || regs->checkstop)
        outcome = "unsupported";
    else if (is_state)
    {
        /* Report the stable state below. */
    }
    else if (fmhost_exec.stepping || fmhost_exec.pause_pending ||
        (sysblk.instbreak && !fmhost_exec.owns_break))
        outcome = "busy";
    else if (address)
    {
        bool hit = fmhost_exec_hit( regs );
        if (hit)
            fmhost_exec_remember_stop( regs );
        /* A trace wait can exist from a prior step or a different breakpoint.
         * Arming at the already parked PC must not claim a fresh hit. */
        bool suppress = regs->cpustate == CPUSTATE_STOPPED && regs->stepwait &&
            (!hit || fmhost_exec.armed != address || fmhost_exec.armed_scope != scope);
        if (fmhost_exec_break( address, scope ))
        {
            fmhost_exec.suppress_hit = suppress;
            fmhost_exec.armed = address;
            fmhost_exec.armed_scope = scope;
        }
        else
            outcome = "busy";
    }
    else if (strcmp( action, "CLEAR" ) == 0)
    {
        if (fmhost_exec_hit( regs ))
            fmhost_exec_remember_stop( regs );
        if (!fmhost_exec_clear())
            outcome = "busy";
    }
    else if (strcmp( action, "PAUSE" ) == 0)
    {
        if (regs->cpustate == CPUSTATE_STARTED)
        {
            fmhost_exec_stop( regs );
            regs = fmhost_exec_wait_for_stop( false );
            if (!regs)
                goto timeout;
            fmhost_exec_remember_stop( regs );
        }
        else if (regs->cpustate != CPUSTATE_STOPPED)
            outcome = "busy";
    }
    else if (strcmp( action, "RESUME" ) == 0)
    {
        if (regs->cpustate == CPUSTATE_STOPPED)
            fmhost_exec_start( regs );
        else if (regs->cpustate != CPUSTATE_STARTED)
            outcome = "busy";
    }
    else if (regs->cpustate != CPUSTATE_STOPPED || WAITSTATE( &regs->psw ))
        outcome = "busy";
    else if (!fmhost_exec_break( 0, FMHOST_BREAK_ANY ))
        outcome = "busy";
    else /* STEP */
    {
        fmhost_exec.stepping = true;
        /* PROCESS_TRACE discards a parked fetch with an invalid AIE.
         * Reach the fresh trace wait before releasing one instruction. */
        if (!regs->stepwait || !VALID_AIE( regs ))
        {
            fmhost_exec_start( regs );
            regs = fmhost_exec_wait_for_stop( true );
            if (!regs)
                goto timeout;
            fmhost_exec_companion_state( regs );
        }
        if (!fmhost_exec.stepping || regs->opinterv)
            outcome = "busy";
        else
        {
            fmhost_exec_start( regs );
            regs = fmhost_exec_wait_for_stop( false );
            if (!regs)
                goto timeout;
        }
        fmhost_exec_finish_step( regs );
    }

    state = fmhost_exec_state( regs );
    if (fmhost_exec.armed)
    {
        snprintf( armed, sizeof( armed ), "%016" PRIX64, fmhost_exec.armed );
        fmhost_exec_write_scope( armed_scope, fmhost_exec.armed_scope );
    }
    /* Running registers are owned by the CPU, not stabilized by this lock. */
    if (regs && !regs->checkstop && regs->cpustate == CPUSTATE_STOPPED)
        fmhost_exec_write_scope( current_scope, FMHOST_370_BREAK_SCOPE( regs ) );
    RELEASE_INTLOCK( NULL );
    goto reply;

timeout:
    /* Leave an in-flight stop or temporary all-address break intact. Clearing
     * it here could let a CPU that missed the deadline run away. A later state
     * read finalizes it once the native processor actually reaches its wait. */
    outcome = "timed-out";

reply:
    if (with_context)
        fmhost_inspection_reply( FMHOST_CONTEXT_PREFIX "%.*s %s %s %s %s %s %s\n",
            token_width, token, action, outcome, state, armed, armed_scope, current_scope );
    else
        fmhost_inspection_reply( FMHOST_EXECUTION_PREFIX "%.*s %s %s %s %s\n",
            token_width, token, action, outcome, state, armed );
    return true;
}

#endif
