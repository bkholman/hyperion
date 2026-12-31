/* ASSIST.C     (C) Copyright Roger Bowler, 1999-2012                */
/*              (C) Copyright Jan Jaeger, 1999-2012                  */
/*              (C) and others 2013-2023                             */
/*              ESA/390 MVS Assist Routines                          */
/*                                                                   */
/*   Released under "The Q Public License Version 1"                 */
/*   (http://www.hercules-390.org/herclic.html) as modifications to  */
/*   Hercules.                                                       */

/* z/Architecture support - (C) Copyright Jan Jaeger, 1999-2012      */

/*-------------------------------------------------------------------*/
/* This module contains routines which process the MVS Assist        */
/* instructions described in the manual GA22-7079-01.                */
/*-------------------------------------------------------------------*/

/*           Instruction decode rework - Jan Jaeger                  */
/*           Correct address wraparound - Jan Jaeger                 */
/*           Add dummy assist instruction - Jay Maynard,             */
/*               suggested by Brandon Hill                           */

#include "hstdinc.h"

#define _ASSIST_C_
#define _HENGINE_DLL_

#include "hercules.h"
#include "opcode.h"
#include "inline.h"
#include "ecpsvm.h"

DISABLE_GCC_UNUSED_SET_WARNING;

#if !defined(_ASSIST_C)

#define _ASSIST_C

/*-------------------------------------------------------------------*/
/* Control block offsets fixed by architecture                       */
/*-------------------------------------------------------------------*/

/* Prefixed storage area offsets */
#define PSALCPUA        0x2F4           /* Logical CPU address       */
#define PSAHLHI         0x2F8           /* Locks held indicators     */

/* Bit settings for PSAHLHI */
#define PSACMSLI        0x00000002      /* CMS lock held indicator   */
#define PSALCLLI        0x00000001      /* Local lock held indicator */

#define PSACSTK         0x380           /* Ptr to FRR stack          */
#define PSALSFCC        0x3F4           /* Branch addr if stack full */
/* Secondary-space indicator stored in an FRR stack entry. */
#define PSAXMODE        0x40            /* 0=Primary, 1=Secondary    */

#define PSAXMCR3        0x5C4           /* CR3 & CR4 in PSA          */

/* Address space control block offsets */
#define ASCBLOCK        0x080           /* Local lock                */
#define ASCBLSWQ        0x084           /* Local lock suspend queue  */

/* Lock interface table offsets */
#define LITOLOC         (-16)           /* Obtain local error exit   */
#define LITRLOC         (-12)           /* Release local error exit  */
#define LITOCMS         (-8)            /* Obtain CMS error exit     */
#define LITRCMS         (-4)            /* Release CMS error exit    */

#endif /*!defined(_ASSIST_C)*/

/* The macro below allows each assist instruction to execute in a virtual
   machine. Per GA22-7072-0, these assist instructions must co-exist with
   ECPS:VM if present (whether enabled or disabled), so that MVS running
   as a guest of VM can use these assists. This is the "Virtual Machine
   Extended Facility Assist" feature, also known as "370E" in VM. The macro
   will allow execution of these privileged assist instructions when the
   real PSW is in the problem state -- if and only if the guest virtual
   machine PSW is in the virtual supervisor state (ECPSVM_CR6_VIRTPROB=0)
   and the 370E feature is enabled (ECPS_CR6_VMMVSAS=1).  Otherwise, the
   PRIV_CHECK macro is invoked to cause a privileged operation exception.
*/
#define GUEST_CHECK( ) \
    if (PROBSTATE( &regs->psw )) \
    { \
        if ((regs->CR_L(6) & (ECPSVM_CR6_VIRTPROB + ECPSVM_CR6_VMMVSAS)) != ECPSVM_CR6_VMMVSAS) \
           PRIV_CHECK( regs ); \
    }

#if !defined( FEATURE_S390_DAT ) && !defined( FEATURE_001_ZARCH_INSTALLED_FACILITY )

/*-------------------------------------------------------------------*/
/* E502       - Page Fix                                       [SSE] */
/*-------------------------------------------------------------------*/
DEF_INST(fix_page)
{
int     b1, b2;                         /* Values of base field      */
VADR    effective_addr1,
        effective_addr2;                /* Effective addresses       */
RADR    mplp;

#define MPLPFAL  0x34

    SSE( inst, regs, b1, effective_addr1, b2, effective_addr2 );
    PER_ZEROADDR_XCHECK2( regs, b1, b2 );

    GUEST_CHECK();

    /* The Page Fix assist cannot return via the PTT_ERR( ) method as used
       in most of the other assists here.  Per GA22-7079-1 "IBM System/370
       Assists for MVS", this assist must NOT exit to the next sequential
       instruction.  Instead, we follow the "simplified execution path"
       described on page 3 of that documentation for Fix Page.
    */
    regs->GR_L(14) = PSW_IA_FROM_IP(regs, 0);

    mplp = ARCH_DEP( vfetch4 )( (effective_addr2 & ADDRESS_MAXWRAP( regs )),
        USE_INST_SPACE, regs );

    regs->GR_L(15) = ARCH_DEP( vfetch4 )( (( mplp+MPLPFAL ) & ADDRESS_MAXWRAP( regs )),
        USE_INST_SPACE, regs );

    SET_PSW_IA_AND_MAYBE_IP( regs, regs->GR_L(15) );
}
#endif /* !defined( FEATURE_S390_DAT ) && !defined( FEATURE_001_ZARCH_INSTALLED_FACILITY ) */


