/* HERCLIN.C    (C) Copyright Roger Bowler, 2005-2012                */
/*              (C) and others 2013-2021                             */
/*              Hercules Interface Control Program                   */
/*                                                                   */
/*   Released under "The Q Public License Version 1"                 */
/*   (http://www.hercules-390.org/herclic.html) as modifications to  */
/*   Hercules.                                                       */

/************************************************/
/* (C) Copyright 2005-2009 Roger Bowler & Others*/
/* Initial author : Ivan Warren                 */
/*                                              */
/* HERCLIN.C                                    */
/*                                              */
/* THIS IS SAMPLE CODE DEMONSTRATING            */
/* THE USE OF THE INITIAL HARDWARE PANEL        */
/* INTERFACE FEATURE.                           */
/************************************************/

#include "hstdinc.h"
#include "hercules.h"
#include "opcode.h"

/**********************************************/
/* The following function is the LOG callback */
/* function. It gets called by the engine     */
/* whenever a log message needs to be         */
/* displayed. This function therefore         */
/* might be invoked from a separate thread    */
/**********************************************/

bool hercules_has_exited = false;

#if !defined( _MSVC_ )
static FILE* callback_output;
#else
#define callback_output stdout
#endif
static bool callback_line_open;
static bool fmhost_timestamped_console;

#if defined( _MSVC_ )
#define FMHOST_LOCK_OUTPUT() _lock_file( callback_output )
#define FMHOST_UNLOCK_OUTPUT() _unlock_file( callback_output )
#else
#define FMHOST_LOCK_OUTPUT() flockfile( callback_output )
#define FMHOST_UNLOCK_OUTPUT() funlockfile( callback_output )
#endif

void log_callback( const char* msg, size_t msglen )
{
    UNREFERENCED( msg );

    if (!msglen)
    {
        hercules_has_exited = true;
        return;
    }

    if (fmhost_timestamped_console)
        return;

    FMHOST_LOCK_OUTPUT();
    fwrite( msg, 1, msglen, callback_output );
    callback_line_open = msg[ msglen - 1 ] != '\n';
    fflush( callback_output );
    FMHOST_UNLOCK_OUTPUT();
    fflush( stderr );
}

/* The engine logger may also write to a file or add diagnostic prefixes.
 * Observations go only to the supervisor's preserved output stream. */
static void fmhost_inspection_reply( const char* format, ... )
{
    va_list args;
    va_start( args, format );
    FMHOST_LOCK_OUTPUT();
    if (callback_line_open)
        fputc( '\n', callback_output );
    vfprintf( callback_output, format, args );
    fflush( callback_output );
    callback_line_open = false;
    FMHOST_UNLOCK_OUTPUT();
    va_end( args );
}

#include "fmhost_device_inspection.h"
#include "fmhost_rates.h"
#include "fmhost_engine_info.h"
#include "fmhost_dasd.h"
#include "fmhost_storage_inspection.h"
#include "fmhost_execution.h"
#include "fmhost_cpu_control.h"
#include "fmhost_disassembly.h"
#include "fmhost_tape.h"
#include "fmhost_operator_console.h"
#include "fmhost_machine_registers.h"
#include "fmhost_power_off.h"

/* Managed MainOS terminals have a fresh VTAM session per connection. The
 * supervisor releases the display only after VTAM reports it inactive. */
/* Fixed supervisor request. Capture starts only after a validated seat
 * binding. A stale connection cannot inspect its successor on the same CUU. */
