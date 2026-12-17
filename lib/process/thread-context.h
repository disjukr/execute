/* Capture only a parked AMD64 guest. The server checks the handle's rights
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
        const struct kw_x64_regs *r=&t->context;
        const unsigned flags=ctx.flags;
        if ((flags&~31u)!=0x100000 || r->is_compat) status=0xc00000bb;
        if (!status) {
            if (flags&1) {
                ctx.cs=r->cs;
                ctx.ss=r->ss;
                ctx.eflags=r->rflags;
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
                ctx.fp=(__typeof__(ctx.fp)){.cw=r->fpu_cw,.sw=r->fpu_sw,.opcode=r->fpu_fop,
                    .ip=r->fpu_rip,.dp=r->fpu_rdp,.mxcsr=r->mxcsr,.mask=0xffff};
                unsigned top=(r->fpu_sw>>11)&7;
                for (unsigned i=0;i<8;i++) {
                    if (((r->fpu_tw>>(2*i))&3)!=3) ctx.fp.tags|=1u<<i;
                    __builtin_memcpy(ctx.fp.st[i],&r->st[(top+i)&7],10);
                }
                for (unsigned i=0;i<16;i++) __builtin_memcpy(ctx.fp.xmm[i],r->ymm[i],16);
            }
            if (flags&16) for (unsigned i=0;i<6;i++) ctx.debug[i]=0;
            guest_write(address,&ctx,sizeof(ctx));
        }
    }
    end_mapping();
    return status;
}
