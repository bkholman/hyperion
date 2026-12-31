/* MainOS S/370 TSO/VTAM observation. Private, bounded supervisor metadata.
 * Never fetch terminal buffers, identities for output, or arbitrary guest
 * addresses supplied by a caller. Do not touch DAT, keys, TLB or PSW state.
 * Mapping references: IHAPSA, IHAASCB, IKJTSB, IKTTSBX, IKTTVWA, IKTOPARM
 * and USERMOD.ZP60009(IKT3270O,IKTVTGET). Offsets below are in bytes.
 */
#ifndef FMHOST_TSO_QUEUE_H
#define FMHOST_TSO_QUEUE_H
#include "fmhost_delivery.h"

typedef struct {
    const uint8_t *mem;
    uint64_t last;
    uint32_t prefix, cr0, cr1;
} FM_Q_MEMORY;

typedef struct {
    uint32_t ascb, tsb, ext, work, tom, logon;
} FM_Q_BINDING;

typedef struct {
    uint64_t start;
    uint32_t token, skipped;
    uint8_t account[8], unit[8];
    FM_Q_BINDING binding;
    unsigned count, ended, stage;
    uint16_t events[FM_DELIVERY_LIMIT];
} FM_Q_WINDOW;

typedef struct {
    /* Zero initialized in SYSBLK. One window per machine. No allocation,
     * device locks, callbacks or guest writes on the processor path. */
    unsigned gate, active, work, tom;
    FM_Q_WINDOW window;
} FM_QUEUE;

enum {
    FM_Q_PUT=1, FM_Q_POLL, FM_Q_WAIT, FM_Q_DATA_SET, FM_Q_DATA_CLEAR,
    FM_Q_SCHEDULE, FM_Q_RUNNING, FM_Q_UNAVAILABLE, FM_Q_AVAILABLE,
    FM_Q_SCHED_TEST, FM_Q_QUEUE_TEST, FM_Q_AVAIL_TEST, FM_Q_FETCH_EMPTY,
    FM_Q_FETCH_PRESENT, FM_Q_SEND_PENDING, FM_Q_SEND_CLEAR, FM_Q_LOCK_TEST,
    FM_Q_NOWAIT_SET, FM_Q_NOWAIT_CLEAR, FM_Q_DEVICE, FM_Q_UNSCHEDULE, FM_Q_IDLE
};

/* END codes 4 onward are the furthest initial validation reached.
 * A single bounded reason, never an address, candidate ID or per-task log.
 * Ignore earlier mismatches once a valid SVC binds. */
enum {
    FM_Q_NO_SVC=4, FM_Q_DAT, FM_Q_PSA, FM_Q_ASCB, FM_Q_TSB,
    FM_Q_BACKLINK, FM_Q_TERMINAL, FM_Q_EXTENSION, FM_Q_ACCOUNT, FM_Q_WORK
};

