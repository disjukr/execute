/* Access only a parked guest. The server checks the handle's rights
 * and suspension, then the mapping writer lock protects the worker register
 * file and its lifetime while copying. No worker addresses cross the ABI. */
struct thread_context64 {
    uint64_t home[6];
    uint32_t flags,mxcsr;
    uint16_t cs,ds,es,fs,gs,ss;
    uint32_t eflags;
    uint64_t debug[6],gpr[16],rip;
    struct {
        uint16_t cw,sw;
        uint8_t tags,reserved;
        uint16_t opcode;
        uint64_t ip,dp;
        uint32_t mxcsr,mask;
        uint8_t st[8][16],xmm[16][16],unused[96];
    } fp;
    uint8_t extended[0x4d0-0x300];
};
_Static_assert(sizeof(struct thread_context64)==0x4d0 &&
               offsetof(struct thread_context64,rip)==0xf8 &&
               offsetof(struct thread_context64,fp.xmm)==0x1a0,"AMD64 CONTEXT layout");

/* WOW64_CONTEXT is a four-byte-aligned wire format even in a 64-bit caller. */
struct thread_context32 {
    uint32_t flags,debug[6];
    struct {
        uint32_t cw,sw,tw,ip,cs,dp,ds;
        uint8_t st[8][10];
        uint32_t cr0;
    } fp;
    uint32_t gs,fs,es,ds,edi,esi,ebx,edx,ecx,eax,ebp,eip,cs,eflags,esp,ss;
    uint8_t extended[512];
};
_Static_assert(sizeof(struct thread_context32)==0x2cc &&
               offsetof(struct thread_context32,eip)==0xb8 &&
               offsetof(struct thread_context32,extended)==0xcc,"i386 CONTEXT layout");

static void get_fx_state(const process_regs *r, __typeof__(((struct thread_context64 *)0)->fp) *fp,
                         unsigned xmm_count)
{
    *fp=(__typeof__(*fp)){.cw=r->fpu_cw,.sw=r->fpu_sw,.opcode=r->fpu_fop,
        .ip=r->fpu_rip,.dp=r->fpu_rdp,.mxcsr=r->mxcsr,.mask=0xffff};
    unsigned top=(r->fpu_sw>>11)&7;
    for (unsigned i=0;i<8;i++) {
        if (((r->fpu_tw>>(2*i))&3)!=3) fp->tags|=1u<<i;
        __builtin_memcpy(fp->st[i],&r->st[(top+i)&7],10);
    }
#ifdef EXECUTE_PULMU_CPU
    __builtin_memcpy(fp->xmm,r->xmm,16*xmm_count);
#else
    for (unsigned i=0;i<xmm_count;i++) __builtin_memcpy(fp->xmm[i],r->ymm[i],16);
#endif
}

/* Wine ntdll/unix/unix_private.h, set_context_exception_reporting_flags.
 * These flags describe the snapshot. A caller can reuse a previously
 * filled CONTEXT on the next request. */
#define CTX_EXCEPTION_ACTIVE 0x08000000u
#define CTX_SERVICE_ACTIVE 0x10000000u
#define CTX_EXCEPTION_REQUEST 0x40000000u
#define CTX_EXCEPTION_REPORTING 0x80000000u
#define CTX_REPORT_MASK (CTX_EXCEPTION_ACTIVE|CTX_SERVICE_ACTIVE|CTX_EXCEPTION_REQUEST|CTX_EXCEPTION_REPORTING)
static uint32_t context_report(uint32_t flags,const struct guest_thread *t)
{
    uint32_t clean=flags&~CTX_REPORT_MASK;
    if (!(flags&CTX_EXCEPTION_REQUEST)) return clean;
    clean|=CTX_EXCEPTION_REQUEST|CTX_EXCEPTION_REPORTING;
    if (t->software_dispatching) return clean|CTX_EXCEPTION_ACTIVE;
    if (t->wow_context && !t->context.is_compat) return clean|CTX_SERVICE_ACTIVE;
    return clean;
}