/*-------------------------------------------------------------------*/
/* E503       - SVC assist                                     [SSE] */
/*-------------------------------------------------------------------*/
DEF_INST(svc_assist)
{
int     b1, b2;                         /* Values of base field      */
VADR    effective_addr1,
        effective_addr2;                /* Effective addresses       */

    SSE(inst, regs, b1, effective_addr1, b2, effective_addr2);
    PER_ZEROADDR_XCHECK2( regs, b1, b2 );

    GUEST_CHECK( );

    PTT_ERR( "*E503 SVCA", effective_addr1, effective_addr2, regs->psw.IA_L );
    /*INCOMPLETE: NO ACTION IS TAKEN, THE SVC IS UNASSISTED
                  AND MVS WILL HAVE TO HANDLE THE SITUATION*/
}


/*-------------------------------------------------------------------*/
/* E504       - Obtain Local Lock                              [SSE] */
/*-------------------------------------------------------------------*/
DEF_INST(obtain_local_lock)
{
    int     b1, b2;                     /* Values of base field      */
    VADR    effective_addr1,
            effective_addr2;            /* Effective addresses       */
    VADR    ascb_addr;                  /* Virtual address of ASCB   */
    U32     hlhi_word;                  /* Highest lock held word    */
    VADR    lit_addr;                   /* Virtual address of lock
                                           interface table           */
    U32     lcpa;                       /* Logical CPU address       */
    VADR    newia;                      /* Unsuccessful branch addr  */
    BYTE   *mainstor;                   /* mainstor address          */
    U32     old;                        /* old value                 */
    U32     new;                        /* new value                 */
    int     acc_mode = 0;               /* access mode to use        */

    SSE(inst, regs, b1, effective_addr1, b2, effective_addr2);
    PER_ZEROADDR_XCHECK2( regs, b1, b2 );

    GUEST_CHECK( );

    /* Specification exception if operands are not on word boundary */
    if ((effective_addr1 & 0x00000003) || (effective_addr2 & 0x00000003))
        ARCH_DEP(program_interrupt) (regs, PGM_SPECIFICATION_EXCEPTION);

    PERFORM_SERIALIZATION(regs);

    /* MAINLOCK may be required if cmpxchg assists unavailable */
    OBTAIN_MAINLOCK(regs);
    {
        if (ACCESS_REGISTER_MODE(&regs->psw))
            acc_mode = USE_PRIMARY_SPACE;

        /* Load ASCB address from first operand location */
        ascb_addr = ARCH_DEP(vfetch4) ( effective_addr1, acc_mode, regs );

        /* Load locks held bits from second operand location */
        hlhi_word = ARCH_DEP(vfetch4) ( effective_addr2, acc_mode, regs );

        /* Fetch our logical CPU address from PSALCPUA */
        lcpa = ARCH_DEP(vfetch4) ( effective_addr2 - 4, acc_mode, regs );

        /* Get mainstor address of ASCBLOCK word */
        mainstor = MADDRL (ascb_addr + ASCBLOCK, 4, b2, regs, ACCTYPE_WRITE, regs->psw.pkey);

        /* The lock word should contain 0; use this as our compare value.
           Swap in the CPU address in lpca */
        old = 0;
        new = CSWAP32(lcpa);

        /* Try exchanging values; cmpxchg4 returns 0=success, !0=failure */
        if (!cmpxchg4( &old, new, mainstor ))
        {
            /* Store the unchanged value into the second operand to
            ensure suppression in the event of an access exception */
            ARCH_DEP(vstore4) ( hlhi_word, effective_addr2, acc_mode, regs );

            /* Set the local lock held bit in the second operand */
            hlhi_word |= PSALCLLI;
            ARCH_DEP(vstore4) ( hlhi_word, effective_addr2, acc_mode, regs );

            /* Set register 13 to zero to indicate lock obtained */
            regs->GR_L(13) = 0;
        }
        else
        {
            /* Fetch the lock interface table address from the
            second word of the second operand, and load the
            new instruction address and amode from LITOLOC */
            lit_addr = ARCH_DEP(vfetch4) ( effective_addr2 + 4, acc_mode, regs ) + LITOLOC;
            lit_addr &= ADDRESS_MAXWRAP(regs);
            newia = ARCH_DEP(vfetch4) ( lit_addr, acc_mode, regs );

            /* Save the link information in register 12 */
            regs->GR_L(12) = PSW_IA_FROM_IP(regs, 0);

            /* Copy LITOLOC into register 13 to signify obtain failure */
            regs->GR_L(13) = newia;

            /* Update the PSW instruction address */
            SET_PSW_IA_AND_MAYBE_IP(regs, newia);
        }
    }
    RELEASE_MAINLOCK(regs);

    PERFORM_SERIALIZATION(regs);

} /* end function obtain_local_lock */