static inline void fm_q_lock(FM_QUEUE *q)
{
    while (__atomic_exchange_n(&q->gate, 1, __ATOMIC_ACQUIRE)) {}
}
static inline void fm_q_unlock(FM_QUEUE *q)
{
    __atomic_store_n(&q->gate, 0, __ATOMIC_RELEASE);
}
static inline int fm_q_active(FM_QUEUE *q)
{
    return __atomic_load_n(&q->active, __ATOMIC_RELAXED) != 0;
}
static inline void fm_q_stop(FM_QUEUE *q, unsigned reason)
{
    __atomic_store_n(&q->active, 0, __ATOMIC_RELAXED);
    q->window.ended = reason;
}
static inline int fm_q_arm(FM_QUEUE *q, unsigned unit, uint32_t token,
                            const char *user, uint64_t start)
{
    if (!start || !token || unit < 0xc0 || unit > 0xc6 || !user[0] || strlen(user)>8) return 0;
    FM_Q_WINDOW w = {0};
    w.start=start;
    w.stage=FM_Q_NO_SVC;
    w.token=token;
    memset(w.account,0x40,8);
    for (unsigned i=0; user[i]; i++) {
        unsigned c=(unsigned char)user[i];
        if (c>='A' && c<='I') c=c-'A'+0xc1;
        else if (c>='J' && c<='R') c=c-'J'+0xd1;
        else if (c>='S' && c<='Z') c=c-'S'+0xe2;
        else if (c>='0' && c<='9' && i) c=c-'0'+0xf0;
        else if (c=='@') c=0x7c;
        else if (c=='#') c=0x7b;
        else if (c=='$') c=0x5b;
        else return 0;
        w.account[i]=(uint8_t)c;
    }
    const uint8_t name[8]={0xc3,0xe4,0xe4,0xf0,0xc3,(uint8_t)(0xf0+(unit&15)),0x40,0x40};
    memcpy(w.unit,name,8);
    fm_q_lock(q);
    int ok=!fm_q_active(q) || (start>=q->window.start && start-q->window.start>=FM_DELIVERY_NS);
    if (ok) {
        q->window=w;
        __atomic_store_n(&q->work,0,__ATOMIC_RELAXED);
        __atomic_store_n(&q->tom,0,__ATOMIC_RELAXED);
        __atomic_store_n(&q->active,1,__ATOMIC_RELAXED);
    }
    fm_q_unlock(q);
    return ok;
}
static inline void fm_q_disconnect(FM_QUEUE *q, uint32_t token)
{
    if (!token) return;
    fm_q_lock(q);
    if (q->window.token==token) {
        fm_q_stop(q,3);
        memset(&q->window,0,sizeof q->window);
    }
    fm_q_unlock(q);
}
static inline FM_Q_WINDOW fm_q_finish(FM_QUEUE *q,uint32_t token,uint64_t start,unsigned ended)
{
    FM_Q_WINDOW result={0};
    fm_q_lock(q);
    if (token && q->window.token==token && q->window.start==start) {
        if (!q->window.ended) fm_q_stop(q,ended);
        result=q->window;
        if (result.ended==1 && !result.binding.ascb && !result.skipped)
            result.ended=result.stage;
    }
    fm_q_unlock(q);
    return result;
}

/* Only aligned, in-page reads of explicitly mapped metadata. */
static inline const uint8_t *fm_q_real(const FM_Q_MEMORY *m,uint32_t r,unsigned n)
{
    if (!n || (r&0xfff)+n>4096) return NULL;
    if ((r&~4095u)==0 || (r&~4095u)==m->prefix) r^=m->prefix;
    if (r>m->last || n-1>m->last-r) return NULL;
    return m->mem+r;
}
static inline unsigned fm_q_byte(const uint8_t *p)
{
    return __atomic_load_n(p,__ATOMIC_RELAXED);
}
static inline uint32_t fm_q_word(const uint8_t *p)
{
    return (fm_q_byte(p)<<24)|(fm_q_byte(p+1)<<16)|(fm_q_byte(p+2)<<8)|fm_q_byte(p+3);
}
static inline const uint8_t *fm_q_map(const FM_Q_MEMORY *m,uint32_t v,unsigned n)
{
    /* S/370 DAT, 4K pages, 64K or 1M segments. See dat.c. */
    unsigned fmt=m->cr0&0x00380000u;
    if ((m->cr0&0x00c00000u)!=0x00800000u || (fmt && fmt!=0x00100000u)
        || v>0xffffff || (!fmt && (v>>20)>(m->cr1>>24))) return NULL;
    unsigned seg=v>>(fmt ? 20 : 16);
    const uint8_t *p=fm_q_real(m,(m->cr1&0xffffc0)+4*seg,4);
    if (!p) return NULL;
    uint32_t ste=fm_q_word(p);
    unsigned page=(v>>12)&(fmt ? 255 : 15);
    if ((ste&0x0f000001u) || (fmt ? page>>4 : page)>(ste>>28)) return NULL;
    p=fm_q_real(m,(ste&0xfffff8)+page*2,2);
    if (!p) return NULL;
    unsigned pte=(fm_q_byte(p)<<8)|fm_q_byte(p+1);
    if (pte&8) return NULL;
    return fm_q_real(m,((pte&0xfff0u)<<8)|((pte&6u)<<23)|(v&4095),n);
}
static inline uint32_t fm_q_pointer(const FM_Q_MEMORY *m,uint32_t v)
{
    const uint8_t *p=fm_q_map(m,v,4);
    return p ? fm_q_word(p)&0xffffff : 0;
}
static inline int fm_q_matches(const FM_Q_MEMORY *m,uint32_t v,const uint8_t expected[8])
{
    const uint8_t *p=fm_q_map(m,v,8);
    if (!p) return 0;
    for (int i=0;i<8;i++) if (fm_q_byte(p+i)!=expected[i]) return 0;
    return 1;
}
static inline unsigned fm_q_resolve(const FM_Q_MEMORY *m,const FM_Q_WINDOW *w,FM_Q_BINDING *b)
{
    unsigned fmt=m->cr0&0x00380000u;
    if ((m->cr0&0x00c00000u)!=0x00800000u || (fmt && fmt!=0x00100000u)) return FM_Q_DAT;
    const uint8_t *p=fm_q_real(m,0x224,4); /* PSAAOLD */
    if (!p || !(b->ascb=fm_q_word(p)&0xffffff)) return FM_Q_PSA;
    p=fm_q_map(m,b->ascb,4);
    if (!p || fm_q_word(p)!=0xc1e2c3c2u) return FM_Q_ASCB;
    b->tsb=fm_q_pointer(m,b->ascb+60);
    if (!b->tsb) return FM_Q_TSB;
    if (fm_q_pointer(m,b->tsb)!=b->ascb) return FM_Q_BACKLINK;
    if (!fm_q_matches(m,b->tsb+104,w->unit)) return FM_Q_TERMINAL;
    b->ext=fm_q_pointer(m,b->tsb+96);
    if (!b->ext) return FM_Q_EXTENSION;
    /* The runtime supplies the exact JES TSU job name from $HASP373.
     * IHAASCB ASCBJBNS is the START/MOUNT/LOGON name. TSBXUID is
     * transport metadata and is not a reliable copy of the JES name.
     * Require the full eight bytes on the same ASCB as the matched TSB. */
    b->logon=fm_q_pointer(m,b->ascb+176);
    if (!b->logon || !fm_q_matches(m,b->logon,w->account)) return FM_Q_ACCOUNT;
    b->work=fm_q_pointer(m,b->ext+36);
    if (!b->work || b->work>0xffff00 || (b->work&3)) return FM_Q_WORK;
    b->tom=fm_q_pointer(m,b->work+12);
    return 0;
}