/* Keep a native service's live stack and return registers intact. Wine's
 * wow64cpu reads the saved compatibility frame when returning to PE32. */
static unsigned restore_wow64_registers(struct guest_thread *t,struct thread_context32 *saved,
                                        const struct thread_context32 *ctx)
{
    process_regs *r=&t->context;
    const unsigned flags=ctx->flags;
    if (flags&0x78) return 0xc00000bb; /* FP, debug and extended state */
    if ((flags&4) && (ctx->ds!=saved->ds || ctx->es!=saved->es ||
                      ctx->fs!=saved->fs || ctx->gs!=saved->gs)) return 0xc00000bb;
    if (flags&1) {
        if (ctx->cs!=saved->cs || ctx->ss!=saved->ss) return 0xc00000bb;
        /* The same user-mode flag mask as kwemu's IRET. */
        const uint32_t mask=0x254dd5;
        saved->eflags=(saved->eflags&~mask)|(ctx->eflags&mask)|2;
        saved->esp=ctx->esp; saved->ebp=ctx->ebp; saved->eip=ctx->eip;
    }
    if (flags&2) {
        saved->eax=ctx->eax; saved->ebx=ctx->ebx; saved->ecx=ctx->ecx; saved->edx=ctx->edx;
        saved->edi=ctx->edi; saved->esi=ctx->esi;
    }
    if (!(flags&3)) return 0;
    if (r->is_compat) {
        if (flags&1) {
            r->rip=saved->eip; process_write_flags(r,saved->eflags);
            r->gpr[4]=saved->esp; r->gpr[5]=saved->ebp;
        }
        if (flags&2) {
            r->gpr[0]=saved->eax; r->gpr[1]=saved->ecx; r->gpr[2]=saved->edx;
            r->gpr[3]=saved->ebx; r->gpr[6]=saved->esi; r->gpr[7]=saved->edi;
        }
    } else {
        uint32_t cpu_flags;
        if (t->wow_context<4 || !guest_can_access(t->wow_context-4,sizeof(*saved)+4,READ|WRITE))
            return 0xc0000005;
        guest_read(&cpu_flags,t->wow_context-4,4);
        cpu_flags|=1; /* WOW64_CPURESERVED_FLAG_RESET_STATE */
        guest_write(t->wow_context,saved,sizeof(*saved));
        guest_write(t->wow_context-4,&cpu_flags,4);
    }
    return 0;
}