/*-------------------------------------------------------------------*/
/* E505       - Release Local Lock                             [SSE] */
/*-------------------------------------------------------------------*/
DEF_INST(release_local_lock)
{
int     b1, b2;                         /* Values of base field      */
VADR    effective_addr1,
        effective_addr2;                /* Effective addresses       */
VADR    ascb_addr;                      /* Virtual address of ASCB   */
VADR    lock_addr;                      /* Virtual addr of ASCBLOCK  */
VADR    susp_addr;                      /* Virtual addr of ASCBLSWQ  */
U32     hlhi_word;                      /* Highest lock held word    */
VADR    lit_addr;                       /* Virtual address of lock
                                           interface table           */
U32     lock;                           /* Lock value                */
U32     susp;                           /* Lock suspend queue        */
U32     lcpa;                           /* Logical CPU address       */
VADR    newia;                          /* Unsuccessful branch addr  */
int     acc_mode = 0;                   /* access mode to use        */

    SSE(inst, regs, b1, effective_addr1, b2, effective_addr2);
    PER_ZEROADDR_XCHECK2( regs, b1, b2 );

    GUEST_CHECK( );

    /* Specification exception if operands are not on word boundary */
    if ((effective_addr1 & 0x00000003) || (effective_addr2 & 0x00000003))
        ARCH_DEP(program_interrupt) (regs, PGM_SPECIFICATION_EXCEPTION);

    /* Obtain main-storage access lock */
    OBTAIN_MAINLOCK_UNCONDITIONAL(regs);

    if (ACCESS_REGISTER_MODE(&regs->psw))
        acc_mode = USE_PRIMARY_SPACE;

    /* Load ASCB address from first operand location */
    ascb_addr = ARCH_DEP(vfetch4) ( effective_addr1, acc_mode, regs );

    /* Load locks held bits from second operand location */
    hlhi_word = ARCH_DEP(vfetch4) ( effective_addr2, acc_mode, regs );

    /* Fetch our logical CPU address from PSALCPUA */
    lcpa = ARCH_DEP(vfetch4) ( effective_addr2 - 4, acc_mode, regs );

    /* Fetch the local lock and the suspend queue from the ASCB */
    lock_addr = (ascb_addr + ASCBLOCK) & ADDRESS_MAXWRAP(regs);
    susp_addr = (ascb_addr + ASCBLSWQ) & ADDRESS_MAXWRAP(regs);
    lock = ARCH_DEP(vfetch4) ( lock_addr, acc_mode, regs );
    susp = ARCH_DEP(vfetch4) ( susp_addr, acc_mode, regs );

    /* Test if this CPU holds the local lock, and does not hold
       any CMS lock, and the local lock suspend queue is empty */
    if (lock == lcpa
        && (hlhi_word & (PSALCLLI | PSACMSLI)) == PSALCLLI
        && susp == 0)
    {
        /* Store the unchanged value into the second operand to
           ensure suppression in the event of an access exception */
        ARCH_DEP(vstore4) ( hlhi_word, effective_addr2, acc_mode, regs );

        /* Clear the local lock held bit in the second operand */
        hlhi_word &= ~PSALCLLI;
        ARCH_DEP(vstore4) ( hlhi_word, effective_addr2, acc_mode, regs );

        /* Set the local lock to zero */
        ARCH_DEP(vstore4) ( 0, lock_addr, acc_mode, regs );

        /* Set register 13 to zero to indicate lock released */
        regs->GR_L(13) = 0;
    }
    else
    {
        /* Fetch the lock interface table address from the
           second word of the second operand, and load the
           new instruction address and amode from LITRLOC */
        lit_addr = ARCH_DEP(vfetch4) ( effective_addr2 + 4, acc_mode, regs ) + LITRLOC;
        lit_addr &= ADDRESS_MAXWRAP(regs);
        newia = ARCH_DEP(vfetch4) ( lit_addr, acc_mode, regs );

        /* Save the link information in register 12 */
        regs->GR_L(12) = PSW_IA_FROM_IP(regs, 0);

        /* Copy LITRLOC into register 13 to signify release failure */
        regs->GR_L(13) = newia;

        /* Update the PSW instruction address */
        SET_PSW_IA_AND_MAYBE_IP(regs, newia);
    }

    /* Release main-storage access lock */
    RELEASE_MAINLOCK_UNCONDITIONAL(regs);

} /* end function release_local_lock */