static inline void fm_q_record(FM_Q_WINDOW *w,unsigned kind,unsigned flags)
{
    if (w->count<FM_DELIVERY_LIMIT) w->events[w->count++]=(uint16_t)((kind<<11)|flags);
    else if (w->skipped<UINT32_MAX) ++w->skipped;
}
static inline void fm_q_device(FM_QUEUE *q,uint32_t token,uint64_t start)
{
    fm_q_lock(q);
    if (fm_q_active(q) && token==q->window.token && start==q->window.start)
        fm_q_record(&q->window,FM_Q_DEVICE,0);
    fm_q_unlock(q);
}

/* An operation on another address space must not contribute. After a
 * successful bind an identity change in this ASCB invalidates the sample. */
static inline void fm_q_sample(FM_QUEUE *q,const FM_Q_MEMORY *m,unsigned kind,uint32_t addr,
                               unsigned offset,uint64_t now)
{
    fm_q_lock(q);
    FM_Q_WINDOW *w=&q->window;
    if (!fm_q_active(q) || now<w->start) goto done;
    if (now-w->start>=FM_DELIVERY_NS) { fm_q_stop(q,2); goto done; }
    const uint8_t *psa=fm_q_real(m,0x224,4);
    if (w->binding.ascb && (!psa || (fm_q_word(psa)&0xffffff)!=w->binding.ascb)) goto done;
    FM_Q_BINDING b={0};
    unsigned failure=fm_q_resolve(m,w,&b);
    if (failure) {
        if (!w->binding.ascb && failure>w->stage) w->stage=failure;
        if (w->binding.ascb) fm_q_stop(q,3);
        goto done;
    }
    if (w->binding.ascb && (b.work!=w->binding.work || b.tsb!=w->binding.tsb ||
                            b.ext!=w->binding.ext || b.logon!=w->binding.logon)) { fm_q_stop(q,3); goto done; }
    if (kind>FM_Q_WAIT) {
        if (!w->binding.ascb) goto done;
        if (offset==729) {
            if (!b.tom || addr!=b.tom+729) goto done;
            const uint8_t *op=fm_q_map(m,addr-1,1);
            if (!op || fm_q_byte(op)!=2) goto done;
        } else if (addr!=b.work+offset) goto done;
    }
    w->binding=b;
    __atomic_store_n(&q->work,b.work,__ATOMIC_RELAXED);
    __atomic_store_n(&q->tom,b.tom,__ATOMIC_RELAXED);
    const uint8_t *f=fm_q_map(m,b.work+0x90,7), *io=fm_q_map(m,b.work+0xb6,1);
    const uint8_t *poll=fm_q_map(m,b.work+0xc2,1), *input=fm_q_map(m,b.tsb+41,1);
    const uint8_t *mode=fm_q_map(m,b.tsb+24,1);
    if (!f || !io || !poll || !input || !mode) { fm_q_stop(q,3); goto done; }
    unsigned a=fm_q_byte(f), d=fm_q_byte(f+3), e=fm_q_byte(f+6), g=fm_q_byte(io);
    unsigned flags=!!(d&64) | (!!(a&64)<<1) | (!!(a&32)<<2) | (!!(e&8)<<3) |
        (!!(d&32)<<4) | (!!(fm_q_byte(poll)&64)<<5) | (!!(g&32)<<6) | ((g&1)<<7) |
        (!!(fm_q_byte(input)&64)<<8) | (!!(fm_q_byte(mode)&2)<<9) | (!!(e&16)<<10);
    fm_q_record(w,kind,flags);
done:
    fm_q_unlock(q);
}

