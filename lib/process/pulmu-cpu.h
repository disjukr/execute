/* SPDX-License-Identifier: MIT */
/* Adapter between the Windows process context and the independent
 * Pulmu frame. Each execution CPU owns one frame for the entire call. */
/* Hashes collide safely. All aliases of a physical page use the same
 * cache line. The CPU orders split accesses by increasing stripe index. */
enum { PULMU_STRIPES = 256 };
static _Alignas(64) uint64_t pulmu_memory_locks[PULMU_STRIPES][8];

/* Wine's Wasm atomics are naturally aligned and cannot straddle pages.
 * Use the same translated host pointer and hash as the CPU. */
static uint64_t *pulmu_atomic_word(uintptr_t host)
{
    unsigned stripe=(unsigned)((host>>12)^(host>>20)) & (PULMU_STRIPES-1);
    return &pulmu_memory_locks[stripe][0];
}

/* Keep the generation protocol identical to the Wasm emitter. A reader
 * can use an even, non-saturated generation to validate one scalar read. */
static void pulmu_acquire_stripe(uint64_t *word)
{
    while ((__atomic_load_n(word,__ATOMIC_RELAXED)&1) ||
           (__atomic_fetch_or(word,1,__ATOMIC_ACQUIRE)&1)) {}
}

static void pulmu_release_stripe(uint64_t *word)
{
    uint64_t next=__atomic_load_n(word,__ATOMIC_RELAXED)+1;
    __atomic_store_n(word,next ? next : UINT64_MAX-1,__ATOMIC_RELEASE);
}

void pulmu_lock_word(uintptr_t host)
{
    pulmu_acquire_stripe(pulmu_atomic_word(host));
}

void pulmu_unlock_word(uintptr_t host)
{
    pulmu_release_stripe(pulmu_atomic_word(host));
}

/* The generic 128-bit service can touch a separate expected-value buffer. */
void lock_guest_atomic(void)
{
    /* Use the same ordering as split guest operations. */
    for (unsigned i=0;i<PULMU_STRIPES;++i)
        pulmu_acquire_stripe(&pulmu_memory_locks[i][0]);
}
void unlock_guest_atomic(void)
{
    for (unsigned i=PULMU_STRIPES;i;--i)
        pulmu_release_stripe(&pulmu_memory_locks[i-1][0]);
}

/* Freestanding C calls left by the process and Wine objects. */
void *memcpy(void *dst,const void *src,size_t size)
{
    return __builtin_memcpy(dst,src,size);
}
int memcmp(const void *left,const void *right,size_t size)
{
    const unsigned char *a=left,*b=right;
    for (size_t i=0;i<size;++i) if (a[i]!=b[i]) return (int)a[i]-(int)b[i];
    return 0;
}

extern void pulmu_code_changed(void);

EXPORT("pulmuTagOffset") unsigned pulmu_tag_offset(void)
{
    _Static_assert(__builtin_offsetof(struct guest_thread,page_hosts)==__builtin_offsetof(struct guest_thread,page_tags)+512 &&
                   __builtin_offsetof(struct guest_thread,page_locks)==__builtin_offsetof(struct guest_thread,page_tags)+1024,
                   "memory adapter expects parallel tag, host and stripe arrays");
    return __builtin_offsetof(struct guest_thread,page_tags)-__builtin_offsetof(struct guest_thread,context.frame);
}