/*-------------------------------------------------------------------*/
/* E506       - Obtain CMS Lock                                [SSE] */
/*-------------------------------------------------------------------*/
DEF_INST(obtain_cms_lock)
{
    int     b1, b2;                     /* Values of base field      */
    VADR    effective_addr1,
            effective_addr2;            /* Effective addresses       */
    VADR    ascb_addr;                  /* Virtual address of ASCB   */
    U32     hlhi_word;                  /* Highest lock held word    */
    VADR    lit_addr;                   /* Virtual address of lock
                                           interface table           */
    VADR    lock_addr;                  /* Lock address              */
    int     lock_arn;                   /* Lock access register      */
    U32     lock;                       /* Lock value                */
    VADR    newia;                      /* Unsuccessful branch addr  */
    BYTE   *mainstor;                   /* mainstor address          */
    U32     old;                        /* old value                 */
    U32     new;                        /* new value                 */
    U32     locked = 0;                 /* status of cmpxchg4 result */
    int     acc_mode = 0;               /* access mode to use        */

    SSE(inst, regs, b1, effective_addr1, b2, effective_addr2);
    PER_ZEROADDR_XCHECK2( regs, b1, b2 );

    GUEST_CHECK( );

    /* Specification exception if operands are not on word boundary */
    if ((effective_addr1 & 0x00000003) || (effective_addr2 & 0x00000003))
        ARCH_DEP(program_interrupt) (regs, PGM_SPECIFICATION_EXCEPTION);

    PERFORM_SERIALIZATION(regs);

    /* General register 11 contains the lock address */
    lock_addr = regs->GR_L(11) & ADDRESS_MAXWRAP(regs);
    lock_arn = 11;

    /* MAINLOCK may be required if cmpxchg assists unavailable */
    OBTAIN_MAINLOCK(regs);
    {
        if (ACCESS_REGISTER_MODE(&regs->psw))
            acc_mode = USE_PRIMARY_SPACE;

        /* Load ASCB address from first operand location */
        ascb_addr = ARCH_DEP(vfetch4) ( effective_addr1, acc_mode, regs );

        /* Load locks held bits from second operand location */
        hlhi_word = ARCH_DEP(vfetch4) ( effective_addr2, acc_mode, regs );

        /* Fetch the lock addressed by general register 11 */
        lock = ARCH_DEP(vfetch4) ( lock_addr, acc_mode, regs );

        /* Validate that the address space meets criteria to obtain the CMS lock:
             the target lock word pointed to by GR11 must be 0,
             the LOCAL lock *must* be held on this CPU,
             and the CMS lock must *not* be held on this CPU.  */
        if (lock == 0
            && (hlhi_word & (PSALCLLI | PSACMSLI)) == PSALCLLI)
        {
            /* Get mainstor address of lock word */
            mainstor = MADDRL (lock_addr, 4, b2, regs, ACCTYPE_WRITE, regs->psw.pkey);

            /* The lock word should contain 0; use this as our compare value.
            Swap in the ASCB address from instruction operand 1            */
            old = 0;
            new = CSWAP32(ascb_addr);

            /* Try exchanging values; cmpxchg4 returns 0=success, !0=failure */
            locked = !cmpxchg4( &old, new, mainstor );
        }

        if (locked)
        {
            /* Store the unchanged value into the second operand to
            ensure suppression in the event of an access exception */
            ARCH_DEP(vstore4) ( hlhi_word, effective_addr2, acc_mode, regs );

            /* Set the CMS lock held bit in the second operand */
            hlhi_word |= PSACMSLI;
            ARCH_DEP(vstore4) ( hlhi_word, effective_addr2, acc_mode, regs );

            /* Set register 13 to zero to indicate lock obtained */
            regs->GR_L(13) = 0;
        }
        else
        {
            /* Fetch the lock interface table address from the
            second word of the second operand, and load the
            new instruction address and amode from LITOCMS */
            lit_addr = ARCH_DEP(vfetch4) ( effective_addr2 + 4, acc_mode, regs ) + LITOCMS;
            lit_addr &= ADDRESS_MAXWRAP(regs);
            newia = ARCH_DEP(vfetch4) ( lit_addr, acc_mode, regs );

            /* Save the link information in register 12 */
            regs->GR_L(12) = PSW_IA_FROM_IP(regs, 0);

            /* Copy LITOCMS into register 13 to signify obtain failure */
            regs->GR_L(13) = newia;

            /* Update the PSW instruction address */
            SET_PSW_IA_AND_MAYBE_IP(regs, newia);
        }
    }
    RELEASE_MAINLOCK(regs);

    PERFORM_SERIALIZATION(regs);

} /* end function obtain_cms_lock */


