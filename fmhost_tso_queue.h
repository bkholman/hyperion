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
    /* Fixed terminal fields include the link slot, not its optional target. */
    uint32_t locations[14], tom_location, work_invalid;
} FM_Q_BINDING;

typedef struct {
    uint64_t start;
    uint32_t token, skipped;
    uint8_t account[8], unit[8];
    FM_Q_BINDING binding;
    uintptr_t storage;
    uint64_t last;
    uint32_t prefix, cr0, cr1;
    unsigned flags, bound_write, in_flight, checkpoint;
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
    FM_Q_POST_SEND=0, FM_Q_PUT=1, FM_Q_POLL, FM_Q_WAIT, FM_Q_DATA_SET, FM_Q_DATA_CLEAR,
    FM_Q_SCHEDULE, FM_Q_RUNNING, FM_Q_UNAVAILABLE, FM_Q_AVAILABLE,
    FM_Q_SCHED_TEST, FM_Q_QUEUE_TEST, FM_Q_AVAIL_TEST, FM_Q_FETCH_EMPTY,
    FM_Q_FETCH_PRESENT, FM_Q_SEND_PENDING, FM_Q_SEND_CLEAR, FM_Q_LOCK_TEST,
    FM_Q_NOWAIT_SET, FM_Q_NOWAIT_CLEAR, FM_Q_DEVICE, FM_Q_UNSCHEDULE, FM_Q_IDLE,
    FM_Q_SEND_OK, FM_Q_SEND_FAILED, FM_Q_CE_DE, FM_Q_UNIT_CHECK,
    FM_Q_POST_WRITE_END, FM_Q_PENDING_FELL, FM_Q_SCHEDULED_ROSE,
    FM_Q_UNAVAILABLE_FELL, FM_Q_RUNNING_ROSE
};

/* END codes 4 through 13 are the furthest initial validation reached.
 * A single bounded reason, never an address, candidate ID or per-task log.
 * Ignore earlier mismatches once a valid SVC binds. */
