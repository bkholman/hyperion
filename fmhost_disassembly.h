/* Copyright 2026 Dezota LLC. Released under the Q Public License of herclin.c.
 * Read-only stopped S/370 instruction window for the FrameMaestro Host frontend. */
#ifndef FMHOST_DISASSEMBLY_H
#define FMHOST_DISASSEMBLY_H

#define FMHOST_DISASSEMBLY_PREFIX "FMHOSTDIS1 "
#define FMHOST_DISASSEMBLY_LIMIT 12

typedef struct
{
    U32 address;
    size_t length;
    bool available;
    BYTE bytes[ 6 ];
}
FMHOST_INSTRUCTION_SAMPLE;

/* Return the bounded initialized main storage span after S/370 prefixing. */
static const BYTE* fmhost_s370_read_at_real( const REGS* regs, U32 real, size_t length )
{
    U32 absolute = APPLY_370_PREFIXING( real, regs->PX_370 );
    if (real > regs->mainlim || absolute > regs->mainlim ||
        length - 1 > regs->mainlim - absolute)
        return NULL;
    return regs->mainstor + absolute;
}

/* Match the S/370 instruction-space page table walk in dat.c on quiesced
 * storage. The normal table fetch updates guest storage keys even for panel
 * hardware access; here we read the tables and bytes without touching keys,
 * cached translations, exception state, or registers. */
static bool fmhost_s370_instruction_real( const REGS* regs, U32 address, U32* real )
{
    U32 std = regs->CR_L(1);
    U32 segment_size = regs->CR_L(0) & CR0_SEG_SIZE;
    U32 page_size = regs->CR_L(0) & CR0_PAGE_SIZE;
    bool large_segment = segment_size == CR0_SEG_SZ_1M;
    bool large_page = page_size == CR0_PAGE_SZ_4K;
    unsigned segment_bits = large_segment ? 20 : 16;
    unsigned page_bits = large_page ? 12 : 11;
    U32 segment_offset = address & ((1U << segment_bits) - 1);
    U32 page_offset = address & ((1U << page_bits) - 1);
    const BYTE* entry;
    U32 ste;
    U16 pte;

    if ((!large_segment && segment_size != CR0_SEG_SZ_64K) ||
        (!large_page && page_size != CR0_PAGE_SZ_2K))
        return false;
    if (!large_segment && ((address << 4) & STD_370_STL) > (std & STD_370_STL))
        return false;
    entry = fmhost_s370_read_at_real( regs, (std & STD_370_STO) + (address >> segment_bits) * 4, 4 );
    if (!entry)
        return false;
    ste = fetch_fw( entry );
    if ((ste & (SEGTAB_370_INVL | SEGTAB_370_RSV)) ||
        (segment_offset >> (large_segment ? 16 : 12)) > ((ste & SEGTAB_370_PTL) >> 28))
        return false;
    entry = fmhost_s370_read_at_real( regs, (ste & SEGTAB_370_PTO) + (segment_offset >> page_bits) * 2, 2 );
    if (!entry)
        return false;
    pte = fetch_hw( entry );
    if (pte & (large_page ? PAGETAB_INV_4K : PAGETAB_INV_2K | PAGETAB_RSV_2K))
        return false;

    /* The pinned S/370 build enables extended real addressing for 4K pages. */
    if (large_page)
        *real = (((U32) pte & PAGETAB_EA_4K) << 23) | (((U32) pte & PAGETAB_PFRA_4K) << 8) | page_offset;
    else
        *real = (((U32) pte & PAGETAB_PFRA_2K) << 8) | page_offset;
    return true;
}

static bool fmhost_s370_instruction_byte( const REGS* regs, bool dat, U32 address, BYTE* value )
{
    const BYTE* data;
    U32 real = address;
    if (dat && !fmhost_s370_instruction_real( regs, address, &real ))
        return false;
    data = fmhost_s370_read_at_real( regs, real, 1 );
    if (!data)
        return false;
    *value = *data;
    return true;
}