/*-------------------------------------------------------------------*/
/* E507       - Release CMS Lock                               [SSE] */
/*-------------------------------------------------------------------*/
DEF_INST(release_cms_lock)
{
int     b1, b2;                         /* Values of base field      */
VADR    effective_addr1,
        effective_addr2;                /* Effective addresses       */
VADR    ascb_addr;                      /* Virtual address of ASCB   */
U32     hlhi_word;                      /* Highest lock held word    */
VADR    lit_addr;                       /* Virtual address of lock
                                           interface table           */
VADR    lock_addr;                      /* Lock address              */
int     lock_arn;                       /* Lock access register      */
U32     lock;                           /* Lock value                */
U32     susp;                           /* Lock suspend queue        */
VADR    newia;                          /* Unsuccessful branch addr  */
int     acc_mode = 0;                   /* access mode to use        */

    SSE(inst, regs, b1, effective_addr1, b2, effective_addr2);
    PER_ZEROADDR_XCHECK2( regs, b1, b2 );

    GUEST_CHECK( );

    /* Specification exception if operands are not on word boundary */
    if ((effective_addr1 & 0x00000003) || (effective_addr2 & 0x00000003))
        ARCH_DEP(program_interrupt) (regs, PGM_SPECIFICATION_EXCEPTION);

    /* General register 11 contains the lock address */
    lock_addr = regs->GR_L(11) & ADDRESS_MAXWRAP(regs);
    lock_arn = 11;

    /* Obtain main-storage access lock */
    OBTAIN_MAINLOCK_UNCONDITIONAL(regs);

    if (ACCESS_REGISTER_MODE(&regs->psw))
        acc_mode = USE_PRIMARY_SPACE;

    /* Load ASCB address from first operand location */
    ascb_addr = ARCH_DEP(vfetch4) ( effective_addr1, acc_mode, regs );

    /* Load locks held bits from second operand location */
    hlhi_word = ARCH_DEP(vfetch4) ( effective_addr2, acc_mode, regs );

    /* Fetch the CMS lock and the suspend queue word */
    lock = ARCH_DEP(vfetch4) ( lock_addr, acc_mode, regs );
    susp = ARCH_DEP(vfetch4) ( lock_addr + 4, acc_mode, regs );

    /* Test if current ASCB holds this lock, the locks held indicators
       show a CMS lock is held, and the lock suspend queue is empty */
    if (lock == ascb_addr
        && (hlhi_word & PSACMSLI)
        && susp == 0)
    {
        /* Store the unchanged value into the second operand to
           ensure suppression in the event of an access exception */
        ARCH_DEP(vstore4) ( hlhi_word, effective_addr2, acc_mode, regs );

        /* Clear the CMS lock held bit in the second operand */
        hlhi_word &= ~PSACMSLI;
        ARCH_DEP(vstore4) ( hlhi_word, effective_addr2, acc_mode, regs );

        /* Set the CMS lock to zero */
        ARCH_DEP(vstore4) ( 0, lock_addr, acc_mode, regs );

        /* Set register 13 to zero to indicate lock released */
        regs->GR_L(13) = 0;
    }
    else
    {
        /* Fetch the lock interface table address from the
           second word of the second operand, and load the
           new instruction address and amode from LITRCMS */
        lit_addr = ARCH_DEP(vfetch4) ( effective_addr2 + 4, acc_mode, regs ) + LITRCMS;
        lit_addr &= ADDRESS_MAXWRAP(regs);
        newia = ARCH_DEP(vfetch4) ( lit_addr, acc_mode, regs );

        /* Save the link information in register 12 */
        regs->GR_L(12) = PSW_IA_FROM_IP(regs, 0);

        /* Copy LITRCMS into register 13 to signify release failure */
        regs->GR_L(13) = newia;

        /* Update the PSW instruction address */
        SET_PSW_IA_AND_MAYBE_IP(regs, newia);
    }

    /* Release main-storage access lock */
    RELEASE_MAINLOCK_UNCONDITIONAL(regs);

} /* end function release_cms_lock */


#if __GEN_ARCH == 370 && !defined(FEATURE_TRACING)

