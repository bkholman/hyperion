/* Copyright 2026 Dezota LLC. Released under the Q Public License of cpu.c. */
#ifndef FMHOST_BREAK_SCOPE_H
#define FMHOST_BREAK_SCOPE_H

#define FMHOST_BREAK_ANY       0U
#define FMHOST_BREAK_REAL      0x01000000U
#define FMHOST_BREAK_DAT       0x02000000U

/* The S/370 instruction-fetch space stays primary even in secondary-space mode.
 * An origin identifies its primary DAT table, not a task or a numeric ASN. */
#define FMHOST_370_BREAK_SCOPE( regs )                                    \
    ((!ECMODE( &(regs)->psw ) || !((regs)->psw.sysmask & PSW_DATMODE))     \
        ? FMHOST_BREAK_REAL : FMHOST_BREAK_DAT | ((regs)->CR_L(1) & STD_370_STO))

/* The private macOS core exports these without changing Hercules structures. */
#if defined( __APPLE__ ) && defined( __clang__ )
#define FMHOST_CORE_BREAK_CONTEXT
extern U32 fmhost_core_break_epoch( void );
extern bool fmhost_core_set_break_scope( U32 epoch, U32 scope );
extern void fmhost_core_release_break( void );
#endif

#endif
