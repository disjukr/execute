/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Decode SM4 position MAD, constant depth, UV scale and point SAMPLE for
 * guest-memory targets. All other programs go through the WebGPU translator. */
struct atlas_program { FLOAT scale[2],bias[2],uv[2]; };

static BOOL atlas_instructions(const UINT *p,UINT count,BOOL vertex,struct atlas_program *program)
{
    if (count<3 || p[1]!=count || p[0]!=(vertex?0x10040:0x40)) return FALSE;
    unsigned mask=0;
    for (UINT j=2;j<count;) {
        const UINT *op=p+j;
        UINT n=op[0]>>24;
        if (!n || n>count-j) return FALSE;
        switch (op[0]&0x7ff) {
        case 95: /* dcl_input v0 */
            if (!vertex || n!=3 || op[1]!=0x1010f2 || op[2]) return FALSE;
            mask|=1;break;
        case 103: /* dcl_output_siv o0, position */
            if (!vertex || n!=4 || op[1]!=0x1020f2 || op[2] || op[3]!=1) return FALSE;
            mask|=2;break;
        case 101: /* dcl_output */
            if (n!=3 || op[1]!=(vertex?0x102032:0x1020f2) || op[2]!=vertex) return FALSE;
            mask|=4;break;
        case 50: /* mad o0.xy, v0.xy, l(...), l(...) */
            if (!vertex || n!=15 || op[1]!=0x102032 || op[2] || op[3]!=0x101046 || op[4] ||
                op[5]!=0x4002 || op[10]!=0x4002 || (op[0]&0xffff00)) return FALSE;
            memcpy(program->scale,op+6,8);
            memcpy(program->bias,op+11,8);
            mask|=8;break;
        case 54: /* mov o0.zw, l(0,1) */
            if (!vertex || n!=8 || op[1]!=0x1020c2 || op[2] || op[3]!=0x4002 || op[6] || op[7]!=0x3f800000)
                return FALSE;
            mask|=16;break;
        case 56: /* mul o1.xy, v0.zw, l(...) */
            if (!vertex || n!=10 || op[1]!=0x102032 || op[2]!=1 || op[3]!=0x101ae6 || op[4] ||
                op[5]!=0x4002 || (op[0]&0xffff00)) return FALSE;
            memcpy(program->uv,op+6,8);
            mask|=32;break;
        case 90: /* dcl_sampler s0 */
            if (vertex || n!=3 || op[1]!=0x106000 || op[2]) return FALSE;
            mask|=1;break;
        case 88: /* dcl_resource_texture2d t0 */
            if (vertex || n!=4 || op[0]!=0x4001858 || op[1]!=0x107000 || op[2] || op[3]!=0x5555) return FALSE;
            mask|=2;break;
        case 98: /* dcl_input_ps linear v1.xy */
            if (vertex || n!=3 || op[0]!=0x3001062 || op[1]!=0x101032 || op[2]!=1) return FALSE;
            mask|=8;break;
        case 69: /* sample o0, v1.xy, t0, s0 */
            if (vertex || n!=9 || op[1]!=0x1020f2 || op[2] || op[3]!=0x101046 || op[4]!=1 ||
                op[5]!=0x107e46 || op[6] || op[7]!=0x106000 || op[8]) return FALSE;
            mask|=16;break;
        case 62: return n==1 && j+1==count && mask==(vertex?63:31);
        default: return FALSE;
        }
        j+=n;
    }
    return FALSE;
}

static BOOL atlas_shader(const UINT *p,UINT size,BOOL vertex,struct atlas_program *program)
{
    if (!p || size<32 || size>65536 || (size&3) || p[0]!=0x43425844 || p[6]!=size ||
        p[7]>(size-32)/4) return FALSE;
    for (UINT i=0;i<p[7];i++) {
        UINT offset=p[8+i];
        if ((offset&3) || offset>size-8 || offset<32+p[7]*4) return FALSE;
        const UINT *chunk=p+offset/4;
        if (chunk[1]>size-offset-8) return FALSE;
        if (chunk[0]==0x52444853 && !(chunk[1]&3))
            return atlas_instructions(chunk+2,chunk[1]/4,vertex,program);
    }
    return FALSE;
}
/* Level 9.x programs include both a downlevel token stream and SM4
 * bytecode. Keep the original container until a pipeline needs the shader.
 * Validate chunk extents and stage before retaining any guest bytes. */
