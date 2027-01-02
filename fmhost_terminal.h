/* Copyright (c) 2027 Dezota LLC. SPDX-License-Identifier: QPL-1.0
 * Initial 3270 sign-on observation. Retain no screen or input bytes.
 * Only the local supervisor can release a held terminal. */
#ifndef FMHOST_TERMINAL_H
#define FMHOST_TERMINAL_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { FM_TERM_FIRST = 0xc0, FM_TERM_COUNT = 7 };
enum { FM_TERM_OFF, FM_TERM_NEW, FM_TERM_LOGON, FM_TERM_ENTER, FM_TERM_PROMPT };
typedef struct {
    uint64_t binding;
    unsigned phase, queries;
    bool query, partial, iac, option;
} FM_TERM;

static inline bool fm_term_letter(uint8_t b)
{
    return (b >= 0xc1 && b <= 0xc9) || (b >= 0xd1 && b <= 0xd9) ||
           (b >= 0xe2 && b <= 0xe9) || b == 0x7b || b == 0x7c || b == 0x5b;
}

/* A single modified field at row 23 column 12 on the initial 80-column
   panel. Reject extra fields, options, reconnect and compound input. */
static inline bool fm_term_enter(const uint8_t* p, size_t n)
{
    if (n < 7 || n > 6 + 128 || p[0] != 0x7d || p[3] != 0x11 ||
        p[4] != 0x5b || p[5] != 0x6b || !fm_term_letter(p[6]))
        return false;
    /* The initial field spans 128 cells and can retain trailing spaces. */
    while (n > 7 && p[n-1] == 0x40) --n;
    if (n > 14) return false;
    for (size_t i = 7; i < n; ++i)
        if (!fm_term_letter(p[i]) && !(p[i] >= 0xf0 && p[i] <= 0xf9))
            return false;
    return true;
}

/* Accept one structured reply per observed Read Partition query. */
static inline bool fm_term_reply(const uint8_t* p, size_t n)
{
    if (n < 5 || n > 4096 || p[0] != 0x88) return false;
    for (size_t i = 1; i < n; )
    {
        if (n - i < 4 || p[i+2] != 0x81) return false;
        const size_t size = ((size_t)p[i] << 8) | p[i+1];
        if (size < 4 || size > n - i) return false;
        i += size;
    }
    return true;
}

/* Run before libtelnet, including on partial reads. A single byte ends
   eligibility after the prompt. Reject extra records and ambiguous IACs. */
static inline void fm_term_receive(FM_TERM* t, const uint8_t* p, size_t n)
{
    if (!t->phase || !n) return;
    if (t->phase == FM_TERM_PROMPT || (!t->query && t->phase != FM_TERM_LOGON))
    {
        t->phase = FM_TERM_OFF;
        return;
    }
    for (size_t i = 0; i < n; ++i)
    {
        if (t->option)
        {
            t->option = false;
            if (p[i] != 0 && p[i] != 3 && p[i] != 24 && p[i] != 25 && p[i] != 40)
            { t->phase = FM_TERM_OFF; return; }
        }
        else if (!t->iac)
        {
            if (p[i] == 0xff) t->iac = true;
            else t->partial = true;
        }
        else
        {
            t->iac = false;
            if (p[i] == 0xef && i + 1 == n && t->partial) t->partial = false;
            else if (p[i] == 0xff) t->partial = true;
            else if (!t->partial && !t->query && t->phase == FM_TERM_LOGON &&
                     p[i] >= 0xfb && p[i] <= 0xfe) t->option = true;
            else { t->phase = FM_TERM_OFF; return; }
        }
    }
}

static inline void fm_term_record(FM_TERM* t, const uint8_t* p, size_t n)
{
    if (!t->phase) return;
    if (t->partial || t->iac || t->option) t->phase = FM_TERM_OFF;
    else if (t->query && fm_term_reply(p, n)) t->query = false;
    else if (!t->query && t->phase == FM_TERM_LOGON && fm_term_enter(p, n))
        t->phase = FM_TERM_ENTER;
    else t->phase = FM_TERM_OFF;
}