EXPORT("pulmuPage") uint64_t pulmu_page(uint64_t va,unsigned access)
{
    /* Keep private data translations across calls and returns between
     * generated regions. Check read and write permissions independently.
     * Never cache a fault, section lease or executable write notification. */
    struct guest_thread *thread=active;
    process_cpu *cpu=thread ? thread->executing : NULL;
    const uint64_t tag=(va&~(uint64_t)(PAGE-1))|access;
    /* Both permissions share one slot. A hit still needs the complete
     * page number and the bit for this specific access. */
    const unsigned slot=(unsigned)((va>>12)^(va>>18))&63;
    const int cache=cpu && (access==READ || access==WRITE);
    if (cache && (thread->page_tags[slot]&(tag|~UINT64_C(3)))==tag)
        return thread->page_hosts[slot];
    const uint64_t translation=pulmu_page_lookup(va,access);
    if (translation==UINT64_MAX) return translation;
    const uint64_t host=translation&~(uint64_t)(PAGE-1);
    if (cache && (translation&access)) {
        /* Never infer one right from another. Both bits come from the
         * same current page table entry, including its write-watch state. */
        thread->page_hosts[slot]=host;
        thread->page_locks[slot]=(uintptr_t)pulmu_atomic_word(host);
        thread->page_tags[slot]=(tag&~UINT64_C(3))|(translation&(READ|WRITE));
    }
    if (translation&PULMU_SECTION) {
        /* Section mappings require a broker lease on every invocation. */
        cpu->section_open=1;
        section_access(host>>12,access==WRITE ? SECTION_WRITE : SECTION_READ);
        if (access==EXEC) cpu->section_code=1;
    }
    if (access==WRITE && (translation&PULMU_CODE)) {
        pulmu_code_changed();
        return host | 1;
    }
    return host;
}

/* Private executable translations follow the same mapping lease and
 * flushes as the data cache. Never cache a section, a failed lookup or
 * any instruction bytes. Outside the CPU lease always do a fresh walk. */
static uint64_t leaf_page(process_cpu *cpu, unsigned slot, uint64_t pc)
{
    const uint64_t tag=(pc&~(uint64_t)(PAGE-1))|EXEC;
    if (cpu && cpu->leaf_tags[slot]==tag) return cpu->leaf_hosts[slot];
    const uint64_t translation=pulmu_page_lookup(pc,EXEC);
    if (translation==UINT64_MAX || (translation&PULMU_SECTION)) return UINT64_MAX;
    const uint64_t host=translation&~(uint64_t)(PAGE-1);
    if (cpu) {
        cpu->leaf_tags[slot]=tag;
        cpu->leaf_hosts[slot]=host;
    }
    return host;
}

/* A loader hint only identifies a candidate. Check both private executable
 * mappings and the complete relocated sequence on every entry, including
 * linked calls which do not go through the JavaScript dispatcher. */
EXPORT("pulmuLeafTarget") uint64_t pulmu_leaf_target(uint64_t pc)
{
    const uint64_t hint=__atomic_load_n(&builtin_leaves.slots[builtin_leaf_index(pc)],__ATOMIC_ACQUIRE);
    if (!hint || (hint&UINT64_C(0xffffffffffff))!=pc) return 0;
    const uint64_t page=__atomic_load_n(&builtin_leaves.gates,__ATOMIC_ACQUIRE);
    if (!page) return 0;
    const uint64_t gate=page+(hint>>48);
    process_cpu *cpu=active ? active->executing : NULL;
    const uint64_t code=leaf_page(cpu,0,pc);
    if (code==UINT64_MAX) return 0;
    const unsigned char *stub=(const unsigned char *)(uintptr_t)(code+(pc&(PAGE-1)));
    uint64_t target;
    __builtin_memcpy(&target,stub+2,sizeof(target));
    if (stub[0]!=0x48 || stub[1]!=0xb8 || target!=gate ||
        stub[10]!=0xff || stub[11]!=0xe0) return 0;
    const uint64_t service=leaf_page(cpu,1,gate);
    if (service==UINT64_MAX) return 0;
    const unsigned char *pair=(const unsigned char *)(uintptr_t)(service+(gate&(PAGE-1)));
    return pair[0]==0xcc && pair[1]==0xc3 ? gate : 0;
}

/* Same typed entry as a generated Wasm block. Dispatch the service after
 * releasing the CPU. A short quantum can end after either
 * MOV RAX,imm64 or JMP RAX, exactly as in the interpreter. */
EXPORT("pulmuLeaf") uint64_t pulmu_leaf(uint64_t *f, uint64_t base_pc,
                                       uint64_t a, uint64_t b, uint64_t budget)
{
    (void)base_pc; (void)a; (void)b;
    const uint64_t gate=pulmu_leaf_target(f[16]);
    if (!gate) {
        f[124]=9; /* CODE_CHANGED. Refetch without retiring the entry. */
        return 0;
    }
    if (!budget) return 0;
    f[0]=gate;
    if (budget<3) {
        f[16]=budget==1 ? f[16]+10 : gate;
        f[124]=0;
        return budget;
    }
    f[16]=gate+1;
    f[124]=11; /* INT3 */
    builtin_leaf_hit();
    return 3;
}

