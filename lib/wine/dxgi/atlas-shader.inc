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
static BOOL atlas_layout(const D3D11_INPUT_ELEMENT_DESC *d)
{
    const char *name="POSITION";
    if (!d->SemanticName || d->SemanticIndex || d->Format!=DXGI_FORMAT_R32G32B32A32_FLOAT ||
        d->InputSlot || d->AlignedByteOffset || d->InputSlotClass || d->InstanceDataStepRate) return FALSE;
    for (UINT j=0;j<8;j++) if ((d->SemanticName[j]&0xdf)!=name[j]) return FALSE;
    return !d->SemanticName[8];
}