/* Match fixed EBCDIC words in a single initial sign-on write. Skip
   complete 3270 orders before testing word boundaries. In particular,
   an address or field attribute can have the same byte as a letter.
   Keep only match progress. Never copy screen text or input. */
static inline bool fm_term_prompt(const uint8_t* p, size_t n)
{
    static const uint8_t words[] = {
        0xc5,0xd5,0xe3,0xc5,0xd9,0x40,0xc3,0xe4,0xd9,0xd9,0xc5,0xd5,0xe3,0x40,
        0xd7,0xc1,0xe2,0xe2,0xe6,0xd6,0xd9,0xc4,0x40,0xc6,0xd6,0xd9,0x40
    };
    size_t k = 0;
    bool boundary = true;
    for (size_t i = 0; i < n; )
    {
        uint8_t b = p[i++];
        size_t skip = 0;
        switch (b)
        {
        case 0x11: case 0x12: skip = 2; break;      /* SBA, EUA */
        case 0x1d: skip = 1; break;                 /* SF */
        case 0x29: case 0x2c:                      /* SFE, MF */
            if (i == n) return false;
            skip = 1 + 2 * (size_t)p[i];
            break;
        case 0x3c:                                 /* RA, optional GE */
            if (n-i < 3) return false;
            skip = p[i+2] == 0x08 ? 4 : 3;
            break;
        case 0x28:                                 /* SA has no width */
            if (n-i < 2) return false;
            i += 2;
            continue;
        case 0x13: continue;                       /* IC */
        case 0x08:                                 /* GE */
            if (i == n) return false;
            ++i;
            k = 0;
            boundary = false;
            continue;
        case 0x05: k = 0; boundary = true; continue; /* PT */
        }
        if (skip)
        {
            if (skip > n-i) return false;
            i += skip;
            k = 0;
            boundary = true;
            continue;
        }
        if (b == 0 || b == 0x40)
        {
            if (k < sizeof words && words[k] == 0x40) ++k;
            else if (k && words[k-1] != 0x40) k = 0;
            boundary = true;
            continue;
        }
        if (k == sizeof words && fm_term_letter(b)) return true;
        if (k && k < sizeof words && b == words[k]) ++k;
        else k = boundary && b == words[0] ? 1 : 0;
        boundary = false;
    }
    return false;
}

static inline void fm_term_write(FM_TERM* t, const uint8_t* p, size_t n, bool complete)
{
    static const uint8_t logon[] = {0xd3,0x96,0x87,0x96,0x95,0x40,0x7e,0x7e,0x7e,0x6e};
    if (!t->phase) return;
    if (!complete || n < 2 || t->partial || t->iac || t->option)
    {
        t->phase = FM_TERM_OFF;
        return;
    }
    if (p[0] == 0xf3)
    {
        if (n < 6 || t->phase == FM_TERM_PROMPT || t->query || t->queries >= 4 ||
            (((size_t)p[1] << 8) | p[2]) != n-1 || p[3] != 1 || p[4] != 0xff ||
            !((p[5] == 2 && n == 6) || (p[5] == 3 && n >= 7)))
            t->phase = FM_TERM_OFF;
        else { t->query = true; ++t->queries; }
        return;
    }
    if (p[0] != 0xf1 && p[0] != 0xf5 && p[0] != 0x7e) return;
    for (size_t i = 2; i + sizeof logon <= n; ++i)
        if (!memcmp(p+i, logon, sizeof logon))
        {
            t->phase = t->phase == FM_TERM_NEW ? FM_TERM_LOGON : FM_TERM_OFF;
            return;
        }
    if (t->phase == FM_TERM_ENTER && !t->query && fm_term_prompt(p+2, n-2))
        t->phase = FM_TERM_PROMPT;
}

/* Even generations admit only sockets whose accept began in that
   generation. Odd generations survive replacement of the device block. */
static inline bool fm_term_admit(uint64_t accepted, uint64_t current)
{
    return !(current & 1) && accepted == current;
}
#endif