static bool fmhost_delivery_request(const char *command)
{
    const char prefix[] = "FMHOSTDLV1 ";
    if (strncmp(command, prefix, sizeof(prefix) - 1)) return false;
#if defined(__APPLE__)
    char action[5], id[37], account[9], extra;
    unsigned address, token;
    FM_DELIVERY copy = {0};
    FM_Q_WINDOW queue = {0};
    int ok = 0;
    if (sscanf(command + sizeof(prefix) - 1, "%4s %36[0-9A-F-] %4x %10u %8[A-Z0-9@#$] %c",
               action, id, &address, &token, account, &extra) != 5 || strlen(id) != 36 ||
        address < 0xC0 || address > 0xC6 || !token ||
        (strcmp(action, "ARM") && strcmp(action, "END"))) return true;
    obtain_lock(&sysblk.config);
    DEVBLK *dev = find_device_by_devnum(0, (U16)address);
    if (dev && dev->devtype == 0x3270) {
        OBTAIN_DEVLOCK(dev);
        TELNET *t = dev->tn;
        if (dev->connected && t && !t->fmhost_lan && t->fmhost_connection == token) {
            if (!strcmp(action, "ARM")) {
                FM_DELIVERY fresh = t->fmhost_delivery;
                ok = !t->fmhost_waiting_vtam && fm_delivery_arm(&fresh,id,fm_delivery_now()) &&
                    fm_q_arm(&sysblk.fmhost_queue,address,token,account,fresh.start);
                if (ok) t->fmhost_delivery = fresh;
            } else if (!t->fmhost_waiting_vtam &&
                       fm_q_authorized(&sysblk.fmhost_queue,token,t->fmhost_delivery.start,account)) {
                uint64_t now = fm_delivery_now();
                if ((ok = fm_delivery_finish(&t->fmhost_delivery,id,now))) {
                    queue = fm_q_finish(&sysblk.fmhost_queue,token,t->fmhost_delivery.start,
                                        t->fmhost_delivery.finished,sysblk.mainstor,
                                        sysblk.mainsize ? sysblk.mainsize-1 : 0,now);
                    if (!queue.start) ok = 0;
                }
            }
            if (ok) copy = t->fmhost_delivery;
        }
        RELEASE_DEVLOCK(dev);
    }
    release_lock(&sysblk.config);
    char events[FM_DELIVERY_LIMIT*4+1] = "-";
    for (unsigned i=0;i<queue.count;i++)
        snprintf(events+4*i,5,"%04X",(unsigned)queue.events[i]);
    fmhost_inspection_reply("FMHOSTDLV1 %s %s %04X %u %u %u %u %u %u %u %u %u Q2 %u %u %s\n",
        action, id, address, token, ok, copy.writes, copy.chained, copy.held,
        copy.sent, copy.failed, copy.skipped, copy.finished,
        queue.ended,queue.skipped,events);
#endif
    return true;
}

/* Strict private commands. No guest command, terminal input or activation.
   The supervisor is responsible for independent evidence of guest release. */
#if defined(__APPLE__)
static bool fmhost_decimal(const char** cursor, uint64_t limit, uint64_t* value)
{
    const char* p = *cursor;
    uint64_t v = 0;
    if (*p < '1' || *p > '9') return false;
    do
    {
        const unsigned digit = *p++ - '0';
        if (v > (limit - digit) / 10) return false;
        v = 10 * v + digit;
    } while (*p >= '0' && *p <= '9');
    *cursor = p;
    *value = v;
    return true;
}
#endif