static bool fmhost_s370_instruction( const REGS* regs, bool dat, FMHOST_INSTRUCTION_SAMPLE* sample, U32 address )
{
    size_t offset;
    sample->address = address;
    memset( sample->bytes, 0, sizeof( sample->bytes ));
    if (!fmhost_s370_instruction_byte( regs, dat, address, &sample->bytes[0] ))
        return false;
    sample->length = ILC( sample->bytes[0] );
    for (offset = 1; offset < sample->length; ++offset)
    {
        U32 next = (address + (U32) offset) & AMASK24;
        if (!fmhost_s370_instruction_byte( regs, dat, next, &sample->bytes[offset] ))
            return false;
    }
    sample->available = s370_instruction_available( sample->bytes );
    return true;
}

static const char* fmhost_disassembly_snapshot( FMHOST_INSTRUCTION_SAMPLE* samples, size_t* count, const char** mode )
{
    FMHOST_STORAGE_GUARD guard;
    const char* result = fmhost_storage_begin( &guard, 0, 0 );
    REGS* regs;
    U32 address;
    bool dat;

    if (result)
        return result;
    regs = fmhost_exec_cpu();
    if (!regs || regs->sie_mode || regs->sie_active)
        result = "unsupported";
    else if (regs->checkstop || !regs->mainstor)
        result = "unavailable";
    else
    {
        QWORD psw;
        copy_psw( regs, psw );
        address = fetch_fw( psw + 4 ) & AMASK24;
        dat = ECMODE( &regs->psw ) && (regs->psw.sysmask & PSW_DATMODE);
        *mode = dat ? "virtual" : "real";

        if (!(address & 1))
        {
            while (*count < FMHOST_DISASSEMBLY_LIMIT &&
                   fmhost_s370_instruction( regs, dat, &samples[*count], address ))
            {
                address = (address + (U32) samples[*count].length) & AMASK24;
                ++*count;
            }
        }
        result = *count == FMHOST_DISASSEMBLY_LIMIT ? "ok" : *count ? "partial" : "inaccessible";
    }
    fmhost_storage_end( &guard );
    return result;
}

static void fmhost_disassembly_hex( char* encoded, const BYTE* bytes, size_t length )
{
    static const char digits[] = "0123456789ABCDEF";
    size_t index;
    for (index = 0; index < length; ++index)
    {
        encoded[ 2 * index ] = digits[ bytes[index] >> 4 ];
        encoded[ 2 * index + 1 ] = digits[ bytes[index] & 15 ];
    }
    encoded[ 2 * length ] = 0;
}

static bool fmhost_inspect_disassembly( const char* command )
{
    FMHOST_INSTRUCTION_SAMPLE samples[ FMHOST_DISASSEMBLY_LIMIT ];
    const char* token;
    const char* result;
    const char* mode = "-";
    size_t count = 0;
    size_t index;

    if (strncmp( command, FMHOST_DISASSEMBLY_PREFIX, sizeof( FMHOST_DISASSEMBLY_PREFIX ) - 1 ) != 0)
        return false;
    token = command + sizeof( FMHOST_DISASSEMBLY_PREFIX ) - 1;
    if (!fmhost_device_request_id( token ))
        return true;

    result = fmhost_disassembly_snapshot( samples, &count, &mode );
    for (index = 0; index < count; ++index)
    {
        char instruction[ 512 ]; /* Same native print buffer size as disasm_stor. */
        char encoded_text[ sizeof( instruction ) * 2 + 1 ];
        char encoded_bytes[ sizeof( samples[index].bytes ) * 2 + 1 ];
        char* end;
        if (samples[index].available)
        {
            PRINT_INST( ARCH_370_IDX, samples[index].bytes, instruction );
            /* The native format ends with a space-padded C function name. */
            end = strrchr( instruction, ' ' );
            while (end && end > instruction && end[-1] == ' ')
                --end;
            if (end)
                *end = 0;
        }
        else
            STRLCPY( instruction, "?????" );

        fmhost_disassembly_hex( encoded_text, (const BYTE*) instruction, strlen( instruction ));
        fmhost_disassembly_hex( encoded_bytes, samples[index].bytes, samples[index].length );
        fmhost_inspection_reply( FMHOST_DISASSEMBLY_PREFIX "%s ROW %06" PRIX32 " %s %s\n",
            token, samples[index].address, encoded_bytes, encoded_text );
    }
    fmhost_inspection_reply( FMHOST_DISASSEMBLY_PREFIX "%s END %s %s %02X\n", token, result, mode, (unsigned) count );
    return true;
}

#endif