/* Logical locations and field offsets from GA22-7079-1, pp. 6–7. */
enum {
    MVS_TRACE_HEADER = 0x54,
    MVS_TRACE_CSW = 0x40,
    MVS_TRACE_SVC_INFO = 0x88,
    MVS_TRACE_PROGRAM_INFO = 0x8C,
    MVS_TRACE_TEA = 0x90,
    MVS_TRACE_IO_ADDRESS = 0xBA,
    MVS_TRACE_CURRENT_TCB = 0x21C,
    MVS_TRACE_CHANNEL_SET = 0x414,
    MVS_TRACE_SRB_PASID = 14,
    MVS_TRACE_SRB_TCB = 16,
    MVS_TRACE_ENTRY_SIZE = 32,
};

static void ARCH_DEP(mvs_trace_record)(BYTE record[MVS_TRACE_ENTRY_SIZE],
    BYTE operation, VADR mark_addr, VADR psw_addr, int space, REGS *regs)
{
    static const BYTE type[] = { 2, 3, 4, 5, 7, 8 };
    VADR mask = ADDRESS_MAXWRAP( regs );
    VADR srb = regs->GR_L(0) & mask;
    VADR rb = regs->GR_L(3) & mask;
    U32 info;
    ETOD clock;

    ARCH_DEP( vfetchc )( record, 7, psw_addr, space, regs );
    record[20] = record[2];
    record[2] = type[operation - 8] << 4;
    record[21] = regs->cpuad;
    STORE_HW( record + 22, ARCH_DEP( vfetch2 )( mark_addr, space, regs ) );

    if (operation == 0x0B)
    {
        U16 ioaddr = ARCH_DEP( vfetch2 )( MVS_TRACE_IO_ADDRESS, space, regs );
        record[2] |= (ioaddr >> 8) & 0x0F;
        record[3] = ioaddr;
        ARCH_DEP( vfetchc )( record + 8, 7, MVS_TRACE_CSW, space, regs );
#if defined(FEATURE_CHANNEL_SWITCHING)
        U16 chanset = ARCH_DEP( vfetch2 )( MVS_TRACE_CHANNEL_SET, space, regs );
        record[21] = ((chanset & 0x0F) << 4) | (regs->cpuad & 0x0F);
#endif
    }
    else
    {
        U32 word8 = regs->GR_L(15);
        U32 word12 = regs->GR_L(0);
        BYTE ilc = 0;

        switch (operation)
        {
            case 0x08:  /* SVC interruption */
                info = ARCH_DEP( vfetch4 )( MVS_TRACE_SVC_INFO, space, regs );
                ilc = (BYTE)(info >> 16);
                record[3] = info;
                break;

            case 0x09:  /* Program interruption */
                info = ARCH_DEP( vfetch4 )( MVS_TRACE_PROGRAM_INFO, space, regs );
                ilc = (BYTE)(info >> 16);
                record[3] = info;
                word12 = ARCH_DEP( vfetch4 )( MVS_TRACE_TEA, space, regs );
                break;

            case 0x0A:  /* Initial SRB dispatch */
                word8 = ARCH_DEP( vfetch2 )( (srb + MVS_TRACE_SRB_PASID) & mask,
                                           space, regs );
                record[3] = 0;
                break;

            case 0x0C:  /* Task dispatch */
                ilc = ARCH_DEP( vfetchb )( (rb - 3) & mask, space, regs );
                record[3] = ARCH_DEP( vfetchb )( (rb - 1) & mask, space, regs );
                break;

            case 0x0D:  /* SVC return */
                ilc = ARCH_DEP( vfetchb )( (psw_addr - 19) & mask, space, regs );
                record[3] = ARCH_DEP( vfetchb )( (psw_addr - 17) & mask, space, regs );
                break;
        }

        STORE_FW( record + 8, word8 );
        STORE_FW( record + 12, word12 );
        STORE_FW( record + 16, regs->GR_L(1) );
        record[20] = operation == 0x0A ? 0
                   : (record[20] & 0x3F) | ((ilc & 0x06) << 5);
    }

    VADR tcb = operation == 0x0A ? (srb + MVS_TRACE_SRB_TCB) & mask
                                 : MVS_TRACE_CURRENT_TCB;
    STORE_FW( record + 24, ARCH_DEP( vfetch4 )( tcb, space, regs ) );

    etod_clock( regs, &clock, ETOD_standard );
    STORE_FW( record + 28, (U32)(ETOD2TOD( clock ) >> 8) );
}