__attribute__((import_module("browser"),import_name("pulmuRun")))
extern uint64_t run_pulmu_cpu(uint64_t *frame,uint64_t budget,unsigned compat,unsigned sole_thread,
                              uint64_t advanced,uint64_t epoch);
__attribute__((import_module("thread"),import_name("chainPulmu")))
extern uint64_t chain_pulmu(unsigned mode,uint64_t *frame,uint64_t budget,uint64_t epoch,uint64_t pc);
extern uint64_t pulmu_epoch(void);

/* A service may change the stack, page permissions and code before
 * resuming at its RET. Use only current, private translations after
 * reacquiring the mapping lease. Leave every miss to normal execution. */
static int pulmu_gate_return(struct guest_thread *thread, process_cpu *cpu, process_regs *r)
{
    const uint64_t pc=r->rip, sp=r->gpr[4];
    if (!(pc&1) || (pc&~(uint64_t)(PAGE-1))!=gates || r->is_compat ||
        (r->other_flags&0x40100) || sp>=VA_LIMIT || (sp&7)) return 0;
    if (cpu->leaf_tags[1]!=(gates|EXEC) ||
        *(const unsigned char *)(uintptr_t)(cpu->leaf_hosts[1]+(pc&(PAGE-1)))!=0xc3) return 0;
    const unsigned slot=(unsigned)((sp>>12)^(sp>>18))&63;
    const uint64_t tag=(sp&~(uint64_t)(PAGE-1))|READ;
    if ((thread->page_tags[slot]&~(uint64_t)WRITE)!=tag) return 0;
    const uint64_t *lock=(const uint64_t *)(uintptr_t)thread->page_locks[slot];
    const uint64_t stamp=__atomic_load_n(lock,__ATOMIC_ACQUIRE);
    if ((stamp&1) || stamp==UINT64_MAX-1) return 0;
    const uintptr_t host=thread->page_hosts[slot]+(sp&(PAGE-1));
    const uint64_t target=__atomic_load_n((const uint64_t *)host,__ATOMIC_ACQUIRE);
    if (target>=VA_LIMIT || __atomic_load_n(lock,__ATOMIC_ACQUIRE)!=stamp) return 0;
    r->rip=target;
    r->gpr[4]=sp+8;
    ++thread->builtin_leaf_returns;
    return 1;
}

EXPORT("pulmuLeafReturns") uint64_t pulmu_leaf_returns(void)
{
    return active ? active->builtin_leaf_returns : 0;
}