static BOOL downlevel_shader(const UINT *p,UINT size,BOOL vertex)
{
    if (!p || size<32 || size>65536 || (size&3) || p[0]!=0x43425844 || p[6]!=size ||
        p[7]>(size-32)/4) return FALSE;
    UINT seen=0;
    for (UINT j=0;j<p[7];j++) {
        UINT offset=p[8+j];
        if ((offset&3) || offset>size-8 || offset<32+p[7]*4) return FALSE;
        const UINT *q=p+offset/4;
        if (q[1]>size-offset-8) return FALSE;
        if (q[0]==0x396e6f41) { /* Aon9 */
            if ((seen&1) || q[1]<16 || q[2]!=q[1]) return FALSE;
            seen|=1;
        } else if (q[0]==0x52444853 || q[0]==0x58454853) {
            if ((seen&2) || q[1]<12 || (q[1]&3) || q[2]!=(vertex?0x10040:0x40) ||
                q[3]!=q[1]/4) return FALSE;
            UINT end=2+q[3];
            for (UINT k=4;k<end;) {
                UINT n=(q[k]>>24)&127;
                if ((q[k]&2047)==53 && k+1<end) n=q[k+1];
                if (!n || n>end-k) return FALSE;
                k+=n;
            }
            seen|=2;
        } else if (q[0]==0x4e475349 || q[0]==0x4e47534f) {
            if (q[1]<8 || q[2]>(q[1]-8)/24) return FALSE;
            seen|=q[0]==0x4e475349?4:8;
        }
    }
    return seen==15;
}

struct vertex_element {
    UINT reg,offset;
    DXGI_FORMAT format;
};
struct vertex_layout {
    UINT count,stride;
    struct vertex_element elements[16];
};
static BOOL downlevel_layout(const UINT *code,UINT size,const D3D11_INPUT_ELEMENT_DESC *elements,
        UINT count,struct vertex_layout *layout)
{
    if (!count || count>16 || !downlevel_shader(code,size,TRUE)) return FALSE;
    const UINT *signature=NULL;
    for (UINT j=0;j<code[7];j++) {
        const UINT *q=code+code[j+8]/4;
        if (*q==0x4e475349) signature=q;
    }
    if (!signature || signature[2]>count) return FALSE;
    UINT matched=0,offset=0;
    for (UINT i=0;i<count;i++) {
        const D3D11_INPUT_ELEMENT_DESC *e=elements+i;
        if (!e->SemanticName || e->InputSlot || e->InputSlotClass || e->InstanceDataStepRate) return FALSE;
        UINT width;
        switch (e->Format) {
        case DXGI_FORMAT_R32G32B32A32_FLOAT:width=16;break;
        case DXGI_FORMAT_R32G32B32_FLOAT:width=12;break;
        case DXGI_FORMAT_R32G32_FLOAT:width=8;break;
        case DXGI_FORMAT_R16G16_FLOAT:
        case DXGI_FORMAT_R8G8B8A8_UNORM:width=4;break;
        default:return FALSE;
        }
        if (e->AlignedByteOffset!=D3D11_APPEND_ALIGNED_ELEMENT) offset=e->AlignedByteOffset;
        if (offset>2048-width) return FALSE;
        for (UINT k=0;k<signature[2];k++) {
            const UINT *record=signature+4+6*k;
            if (record[1]!=e->SemanticIndex || record[0]>=signature[1]) continue;
            const char *name=(const char *)(signature+2)+record[0];
            for (UINT a=0;a<signature[1]-record[0] && a<64;a++) {
                if ((name[a]|32)!=(e->SemanticName[a]|32)) break;
                if (!name[a] || !e->SemanticName[a]) {
                    if (name[a]!=e->SemanticName[a] || (matched&(1u<<k))) return FALSE;
                    matched|=1u<<k;
                    layout->elements[k]=(struct vertex_element){record[4],offset,e->Format};
                    break;
                }
            }
        }
        offset+=width;
        layout->stride=max(layout->stride,offset);
    }
    layout->count=signature[2];
    return matched==(1u<<layout->count)-1;
}

static BOOL atlas_layout(const D3D11_INPUT_ELEMENT_DESC *d)
{
    const char *name="POSITION";
    if (!d->SemanticName || d->SemanticIndex || d->Format!=DXGI_FORMAT_R32G32B32A32_FLOAT ||
        d->InputSlot || d->AlignedByteOffset || d->InputSlotClass || d->InstanceDataStepRate) return FALSE;
    for (UINT j=0;j<8;j++) if ((d->SemanticName[j]&0xdf)!=name[j]) return FALSE;
    return !d->SemanticName[8];
}