static void ARCH_DEP(trace_mvs)(BYTE inst[], REGS *regs)
{
    int b1, b2, space;
    VADR mark_addr, psw_addr, header, mask;
    BYTE record[MVS_TRACE_ENTRY_SIZE] = { 0 };

    SSE( inst, regs, b1, mark_addr, b2, psw_addr );
    PER_ZEROADDR_XCHECK2( regs, b1, b2 );
    GUEST_CHECK();

    mask = ADDRESS_MAXWRAP( regs );
    space = ECMODE( &regs->psw ) && SECONDARY_SPACE_MODE( &regs->psw )
        ? USE_SECONDARY_SPACE : USE_PRIMARY_SPACE;
    header = ARCH_DEP( vfetch4 )( MVS_TRACE_HEADER, space, regs ) & mask;
    if (header & 7)
        ARCH_DEP( program_interrupt )( regs, PGM_SPECIFICATION_EXCEPTION );

    /* Hold the allocation through the entry store so assists on other
       CPUs cannot reuse the slot while this one is being published.
       Program interruption releases the main-storage lock on a fault. */
    OBTAIN_MAINLOCK_UNCONDITIONAL( regs );
    for (;;)
    {
        U32 current = ARCH_DEP( vfetch4 )( header, space, regs );
        U32 start = ARCH_DEP( vfetch4 )( (header + 4) & mask, space, regs );
        U32 limit = ARCH_DEP( vfetch4 )( (header + 8) & mask, space, regs );
        U32 advanced = current + MVS_TRACE_ENTRY_SIZE;
        bool wrap = advanced >= limit;
        U32 selected = wrap ? start : advanced;
        VADR entry = selected & mask;

        if (entry & (MVS_TRACE_ENTRY_SIZE - 1))
            ARCH_DEP( program_interrupt )( regs, PGM_SPECIFICATION_EXCEPTION );

        ARCH_DEP( mvs_trace_record )( record, inst[1], mark_addr, psw_addr,
                                       space, regs );

        /* Both operands are aligned and each lies in one key block.
           Resolve both write operands before changing either one. */
        BYTE *header_bytes = MADDRL( header, 4, space, regs,
                                    ACCTYPE_WRITE_SKP, regs->psw.pkey );
        BYTE *header_key = regs->dat.storkey;
        BYTE *entry_bytes = MADDRL( entry, sizeof(record), space, regs,
                                   ACCTYPE_WRITE_SKP, regs->psw.pkey );
        BYTE *entry_key = regs->dat.storkey;

        /* Interlock with a CPU that updates the header through CS. */
        U32 expected = CSWAP32( current );
        if (!cmpxchg4( &expected, CSWAP32( selected ), header_bytes ))
        {
            memcpy( entry_bytes, record, sizeof(record) );
            ARCH_DEP( or_storage_key_by_ptr )( header_key, STORKEY_REF | STORKEY_CHANGE );
            ARCH_DEP( or_storage_key_by_ptr )( entry_key, STORKEY_REF | STORKEY_CHANGE );
            ITIMER_UPDATE( header, 3, regs );
            ITIMER_UPDATE( entry, sizeof(record) - 1, regs );
            regs->psw.cc = wrap;
            break;
        }
    }
    RELEASE_MAINLOCK_UNCONDITIONAL( regs );
}

DEF_INST(trace_svc_interruption)
{
    ARCH_DEP( trace_mvs )( inst, regs );
}

DEF_INST(trace_program_interruption)
{
    ARCH_DEP( trace_mvs )( inst, regs );
}

DEF_INST(trace_initial_srb_dispatch)
{
    ARCH_DEP( trace_mvs )( inst, regs );
}

DEF_INST(trace_io_interruption)
{
    ARCH_DEP( trace_mvs )( inst, regs );
}

DEF_INST(trace_task_dispatch)
{
    ARCH_DEP( trace_mvs )( inst, regs );
}

DEF_INST(trace_svc_return)
{
    ARCH_DEP( trace_mvs )( inst, regs );
}
#endif /* S/370 MVS trace assists */