enum {
    FM_Q_NO_SVC=4, FM_Q_DAT, FM_Q_PSA, FM_Q_ASCB, FM_Q_TSB,
    FM_Q_BACKLINK, FM_Q_TERMINAL, FM_Q_EXTENSION, FM_Q_ACCOUNT, FM_Q_WORK,
    FM_Q_WORK_UNMAPPED=14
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
static inline int fm_q_account(uint8_t account[8],const char *user)
{
    if (!user || !user[0] || strlen(user)>8) return 0;
    memset(account,0x40,8);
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
        account[i]=(uint8_t)c;
    }
    return 1;
}
static inline int fm_q_authorized(FM_QUEUE *q,uint32_t token,uint64_t start,const char *user)
{
    uint8_t account[8];
    if (!fm_q_account(account,user)) return 0;
    fm_q_lock(q);
    int ok=token && start && token==q->window.token && start==q->window.start &&
        !memcmp(account,q->window.account,8);
    fm_q_unlock(q);
    return ok;
}
static inline int fm_q_arm(FM_QUEUE *q, unsigned unit, uint32_t token,
                            const char *user, uint64_t start)
{
    FM_Q_WINDOW w = {0};
    if (!start || !token || unit < 0xc0 || unit > 0xc6 || !fm_q_account(w.account,user)) return 0;
    w.start=start;
    w.stage=FM_Q_NO_SVC;
    w.token=token;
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
/* Only aligned, in-page reads of explicitly mapped metadata. */
static inline const uint8_t *fm_q_real(const FM_Q_MEMORY *m,uint32_t r,unsigned n)
{
    if (!m->mem || !n || (r&0xfff)+n>4096) return NULL;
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
static inline const uint8_t *fm_q_translate(const FM_Q_MEMORY *m,uint32_t v,unsigned n,
                                             unsigned *invalid)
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
    if (ste&0x0f000000u) return NULL;
    if (ste&1) {
        if (invalid) *invalid=1;
        return NULL;
    }
    if ((fmt ? page>>4 : page)>(ste>>28)) return NULL;
    p=fm_q_real(m,(ste&0xfffff8)+page*2,2);
    if (!p) return NULL;
    unsigned pte=(fm_q_byte(p)<<8)|fm_q_byte(p+1);
    if (pte&8) {
        if (invalid) *invalid=2;
        return NULL;
    }
    return fm_q_real(m,((pte&0xfff0u)<<8)|((pte&6u)<<23)|(v&4095),n);
}
static inline const uint8_t *fm_q_map(const FM_Q_MEMORY *m,uint32_t v,unsigned n)
{
    return fm_q_translate(m,v,n,NULL);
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
    /* Only the initial supervisor call can select an address space.
     * END never assumes the selected task still owns the current PSA. */
    b->ascb=w->binding.ascb;
    if (!b->ascb) {
        const uint8_t *psa=fm_q_real(m,0x224,4);
        if (!psa || !(b->ascb=fm_q_word(psa)&0xffffff)) return FM_Q_PSA;
    }
    const uint8_t *p=fm_q_map(m,b->ascb,4);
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
    /* Verify all identity fields and the work link before following it.
     * An invalid translation is distinct from a new link or frame. */
    const FM_Q_BINDING *bound=&w->binding;
    if (bound->ascb && (bound->tsb!=b->tsb || bound->ext!=b->ext ||
        bound->logon!=b->logon || bound->work!=b->work)) return FM_Q_WORK;
    const uint32_t identity[]={b->ascb,b->ascb+60,b->tsb,b->tsb+104,b->tsb+96,
        b->ascb+176,b->logon,b->ext+36,b->tsb+41,b->tsb+24};
    const uint32_t work[]={b->work+12,b->work+0x90,b->work+0xb6,b->work+0xc2};
    const unsigned first=sizeof identity/sizeof identity[0];
    for (unsigned i=0;i<first+sizeof work/sizeof work[0];++i) {
        unsigned invalid=0;
        int link=i==first;
        uint32_t field=i<first ? identity[i] : work[i-first];
        p=fm_q_translate(m,field,link ? 4 : 1,&invalid);
        if (!p) {
            /* Only the single page containing every work field may be
             * unavailable. Never use a previously translated frame. */
            if (link && invalid && bound->ascb && ((b->work+12)>>12)==((b->work+0xc2)>>12)) {
                b->work_invalid=invalid;
                return FM_Q_WORK_UNMAPPED;
            }
            return FM_Q_WORK;
        }
        b->locations[i]=(uint32_t)(p-m->mem);
        if (bound->ascb && bound->locations[i]!=b->locations[i]) return FM_Q_WORK;
        if (link) b->tom=fm_q_word(p)&0xffffff;
    }
    if (b->tom>0xffffff-729 || (bound->tom && b->tom && bound->tom!=b->tom)) return FM_Q_WORK;
    if (b->tom) {
        p=fm_q_map(m,b->tom+728,2);
        if (!p) return FM_Q_WORK;
        b->tom_location=(uint32_t)(p-m->mem);
    }
    return 0;
}

static inline void fm_q_record(FM_Q_WINDOW *w,unsigned kind,unsigned flags)
{
    if (w->count<FM_DELIVERY_LIMIT) w->events[w->count++]=(uint16_t)((kind<<11)|flags);
    else if (w->skipped<UINT32_MAX) ++w->skipped;
}
static inline int fm_q_live(FM_QUEUE *q,uint64_t now)
{
    if (!fm_q_active(q)) return 0;
    if (now<q->window.start || now-q->window.start>=FM_DELIVERY_NS) {
        fm_q_stop(q,2);
        return 0;
    }
    return 1;
}
static inline void fm_q_device(FM_QUEUE *q,uint32_t token,uint64_t start,uint64_t now)
{
    fm_q_lock(q);
    FM_Q_WINDOW *w=&q->window;
    if (token==w->token && start==w->start && fm_q_live(q,now)) {
        w->checkpoint=0;
        ++w->in_flight;
        w->bound_write=w->binding.ascb!=0;
        fm_q_record(w,FM_Q_DEVICE,0);
    }
    fm_q_unlock(q);
}

/* A manager can be installed or retired while the terminal remains
 * bound. A direct replacement of a live manager or its mapped operand
 * is not an observed retirement. Never follow that replacement. */
static inline int fm_q_same_terminal(const FM_Q_BINDING *a,const FM_Q_BINDING *b)
{
    if (a->ascb!=b->ascb || a->tsb!=b->tsb || a->ext!=b->ext ||
        a->work!=b->work || a->logon!=b->logon ||
        memcmp(a->locations,b->locations,sizeof a->locations)) return 0;
    return !a->tom || !b->tom || (a->tom==b->tom && a->tom_location==b->tom_location);
}

/* Resolve the entire chain on both sides of a read. The saved translation
 * context is usable only with the original storage and field mappings. */
static inline void fm_q_observe(FM_QUEUE *q,const FM_Q_MEMORY *m,unsigned kind,uint32_t addr,
                                unsigned offset)
{
    FM_Q_WINDOW *w=&q->window;
    FM_Q_BINDING b={0}, check={0};
    if (w->binding.ascb && ((uintptr_t)m->mem!=w->storage || m->last!=w->last ||
        ((m->cr0^w->cr0)&0x00f80000u))) { fm_q_stop(q,3); return; }
    unsigned failure=fm_q_resolve(m,w,&b);
    if (failure) {
        if (!w->binding.ascb && failure>w->stage) w->stage=failure;
        if (failure==FM_Q_WORK_UNMAPPED && kind==FM_Q_POST_WRITE_END &&
            w->checkpoint && !w->skipped && fm_q_resolve(m,w,&check)==failure &&
            !memcmp(&b,&check,sizeof b)) {
            fm_q_stop(q,FM_Q_WORK_UNMAPPED);
            return;
        }
        if (w->binding.ascb) fm_q_stop(q,3);
        return;
    }
    if (w->binding.ascb && !fm_q_same_terminal(&w->binding,&b)) { fm_q_stop(q,3); return; }
    if (!w->binding.ascb && (kind<FM_Q_PUT || kind>FM_Q_WAIT)) return;
    const uint8_t *f=fm_q_map(m,b.work+0x90,7), *io=fm_q_map(m,b.work+0xb6,1);
    const uint8_t *poll=fm_q_map(m,b.work+0xc2,1), *input=fm_q_map(m,b.tsb+41,1);
    const uint8_t *mode=fm_q_map(m,b.tsb+24,1);
    if (!f || !io || !poll || !input || !mode) { fm_q_stop(q,3); return; }
    unsigned a=fm_q_byte(f), d=fm_q_byte(f+3), e=fm_q_byte(f+6), g=fm_q_byte(io);
    unsigned flags=!!(d&64) | (!!(a&64)<<1) | (!!(a&32)<<2) | (!!(e&8)<<3) |
        (!!(d&32)<<4) | (!!(fm_q_byte(poll)&64)<<5) | (!!(g&32)<<6) | ((g&1)<<7) |
        (!!(fm_q_byte(input)&64)<<8) | (!!(fm_q_byte(mode)&2)<<9) | (!!(e&16)<<10);
    if (fm_q_resolve(m,w,&check) || memcmp(&b,&check,sizeof b)) { fm_q_stop(q,3); return; }
    /* Resolve twice before adopting any change. CR1 is a translation
     * designator, not task identity. Keep the last verified translation
     * for END even when the processor has since switched tasks. */
    if (!w->binding.ascb) {
        w->storage=(uintptr_t)m->mem;
        w->last=m->last;
        __atomic_store_n(&q->work,b.work,__ATOMIC_RELAXED);
    }
    w->binding=b;
    w->prefix=m->prefix;
    w->cr0=m->cr0;
    w->cr1=m->cr1;
    __atomic_store_n(&q->tom,b.tom,__ATOMIC_RELAXED);
    if (kind>FM_Q_WAIT && kind!=FM_Q_POST_WRITE_END) {
        if (offset==729) {
            if (!b.tom || addr!=b.tom+729) return;
            const uint8_t *op=fm_q_map(m,addr-1,2);
            if (!op || (uint32_t)(op-m->mem)!=b.tom_location || fm_q_byte(op)!=2) return;
        } else if (addr!=b.work+offset) return;
    }
    if (kind==FM_Q_POST_SEND) {
        /* Keep 23,25,0 adjacent. The checkpoint is independent of the
         * instruction-to-instruction and final transition comparisons. */
        fm_q_record(w,kind,flags);
        w->checkpoint=!w->skipped;
        return;
    }
    if (w->bound_write) {
        unsigned rose=flags & ~w->flags, fell=w->flags & ~flags;
        if (fell&64) fm_q_record(w,FM_Q_PENDING_FELL,flags);
        if (rose&2) fm_q_record(w,FM_Q_SCHEDULED_ROSE,flags);
        if (fell&4) fm_q_record(w,FM_Q_UNAVAILABLE_FELL,flags);
        if (rose&8) fm_q_record(w,FM_Q_RUNNING_ROSE,flags);
    }
    w->flags=flags;
    fm_q_record(w,kind,flags);
}

/* The console handler has assigned unit status. These markers do not
 * certify presentation of a channel interrupt or a VTAM callback. */
static inline void fm_q_complete(FM_QUEUE *q,uint32_t token,uint64_t start,int ok,
                                 const uint8_t *mem,uint64_t last,uint64_t now)
{
    fm_q_lock(q);
    FM_Q_WINDOW *w=&q->window;
    if (token==w->token && start==w->start && w->in_flight && fm_q_live(q,now)) {
        --w->in_flight;
        fm_q_record(w,ok ? FM_Q_SEND_OK : FM_Q_SEND_FAILED,0);
        fm_q_record(w,ok ? FM_Q_CE_DE : FM_Q_UNIT_CHECK,0);
        if (ok && w->bound_write && !w->in_flight) {
            FM_Q_MEMORY m={mem,last,w->prefix,w->cr0,w->cr1};
            fm_q_observe(q,&m,FM_Q_POST_SEND,0,0);
        }
    }
    fm_q_unlock(q);
}

static inline void fm_q_sample(FM_QUEUE *q,const FM_Q_MEMORY *m,unsigned kind,uint32_t addr,
                               unsigned offset,uint64_t now)
{
    fm_q_lock(q);
    FM_Q_WINDOW *w=&q->window;
    if (!fm_q_live(q,now)) goto done;
    if (w->binding.ascb) {
        const uint8_t *psa=fm_q_real(m,0x224,4);
        if (!psa) { fm_q_stop(q,3); goto done; }
        if ((fm_q_word(psa)&0xffffff)!=w->binding.ascb) {
            /* A supervisor may operate on the shared manager field while
             * another ASCB is current. Require the identical physical byte.
             * No foreign service call or unrelated alias can select a task. */
            if (kind<=FM_Q_WAIT || !w->bound_write || (uintptr_t)m->mem!=w->storage ||
                m->last!=w->last) goto done;
            FM_Q_MEMORY bound={m->mem,w->last,w->prefix,w->cr0,w->cr1};
            const uint8_t *target=fm_q_map(m,addr,1);
            if (target && target==fm_q_map(&bound,addr,1))
                fm_q_observe(q,&bound,kind,addr,offset);
            goto done;
        }
    }
    fm_q_observe(q,m,kind,addr,offset);
done:
    fm_q_unlock(q);
}

/* Caller holds the configuration and device locks. Only current storage
 * supplied by the caller may be dereferenced. Repeat END is idempotent. */
static inline FM_Q_WINDOW fm_q_finish(FM_QUEUE *q,uint32_t token,uint64_t start,unsigned ended,
                                      const uint8_t *mem,uint64_t last,uint64_t now)
{
    FM_Q_WINDOW result={0};
    fm_q_lock(q);
    FM_Q_WINDOW *w=&q->window;
    if (token && w->token==token && w->start==start) {
        if (!w->ended && fm_q_live(q,now)) {
            if (ended==1 && w->bound_write && !w->in_flight) {
                FM_Q_MEMORY m={mem,last,w->prefix,w->cr0,w->cr1};
                fm_q_observe(q,&m,FM_Q_POST_WRITE_END,0,0);
            }
            if (!w->ended) fm_q_stop(q,ended);
        }
        result=*w;
        if (result.ended==1 && !result.binding.ascb && !result.skipped)
            result.ended=result.stage;
    }
    fm_q_unlock(q);
    return result;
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
    FM_Q_MEMORY m={mem,last,prefix,cr0,cr1};
    if (op==0x95) {
        unsigned kind=fm_q_event(op,off,mask,value);
        if (kind) fm_q_sample(q,&m,kind,addr,off,fm_delivery_now());
        return;
    }
    if (off!=0x90 && off!=0x93 && off!=0x96 && off!=0xb6 && off!=0xc2) return;
    /* Compound SI operations affect multiple flags. Retain the original
     * event vocabulary and emit only the monitored bits in the operand. */
    unsigned bits=(op==0x94 ? ~mask : mask)&0x68;
    for (unsigned bit=64;bit>=8 && bits;bit>>=1) {
        if (!(bits&bit)) continue;
        bits&=~bit;
        unsigned kind=fm_q_event(op,off,op==0x94 ? 255^bit : bit,value);
        if (kind) fm_q_sample(q,&m,kind,addr,off,fm_delivery_now());
    }
}
#endif