static unsigned execute_x64_run(process_cpu *cpu, process_regs *r, uint64_t *offset)
{
    struct guest_thread *thread=active;
    uint64_t *f=r->frame;
    /* One generation covers data and executable translations. The
     * mapping read lease keeps it stable for the current invocation. */
    if (thread->page_version!=mapping_version) {
        cpu->leaf_tags[0]=cpu->leaf_tags[1]=0;
        __builtin_memset(thread->page_tags,0,sizeof(thread->page_tags));
        thread->page_version=mapping_version;
    }
    f[71]=0x00330023;
    f[126]=(uintptr_t)&pulmu_memory_locks[0][0];
    f[127]=(PULMU_STRIPES-1)*sizeof(pulmu_memory_locks[0]);
    thread->executing=cpu;
    unsigned reason=0;
    while (cpu->budget) {
        if (r->is_compat) {
            for (unsigned i=0;i<4;i++) f[120+i]=f[62+i]==0x63 ? r->tls_base[0] : 0;
        }
        /* The registration list changes under the mapping writer lock,
         * before a new guest worker can run. A sleeping or suspended peer
         * still counts. Keep the decision local to this CPU invocation. */
        const unsigned sole=thread==&main_thread && !main_thread.next;
        const uint16_t old_fs=r->fs;
        /* Try this worker's validated links without a JS round trip.
         * The normal dispatcher handles cold PCs, repairs and generation
         * changes using the exact frame and the remaining quantum. */
        f[124]=f[125]=0;
        if (pulmu_gate_return(thread,cpu,r)) {
            ++cpu->icount;
            if (!--cpu->budget) break;
        }
        const uint64_t epoch=pulmu_epoch();
        const unsigned mode=(!!r->is_compat)|(sole<<1);
        uint64_t retired=chain_pulmu(mode,f,cpu->budget,epoch,f[16]);
        if (f[124]!=11 && !(retired==cpu->budget && !f[124]))
            retired=run_pulmu_cpu(f,cpu->budget,r->is_compat,sole,retired,epoch);
        cpu->budget-=retired;
        cpu->icount+=retired;
        reason=f[124];
        if (reason==14 || reason==15) {
            const uint64_t counter=(cpu->icount-1)*10 + *offset;
            f[0]=(uint32_t)counter;
            f[2]=counter>>32;
            if (reason==15) f[1]=0;
        } else if (reason==16) {
            /* Only advertise implemented capabilities. */
            unsigned leaf=(unsigned)f[0];
            f[0]=f[1]=f[2]=f[3]=0;
            if (!leaf) {
                f[0]=1;
                f[3]=0x756e6547; f[2]=0x49656e69; f[1]=0x6c65746e;
            } else if (leaf==1) {
                f[0]=0x600;
                f[3]=1u<<16;
                /* SSE3, SSSE3, CMPXCHG16B, SSE4.1, SSE4.2 and POPCNT. */
                f[1]=(1u<<0)|(1u<<9)|(1u<<13)|(1u<<19)|(1u<<20)|(1u<<23);
                /* x87, TSC, CMPXCHG8B, CMOV, MMX, FXSR, SSE and SSE2. */
                f[2]=(1u<<0)|(1u<<4)|(1u<<8)|(1u<<15)|(1u<<23)|(1u<<24)|(1u<<25)|(1u<<26);
            } else if (leaf==0x80000000) f[0]=0x80000001;
            else if (leaf==0x80000001) f[2]=(1u<<11)|(1u<<27)|(1u<<29);
        } else if (reason==20) {
            cpu_load_segment(r,1,(uint16_t)f[63]);
            if (old_fs!=(uint16_t)f[66]) cpu_load_segment(r,4,(uint16_t)f[66]);
        } else break;
        reason=0;
    }
    thread->executing=NULL;
    cpu->ev=(process_event){0};
    switch (reason) {
    case 0: return CPU_BUDGET;
    case 11: case 13: case 28:
        cpu->ev.insn=reason==11 ? 0xcc : reason==13 ? 0xcd : 0xf1;
        return CPU_BREAKPOINT;
    case 12: return CPU_SYSCALL;
    case 29:
        cpu->ev.insn=0xc0000095u; /* STATUS_INTEGER_OVERFLOW */
        return CPU_EXCEPTION;
    case 21: {
        const unsigned pending=r->fpu_sw & ~r->fpu_cw & 63;
        cpu->ev.insn=(pending & 1) ? ((r->fpu_sw & 64) ? 0xc0000092u : 0xc0000090u)
            : (pending & 2) ? 0xc000008du : (pending & 4) ? 0xc000008eu
            : (pending & 8) ? 0xc0000091u : (pending & 16) ? 0xc0000093u : 0xc000008fu;
        return CPU_EXCEPTION;
    }
    case 23:
        cpu->ev.insn=0xc000001du; /* STATUS_ILLEGAL_INSTRUCTION */
        return CPU_EXCEPTION;
    case 17: case 18: case 19:
        cpu->ev.insn=reason==17 ? 0xc0000094u : reason==19 ? 0xc0000090u : 0xc0000005u;
        return CPU_EXCEPTION;
    case 7: case 8: case 10:
        cpu->ev.addr=f[125];
        cpu->ev.access=reason==7 ? 0 : reason==8 ? 1 : 2;
        return CPU_FAULT;
    default: return 0x100 + reason;
    }
}