/* SI instructions at the mapped flag fields. Test events witness an
 * actual guest test, not which path the caller took after the test. */
static inline unsigned fm_q_event(unsigned op,unsigned off,unsigned mask,unsigned value)
{
    if (op==0x95 && off==729 && mask==3)
        return value==3 ? FM_Q_FETCH_EMPTY : FM_Q_FETCH_PRESENT;
    if (op==0x91) {
        if (off==0x90 && mask==64) return FM_Q_SCHED_TEST;
        if (off==0x90 && mask==32) return FM_Q_AVAIL_TEST;
        if (off==0x93 && mask==64) return FM_Q_QUEUE_TEST;
        if (off==0x93 && mask==32) return FM_Q_LOCK_TEST;
        return 0;
    }
    int set=op==0x96;
    if (!set && op!=0x94) return 0;
    if (!set) mask^=255;
    if (off==0x93 && mask==64) return set ? FM_Q_DATA_SET : FM_Q_DATA_CLEAR;
    if (off==0x90 && mask==64) return set ? FM_Q_SCHEDULE : FM_Q_UNSCHEDULE;
    if (off==0x90 && mask==32) return set ? FM_Q_UNAVAILABLE : FM_Q_AVAILABLE;
    if (off==0x96 && mask==8) return set ? FM_Q_RUNNING : FM_Q_IDLE;
    if (off==0xb6 && mask==32) return set ? FM_Q_SEND_PENDING : FM_Q_SEND_CLEAR;
    if (off==0xc2 && mask==64) return set ? FM_Q_NOWAIT_SET : FM_Q_NOWAIT_CLEAR;
    return 0;
}
static inline unsigned fm_q_svc(uint32_t r0,uint32_t r1)
{
    /* Extended output uses R0 bit 0. Basic TGET uses the high byte of R1. */
    return (r0&0x80000000u) || !(r1&0x80000000u) ? FM_Q_PUT :
        (r1&0x10000000u) ? FM_Q_POLL : FM_Q_WAIT;
}

static inline void fm_q_instruction(FM_QUEUE *q,const uint8_t *mem,uint64_t last,uint32_t prefix,
                                    uint32_t cr0,uint32_t cr1,uint32_t addr,unsigned op,
                                    unsigned mask,unsigned value)
{
    unsigned base=__atomic_load_n(&q->work,__ATOMIC_RELAXED);
    if (!base) return;
    if (op==0x95) {
        base=__atomic_load_n(&q->tom,__ATOMIC_RELAXED);
        if (!base || addr!=base+729) return;
    }
    unsigned off=addr-base;
    unsigned kind=fm_q_event(op,off,mask,value);
    if (!kind) return;
    FM_Q_MEMORY m={mem,last,prefix,cr0,cr1};
    fm_q_sample(q,&m,kind,addr,off,fm_delivery_now());
}
#endif