/*-------------------------------------------------------------------*/
/* B242       - Add FRR                                        [RRE] */
/*-------------------------------------------------------------------*/
DEF_INST( add_frr )
{
/*                          ADDFRR

        Add new Functional-Recovery-Routine Stack entry

   What little documentation that exists for this feature can be found
   on page 9 of IBM System/370 Assists for MVS, GA22-7079-1 (the text
   of which is copied verbatim further below), which can be found on
   Bitsavers at:

      * https://bitsavers.org/pdf/ibm/370/MVS/GA22-7079-1_IBM_System_370_Assists_for_MVS_2nd_ed_198110.pdf

   The rest of the documentation regarding how it works is found in the
   way MVS itself manages the FRR stack. The assist feature is part of
   the 3033 Extensions.

   r1 contains an entry value designating the type of FRR and action to
   take by this assist. r2 contains the address of the FRR to be added.
*/
/*                          ADDFRR

    "A new entry is added to the top of the current functional-
     recovery-routine (FRR) stack. The entry is initialized with
     values provided in general registers and with the PSW S bit
     (bit 16)."

    "Optionally, the contents of control registers 3 and 4 are
     saved in an entry in a separate table."

    "The general register designated by the r2 field provides the
     logical address of the FRR entry point."

    "Before instruction execution, the general register designated
     by the r1 field provides three bytes that are stored in the
     FRR entry and whose value determines if control registers 3
     and 4 are to be stored as well. When instruction execution is
     completed, the register designated by r1 contains the logical
     address of the six-word work area within the new, current
     FRR-stack entry."

    "Logical location 380 hex contains the logical address of the
     stack-table header. The stack-table header contains (1) a logical
     address which is 32 less than the address of the first dynamic
     entry in the stack table, (2) the logical address of the last
     entry in the stack table, and (3) the logical address of the
     current stack-table entry."

    "At an offset from the beginning of the stack-table header is
     found a table of stack-entry-extension entries. Optionally,
     the contents of control registers 3 and 4 are saved in an
     extension entry. One extension entry corresponds to each entry
     in the stack table. The offset to the table of extension entries,
     and the encoded length of an extension entry, are found in the
     word at logical location BA8 hex."

    Condition Code: The code remains unchanged.

    Program Exceptions:
    Access (storage operands)
    Operation (when the instruction is not installed)
    Privileged operation
    Specification
*/

int     r1, r2;
int     space;
VADR    mask, table, last, current, next, current_field;
U32     stride, flags, routine;
BYTE    entry[32] = { 0 };
BYTE    cr34[8];
VADR    extension = 0;
bool    save_extension;

    RRE( inst, regs, r1, r2 );
    PRIV_CHECK( regs );

    mask = ADDRESS_MAXWRAP( regs );
    space = ECMODE( &regs->psw ) && SECONDARY_SPACE_MODE( &regs->psw )
        ? USE_SECONDARY_SPACE : USE_PRIMARY_SPACE;
    table = ARCH_DEP( vfetch4 )( PSACSTK, space, regs ) & mask;
    FW_CHECK( table, regs );
    last = ARCH_DEP( vfetch4 )( (table + 4) & mask, space, regs ) & mask;
    stride = ARCH_DEP( vfetch4 )( (table + 8) & mask, space, regs );
    current_field = (table + 12) & mask;
    current = ARCH_DEP( vfetch4 )( current_field, space, regs ) & mask;
    FW_CHECK( current, regs );
    if (stride != sizeof(entry))
        ARCH_DEP( program_interrupt )( regs, PGM_SPECIFICATION_EXCEPTION );

    if (current > mask - stride || current + stride > last)
    {
        /* Lowcore contains the first recovery instruction, including after prefix relocation. */
        SET_PSW_IA_AND_MAYBE_IP( regs, PSALSFCC );
        return;
    }

    next = current + stride;
    flags = (regs->GR_L(r1) & 0x00FFFFBF)
          | (space == USE_SECONDARY_SPACE ? PSAXMODE : 0);
    save_extension = (flags & 0x0C) != 0; /* FULLXM or PRIMARY */
    routine = (regs->GR_L(r2) & mask & ~1U) | (flags != 0);
    STORE_FW( entry, routine );
    STORE_FW( entry + 4, flags );

    /* Resolve every operand before publishing any part of the push. */
    ARCH_DEP( validate_operand )( current_field, space, 3, ACCTYPE_WRITE_SKP, regs );
    ARCH_DEP( validate_operand )( next, space, sizeof(entry) - 1, ACCTYPE_WRITE_SKP, regs );
    if (save_extension)
    {
        /* Retain the existing toolkit's optional extension placement. Its descriptor
           layout is separate from the standard FRR stack entry (H-084). */
        VADR base = ARCH_DEP( vfetch4 )( table, space, regs ) & mask;
        extension = (table + ((next - base) >> 2) + 120) & mask;
        ARCH_DEP( vfetchc )( cr34, sizeof(cr34) - 1, PSAXMCR3, space, regs );
        ARCH_DEP( validate_operand )( extension, space, sizeof(cr34) - 1, ACCTYPE_WRITE_SKP, regs );
    }

    ARCH_DEP( vstorec )( entry, sizeof(entry) - 1, next, space, regs );
    if (save_extension)
        ARCH_DEP( vstorec )( cr34, sizeof(cr34) - 1, extension, space, regs );
    ARCH_DEP( vstore4 )( next, current_field, space, regs );
    regs->GR_L(r1) = (next + 8) & mask;
}


#if !defined(_GEN_ARCH)

#if defined(_ARCH_NUM_1)
 #define  _GEN_ARCH _ARCH_NUM_1
 #include "assist.c"
#endif

#if defined(_ARCH_NUM_2)
 #undef   _GEN_ARCH
 #define  _GEN_ARCH _ARCH_NUM_2
 #include "assist.c"
#endif

#endif /*!defined(_GEN_ARCH)*/