static bool fmhost_recover_terminal(const char* command)
{
#if defined(__APPLE__)
    const char* p = command;
    uint64_t token, ticks;
    bool ok = false;
    if (strncmp(p, "FMHOST32706", 11)) return false;
    p += 11;
    const bool claim = !strncmp(p, " CLAIM ", 7);
    if (!claim && strncmp(p, " RELEASE ", 9)) return true;
    p += claim ? 7 : 9;
    if (strncmp(p, "00C", 3) || p[3] < '0' || p[3] > '6' || p[4] != ' ')
        return true;
    const U16 address = 0x00C0 + p[3] - '0';
    p += 5;
    if (!fmhost_decimal(&p, UINT32_MAX, &token) || *p++ != ' ' ||
        !fmhost_decimal(&p, UINT64_MAX, &ticks) || *p)
        return true;

    if (sysblk.fmhost_recovery == FM_RECOVERY_BOUND && !claim)
    {
        obtain_lock(&sysblk.config);
        DEVBLK* dev = find_device_by_devnum(0, address);
        if (dev)
        {
            OBTAIN_DEVLOCK(dev);
            U64* gate = &sysblk.fmhost_generation[address - FM_TERM_FIRST];
            U64 held = __atomic_load_n(gate, __ATOMIC_ACQUIRE);
            if ((held & 1) && held != UINT64_MAX && dev->allocated && dev->console &&
                dev->devtype == 0x3270 && SSID_TO_LCSS(dev->ssid) == 0 &&
                dev->devnum == address && !dev->connected && !dev->tn && dev->fd == -1 &&
                dev->fmhost_first_token == token && dev->fmhost_detach_ticks == ticks &&
                __atomic_compare_exchange_n(gate, &held, held + 1, false,
                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            {
                dev->fmhost_first_token = 0;
                dev->fmhost_detach_ticks = 0;
                ok = true;
            }
            RELEASE_DEVLOCK(dev);
        }
        release_lock(&sysblk.config);
    }
    else if (sysblk.fmhost_recovery && sysblk.fmhost_quarantine == address &&
        (!claim || sysblk.fmhost_recovery == FM_RECOVERY_CLAIM))
    {
        obtain_lock(&sysblk.config);
        DEVBLK* dev = find_device_by_devnum(0, address);
        if (dev)
        {
            OBTAIN_DEVLOCK(dev);
            BYTE expected = claim ? FM_GATE_OPEN : FM_GATE_HELD;
            if (dev->allocated && dev->console && dev->devtype == 0x3270 &&
                SSID_TO_LCSS(dev->ssid) == 0 && dev->devnum == address &&
                !dev->connected && !dev->tn && dev->fd == -1 &&
                dev->fmhost_first_token == token && dev->fmhost_detach_ticks == ticks &&
                __atomic_compare_exchange_n(&sysblk.fmhost_quarantined, &expected,
                    claim ? FM_GATE_HELD : FM_GATE_RELEASED, false,
                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            {
                ok = true;
                if (claim)
                    LOGMSG("FMHOST32705 %04X %"PRIu32"\n", address, (U32)token);
                else
                {
                    dev->fmhost_first_token = 0;
                    dev->fmhost_detach_ticks = 0;
                }
            }
            RELEASE_DEVLOCK(dev);
        }
        release_lock(&sysblk.config);
    }
    fmhost_inspection_reply("FMHOST32706 %s %04X %"PRIu32" %"PRIu64" %u\n",
        claim ? "CLAIM" : "RELEASE", address, (U32)token, ticks, ok ? 1U : 0U);
    return true;
#else
    UNREFERENCED(command);
    return false;
#endif
}

static bool fmhost_vtam_terminal(const char* command, COMMANDHANDLER process_command)
{
    static const char prefix[] = "FMHOST32702 ";
    unsigned int address, token;
    char action[6], extra;
    const char* enabled;
    bool begin = false, activate = false;
    if (strncmp(command, prefix, sizeof(prefix) - 1) != 0)
        return false;
    enabled = getenv("FMHOST_DIRECT_TSO");
    if (!enabled || strcmp(enabled, "1") != 0
        || sscanf(command + sizeof(prefix) - 1, "%5s %4x %u %c", action, &address, &token, &extra) != 3
        || address < 0x00C0 || address > 0x00C6
        || (strcmp(action, "START") != 0 && strcmp(action, "OPEN") != 0 && strcmp(action, "CLOSE") != 0))
        return true;

    obtain_lock(&sysblk.config);
    DEVBLK* dev = find_device_by_devnum(0, (U16)address);
    if (dev && dev->devtype == 0x3270)
    {
        OBTAIN_DEVLOCK(dev);
        TELNET* terminal = dev->tn;
        if (dev->connected && terminal && terminal->fmhost_connection == token
            && terminal->fmhost_waiting_vtam)
        {
            if (strcmp(action, "START") == 0)
                begin = true;
            else if (strcmp(action, "OPEN") == 0)
            {
#if defined(__APPLE__)
                if (sysblk.fmhost_recovery == FM_RECOVERY_BOUND &&
                    terminal->fmhost_term.binding && terminal->fmhost_detach_device == address)
                    terminal->fmhost_term.phase = FM_TERM_NEW;
#endif
                terminal->fmhost_waiting_vtam = false;
                activate = true;
            }
            else
                shutdown(terminal->csock, SHUT_RDWR);
        }
        RELEASE_DEVLOCK(dev);
    }
    release_lock(&sysblk.config);
    if (begin || activate)
    {
        char vary[40];
        snprintf(vary, sizeof(vary), "/V NET,%s,ID=CUU%03X", begin ? "INACT,I" : "ACT", address);
        process_command(vary);
    }
    return true;
}

/*
 * Private FrameMaestro Host inspection channel, enabled by the local supervisor.
 * Reserved requests never enter the panel parser, command history, or guest.
 * Requests carry a fixed-width ID, CPU number, and optional register format.
 */
#define FMHOST_PSW_PREFIX "FMHOSTPSW1 "
#define FMHOST_PSW_TOKEN_LENGTH 36
#define FMHOST_REG_FORMAT "REGS1"
#define FMHOST_REG_COUNT 16
#define FMHOST_REG_MAX_HEX (FMHOST_REG_COUNT * 16)

static void fmhost_hex_bank( char* hex, const U64 bank[ FMHOST_REG_COUNT ], int width )
{
    int index;
    for (index = 0; index < FMHOST_REG_COUNT; ++index)
        snprintf( hex + index * width, (size_t) width + 1, "%0*"PRIX64, width, bank[ index ] );
}

static bool fmhost_inspect_psw( const char* command )
{
    const char* token;
    const char* architecture = NULL;
    const char* state = "running";
    unsigned int cpu;
    int arch = -1;
    bool include_regs;
    char data[ 768 ];
    QWORD psw;
    U64 general[ FMHOST_REG_COUNT ];
    U64 control[ FMHOST_REG_COUNT ];
    U64 access[ FMHOST_REG_COUNT ];
    size_t i;

    if (strncmp( command, FMHOST_PSW_PREFIX, sizeof( FMHOST_PSW_PREFIX ) - 1 ) != 0)
        return false;

    token = command + sizeof( FMHOST_PSW_PREFIX ) - 1;
    if (strlen( token ) < FMHOST_PSW_TOKEN_LENGTH + 3 ||
        token[ FMHOST_PSW_TOKEN_LENGTH ] != ' ')
        return true;
    include_regs = strcmp( token + FMHOST_PSW_TOKEN_LENGTH + 3, " " FMHOST_REG_FORMAT ) == 0;
    if (!include_regs && token[ FMHOST_PSW_TOKEN_LENGTH + 3 ])
        return true;

    for (i = 0; i < FMHOST_PSW_TOKEN_LENGTH; ++i)
    {
        if (i == 8 || i == 13 || i == 18 || i == 23)
        {
            if (token[ i ] != '-')
                return true;
        }
        else if (!strchr( "0123456789ABCDEF", token[ i ] ))
            return true;
    }

    if (!strchr( "0123456789ABCDEF", token[ FMHOST_PSW_TOKEN_LENGTH + 1 ] ) ||
        !strchr( "0123456789ABCDEF", token[ FMHOST_PSW_TOKEN_LENGTH + 2 ] ) ||
        sscanf( token + FMHOST_PSW_TOKEN_LENGTH + 1, "%2x", &cpu ) != 1)
        return true;

    STRLCPY( data, "offline" );
    if (cpu < _countof( sysblk.cpulock ))
    {
        obtain_lock( &sysblk.cpulock[ cpu ] );
        if (IS_CPU_ONLINE( cpu ))
        {
            REGS* regs = sysblk.regs[ cpu ];
            /* This is the same observational CPU lock as Hercules's PSW
             * panel command. It samples a running CPU without pausing it. */
            arch = regs->loadstate ? sysblk.arch_mode : regs->arch_mode;
            architecture = arch == ARCH_370_IDX ? "s370" :
                           arch == ARCH_390_IDX ? "esa390" :
                           arch == ARCH_900_IDX ? "zarchitecture" : NULL;
            if (architecture)
            {
                copy_psw( regs, psw );
                if (regs->cpustate == CPUSTATE_STOPPING)
                    state = "stopping";
                else if (WAITSTATE( &regs->psw ))
                    state = IS_IC_DISABLED_WAIT_PSW( regs ) ? "disabled-wait" : "enabled-wait";
                else if (regs->cpustate == CPUSTATE_STOPPED)
                    state = sysblk.instbreak ? "instruction-step" : "stopped";

                if (include_regs)
                {
                    for (i = 0; i < FMHOST_REG_COUNT; ++i)
                    {
                        general[ i ] = arch == ARCH_900_IDX ? regs->GR_G( i ) : regs->GR_L( i );
                        control[ i ] = arch == ARCH_900_IDX ? regs->CR_G( i ) : regs->CR_L( i );
                        if (arch != ARCH_370_IDX)
                            access[ i ] = regs->AR( i );
                    }
                }
            }
            else
                STRLCPY( data, "unavailable" );
        }
        release_lock( &sysblk.cpulock[ cpu ] );
    }

    if (architecture)
    {
        char hex[ sizeof( psw ) * 2 + 1 ];
        size_t length = arch == ARCH_900_IDX ? sizeof( psw ) : 8;
        static const char digits[] = "0123456789ABCDEF";
        for (i = 0; i < length; ++i)
        {
            hex[ 2 * i ]     = digits[ psw[ i ] >> 4 ];
            hex[ 2 * i + 1 ] = digits[ psw[ i ] & 0x0F ];
        }
        hex[ 2 * length ] = 0;
        if (include_regs)
        {
            int width = arch == ARCH_900_IDX ? 16 : 8;
            char general_hex[ FMHOST_REG_MAX_HEX + 1 ];
            char control_hex[ FMHOST_REG_MAX_HEX + 1 ];
            char access_hex[ FMHOST_REG_COUNT * 8 + 1 ] = "-";
            fmhost_hex_bank( general_hex, general, width );
            fmhost_hex_bank( control_hex, control, width );
            if (arch != ARCH_370_IDX)
                fmhost_hex_bank( access_hex, access, 8 );
            MSGBUF( data, "%s %s %s " FMHOST_REG_FORMAT " %s %s %s",
                architecture, state, hex, general_hex, control_hex, access_hex );
        }
        else
            MSGBUF( data, "%s %s %s", architecture, state, hex );
    }

    fmhost_inspection_reply( FMHOST_PSW_PREFIX "%.*s %02X %s\n",
        FMHOST_PSW_TOKEN_LENGTH, token, cpu, data );
    return true;
}

/**********************************************/
/* Keyboard thread responsible for reading    */
/* user input from the keyboard. It's a sep-  */
/* arate thread because 'fgets' blocks until  */
/* the user enters a command and presses      */
/* the enter key.                             */
/**********************************************/

LOCK  kb_lock;      // keyboard lock
COND  kb_read_cond; // keyboard read requested
COND  kb_data_cond; // keyboard data available
TID   kb_tid;       // keyboard thread id
char *cmdbuf;       // shared command buffer
bool kb_data_ready; // protected by kb_lock

#define CMDBUFSIZ  1024

void* kb_thread( void* argp )
{
    UNREFERENCED( argp );

    while (fgets( cmdbuf, CMDBUFSIZ, stdin ))
    {
        obtain_lock( &kb_lock );
        {
            size_t length = strlen( cmdbuf );
            if (length && cmdbuf[ length - 1 ] == '\n')
                cmdbuf[ length - 1 ] = 0;

            kb_data_ready = true;
            broadcast_condition( &kb_data_cond );
            while (kb_data_ready)
                wait_condition( &kb_read_cond, &kb_lock );
        }
        release_lock( &kb_lock );
    }
    return NULL;
}

int main( int argc, char* argv[] )
{
    int rc;
#if !defined( _MSVC_ )
    int output_fd;
#endif

#if defined( __APPLE__ )
    if (argc == 2 && strcmp( argv[1], "--fmhost-development-ports-capability" ) == 0)
    {
        bool (*enabled)(void) = (bool (*)(void)) dlsym(
            RTLD_DEFAULT, "fmhost_tcpip_development_ports_enabled" );
        if (!enabled || !enabled())
            return EXIT_FAILURE;
        return puts( "FMHOST_DEVELOPMENT_PORTS_V1" ) == EOF ? EXIT_FAILURE : EXIT_SUCCESS;
    }
    if (argc == 2 && strcmp( argv[1], "--fmhost-loopback-capability" ) == 0)
    {
        bool (*enabled)(void) = (bool (*)(void)) dlsym(
            RTLD_DEFAULT, "fmhost_tcpip_loopback_policy_enabled" );
        if (!enabled || !enabled())
            return EXIT_FAILURE;
        return puts( "FMHOST_LOOPBACK_POLICY_V1" ) == EOF ? EXIT_FAILURE : EXIT_SUCCESS;
    }
#endif

#if !defined( _MSVC_ )
#if defined( __APPLE__ )
    const char* managed_console = getenv( "FMHOST_TIMESTAMPED_CONSOLE" );
    fmhost_timestamped_console = !isatty( STDOUT_FILENO ) && !isatty( STDERR_FILENO ) &&
        managed_console && strcmp( managed_console, "1" ) == 0;
#endif
    if (fmhost_timestamped_console)
        callback_output = stderr; // Share the console writer's stream lock.
    else
    {
        /* The Unix logger redirects stdout during impl(). Preserve the
           original destination to prevent a callback from feeding it. */
        output_fd = dup( STDOUT_FILENO );
        if (output_fd < 0)
        {
            perror( "herclin: dup stdout" );
            return EXIT_FAILURE;
        }
        callback_output = fdopen( output_fd, "w" );
        if (!callback_output)
        {
            perror( "herclin: fdopen stdout" );
            close( output_fd );
            return EXIT_FAILURE;
        }
    }
#endif

    /*****************************************/
    /* COMMANDHANDLER is the function type   */
    /* of the engine's panel command handler */
    /* this MUST be resolved at run time     */
    /* since some HDL module might have      */
    /* redirected the initial engine function*/
    /*****************************************/

    COMMANDHANDLER  process_command;

#if defined( HDL_USE_LIBTOOL )
    /* LTDL Preloaded symbols for HDL using libtool */
    LTDL_SET_PRELOADED_SYMBOLS();
#endif

    /******************************************/
    /* Register the 'log_callback' function   */
    /* as the log message callback routine    */
    /******************************************/
    registerLogCallback( log_callback );

    /******************************************/
    /* Initialize the HERCULE Engine          */
    /******************************************/
    /* Informational options can succeed before engine/thread initialization.
       Enter the client loop only after a configuration has been processed. */
    if ((rc = impl( argc, argv )) == 0 && sysblk.config_processed)
    {
        const char* fmhost_inspection = getenv( "FMHOST_PROCESSOR_INSPECTION" );
        const bool fmhost_inspection_enabled = fmhost_inspection &&
            strcmp( fmhost_inspection, "1" ) == 0;
        sysblk.panel_init = 1;
        sysblk.herclin = 1;

        /******************************************/
        /* Get the command handler function       */
        /* This MUST be done after IML            */
        /******************************************/
        process_command = getCommandHandler();

        /******************************************/
        /* Create locks, conditions and buffers   */
        /* needed by the keyboard thread...       */
        /******************************************/

        initialize_lock( &kb_lock );
        initialize_condition( &kb_read_cond );
        initialize_condition( &kb_data_cond );

        cmdbuf = (char*) malloc( CMDBUFSIZ );

        /******************************************/
        /* Create a worker thread to read from    */
        /* the keyboard so we don't block forever */
        /* waiting for keyboard during shutdown.  */
        /******************************************/

        rc = create_thread( &kb_tid, DETACHED,
             kb_thread, NULL, HERCLIN_KB_THREAD );
        if (rc)
        {
            // "Error in function create_thread(): %s"
            WRMSG( HHC00102, "S", strerror( rc ));
            return -1;
        }

        /******************************************/
        /* Read keyboard, pass to Command Handler */
        /******************************************/

        obtain_lock( &kb_lock );
        {
            if (fmhost_inspection_enabled)
            {
                fmhost_inspection_reply( FMHOST_PSW_PREFIX "READY\n"
                    FMHOST_PSW_PREFIX FMHOST_REG_FORMAT "\n"
                    FMHOST_CPU_CONTROL_PREFIX "READY\n"
                    FMHOST_DEVICE_PREFIX "READY\n"
                    FMHOST_DEVICE_DETAIL_PREFIX "READY\n"
                    FMHOST_DEVICE_PAGE_PREFIX "READY\n"
                    FMHOST_RATES_PREFIX "READY\n"
                    FMHOST_RATES_PREFIX FMHOST_RATES_ENGINE "\n"
                    FMHOST_DASD_PREFIX "READY\n"
                    FMHOST_STORAGE_PREFIX "READY\n"
                    FMHOST_MEASURED_STORAGE_PREFIX "READY\n"
                    FMHOST_DISASSEMBLY_PREFIX "READY\n"
                    FMHOST_EXECUTION_PREFIX "READY\n"
                    FMHOST_OPERATOR_PREFIX "READY\n" FMHOST_TAPE_READY FMHOST_MACHINE_REGISTERS_READY FMHOST_POWER_OFF_READY );
                fmhost_inspection_reply( "FMHOSTMACHINE1 %u %"PRIu64"\n",
                    (unsigned) sysblk.cpus, (uint64_t) sysblk.mainsize );
                fmhost_exec_context_ready();
                fmhost_engine_info_ready();
            }
            while (!hercules_has_exited)
            {
                // A command remains ready even if its signal races the timeout.
                while (!kb_data_ready && !hercules_has_exited)
                    timed_wait_condition_relative_usecs( &kb_data_cond, &kb_lock,
                                                        PANEL_REFRESH_RATE_FAST * 1000, NULL );
                if (hercules_has_exited)
                    break;

                if (!(fmhost_inspection_enabled &&
                      (fmhost_inspect_psw( cmdbuf ) || fmhost_cpu_control( cmdbuf ) || fmhost_inspect_devices( cmdbuf ) || fmhost_inspect_rates( cmdbuf ) ||
                       fmhost_inspect_dasd( cmdbuf ) || fmhost_inspect_storage( cmdbuf ) ||
                       fmhost_inspect_disassembly( cmdbuf ) || fmhost_execute_debugger( cmdbuf ) ||
                       fmhost_inspect_machine_registers( cmdbuf ) || fmhost_power_off( cmdbuf ) ||
                       fmhost_change_tape( cmdbuf ) || fmhost_operator_console( cmdbuf ) ||
                       fmhost_delivery_request( cmdbuf ) || fmhost_recover_terminal( cmdbuf ) ||
                       fmhost_vtam_terminal( cmdbuf, process_command ))))
                    process_command( cmdbuf );

                kb_data_ready = false;
                broadcast_condition( &kb_read_cond );
            }
        }
        release_lock( &kb_lock );

        sysblk.panel_init = 0;
    }

#if !defined( _MSVC_ )
    if (callback_output != stderr)
        fclose( callback_output );
#endif
    return rc;
}