static unsigned wow64_thread_context(uint64_t handle,uintptr_t address,unsigned size,uintptr_t returned,unsigned set)
{
    const uint32_t required=sizeof(struct thread_context32);
    if (size!=required) return 0xc0000004;
    if (handle==UINT64_MAX-1) return 0xc00000bb;
    struct guest_thread *t;
    unsigned status=resolve_thread_target(handle,RPC_THREAD_CONTEXT_TARGET,set,&t);
    if (status) return status;
    struct thread_context32 ctx,saved;
    const process_regs *r=&t->context;
    if (!guest_can_access(address,required,set ? READ : READ|WRITE) ||
        (returned && !guest_can_access(returned,4,WRITE))) { status=0xc0000005; goto done; }
    if (!t->wow_context || !guest_can_access(t->wow_context,required,READ)) { status=0xc00000bb; goto done; }
    guest_read(&ctx,address,required);
    if ((ctx.flags&~(0x7fu|CTX_REPORT_MASK))!=0x10000) { status=0xc000000d; goto done; }
    /* During a native service call the instruction pointer, stack and
     * nonvolatile registers are in Wine wow64cpu's saved compatibility frame.
     * During PE32 execution the emulator register file is authoritative. */
    guest_read(&saved,t->wow_context,required);
    if (r->is_compat) {
        saved.eip=r->rip; saved.eflags=process_read_flags(r);
        saved.eax=r->gpr[0]; saved.ecx=r->gpr[1]; saved.edx=r->gpr[2]; saved.ebx=r->gpr[3];
        saved.esp=r->gpr[4]; saved.ebp=r->gpr[5]; saved.esi=r->gpr[6]; saved.edi=r->gpr[7];
        saved.cs=r->cs; saved.ss=r->ss; saved.ds=r->ds; saved.es=r->es; saved.fs=r->fs; saved.gs=r->gs;
    }
    if (set) {
        status=restore_wow64_registers(t,&saved,&ctx);
        goto done;
    }
    ctx.flags=context_report(ctx.flags,t);
    if (ctx.flags&1) {
        ctx.eip=saved.eip; ctx.esp=saved.esp; ctx.ebp=saved.ebp;
        ctx.cs=saved.cs; ctx.ss=saved.ss; ctx.eflags=saved.eflags;
    }
    if (ctx.flags&2) {
        ctx.eax=saved.eax; ctx.ebx=saved.ebx; ctx.ecx=saved.ecx; ctx.edx=saved.edx;
        ctx.esi=saved.esi; ctx.edi=saved.edi;
    }
    if (ctx.flags&4) { ctx.ds=saved.ds; ctx.es=saved.es; ctx.fs=saved.fs; ctx.gs=saved.gs; }
    if (ctx.flags&8) {
        ctx.fp=(__typeof__(ctx.fp)){.cw=r->fpu_cw,.sw=r->fpu_sw,.tw=r->fpu_tw,
            .ip=r->fpu_rip,.cs=saved.cs,.dp=r->fpu_rdp,.ds=saved.ds};
        const unsigned top=(r->fpu_sw>>11)&7;
        for (unsigned i=0;i<8;i++) __builtin_memcpy(ctx.fp.st[i],&r->st[(top+i)&7],10);
    }
    if (ctx.flags&16) for (unsigned i=0;i<6;i++) ctx.debug[i]=0;
    if (ctx.flags&32) {
        __typeof__(((struct thread_context64 *)0)->fp) fx;
        get_fx_state(r,&fx,8);
        fx.ip=(uint32_t)fx.ip|((uint64_t)saved.cs<<32);
        fx.dp=(uint32_t)fx.dp|((uint64_t)saved.ds<<32);
        __builtin_memcpy(ctx.extended,&fx,sizeof(fx));
    }
    guest_write(address,&ctx,required);
    if (returned) guest_write(returned,&required,4);
done:
    end_mapping();
    return status;
}

static unsigned get_thread_context(uint64_t handle, uintptr_t address)
{
    if (handle==UINT64_MAX-1) return 0xc00000bb;
    struct guest_thread *t;
    unsigned status=resolve_thread_target(handle,RPC_THREAD_CONTEXT_TARGET,0,&t);
    if (status) return status;
    struct thread_context64 ctx;
    if (!guest_can_access(address,sizeof(ctx),READ|WRITE)) status=0xc0000005;
    else {
        guest_read(&ctx,address,sizeof(ctx));
        const process_regs *r=&t->context;
        const unsigned flags=ctx.flags;
        if ((flags&~(31u|CTX_REPORT_MASK))!=0x100000 || r->is_compat) status=0xc00000bb;
        if (!status) {
            ctx.flags=context_report(flags,t);
            if (flags&1) {
                ctx.cs=r->cs;
                ctx.ss=r->ss;
                ctx.eflags=process_read_flags(r);
                ctx.gpr[4]=r->gpr[4];
                ctx.rip=r->rip;
            }
            if (flags&2)
                for (unsigned i=0;i<16;i++) if (i!=4) ctx.gpr[i]=r->gpr[i];
            if (flags&4) {
                ctx.ds=r->ds; ctx.es=r->es; ctx.fs=r->fs; ctx.gs=r->gs;
            }
            if (flags&8) {
                ctx.mxcsr=r->mxcsr;
                get_fx_state(r,&ctx.fp,16);
            }
            if (flags&16) for (unsigned i=0;i<6;i++) ctx.debug[i]=0;
            guest_write(address,&ctx,sizeof(ctx));
        }
    }
    end_mapping();
    return status;
}
