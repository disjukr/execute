/* AV1 Profile 0 DXVA submits only compressed tiles. Rebuild a low-overhead
 * AV1 temporal unit (sequence header + frame OBU) for the platform decoder.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct av1_reference {
    BYTE texture,hint;
    INT motion[7][6];
};
struct av1_state {
    CRITICAL_SECTION lock;
    struct av1_reference refs[8],pending;
    struct video_request packet;
    UINT refresh_bit;
    BOOL submitted,discarded;
};
static struct av1_state *av1_create(void)
{
    struct av1_state *s=heap_alloc(sizeof(*s));
    if (!s) return NULL;
    memset(s,0,sizeof(*s));
    for (UINT i=0;i<8;i++) s->refs[i].texture=255;
    InitializeCriticalSection(&s->lock);
    return s;
}
static void av1_free(struct av1_state *s)
{
    if (!s) return;
    DeleteCriticalSection(&s->lock);
    heap_free(s->packet.data);
    heap_free(s);
}

/* A texture can be sampled or read before the next picture arrives, or
 * after the D3D decoder has been released. Only the last picture can be
 * pending. A read submits it immediately, without evicting a reference. */
static BOOL av1_access(struct video_stream *stream,INT64 serial,BOOL discard)
{
    struct av1_state *s=stream->av1;
    if (!s) return TRUE;
    BOOL available=TRUE;
    EnterCriticalSection(&s->lock);
    if (s->packet.data && s->packet.timestamp==serial && !s->submitted) {
        if (discard) s->discarded=TRUE;
        else s->submitted=!!video_request(VIDEO_DECODE,&s->packet);
        available=s->submitted;
    }
    LeaveCriticalSection(&s->lock);
    return available;
}

/* AV1 uses MSB-first literals without Annex B emulation prevention. */
static void av1_bits(struct nal_writer *w,UINT width,UINT value)
{
    while (width) {
        w->partial=(w->partial<<1)|((value>>--width)&1);
        if (++w->bits<8) continue;
        nal_byte(w,w->partial);
        w->bits=w->partial=0;
    }
}
static void av1_align(struct nal_writer *w)
{
    if (w->bits) av1_bits(w,8-w->bits,0);
}
static void av1_obu(struct nal_writer *w,UINT type,UINT length)
{
    nal_byte(w,(type<<3)|2);
    do {
        nal_byte(w,(length&127)|(length>127 ? 128 : 0));
        length>>=7;
    } while (length);
}
static UINT av1_log2(UINT step,UINT value)
{
    UINT n=0;
    while ((step<<n)<value) n++;
    return n;
}
static void av1_ns(struct nal_writer *w,UINT n,UINT v)
{
    if (!n || v>=n) { w->hr=E_INVALIDARG; return; }
    if (n==1) return;
    UINT len=av1_log2(1,n),cut=(1u<<len)-n;
    if (v<cut) av1_bits(w,len-1,v);
    else av1_bits(w,len,v+cut);
}
static void av1_sequence(struct nal_writer *w,const DXVA_PicParams_AV1 *p)
{
    av1_bits(w,24,0); /* Main, one operating point, no timing model */
    av1_bits(w,5,13);
    av1_bits(w,1,0);
    av1_bits(w,8,255); /* 16-bit width and height literals */
    av1_bits(w,16,p->max_width-1);
    av1_bits(w,16,p->max_height-1);
    av1_bits(w,1,0); /* no frame ids */
    av1_bits(w,1,p->coding.use_128x128_superblock);
    av1_bits(w,1,p->coding.filter_intra);
    av1_bits(w,1,p->coding.intra_edge_filter);
    av1_bits(w,1,p->coding.interintra_compound);
    av1_bits(w,1,p->coding.masked_compound);
    av1_bits(w,1,1); /* signal warped motion per frame */
    av1_bits(w,1,p->coding.dual_filter);
    av1_bits(w,1,p->order_hint_bits!=0);
    if (p->order_hint_bits) {
        av1_bits(w,1,p->coding.jnt_comp);
        av1_bits(w,1,p->coding.enable_ref_frame_mvs);
    }
    av1_bits(w,2,3); /* choose screen content tools and integer MV per frame */
    if (p->order_hint_bits) av1_bits(w,3,p->order_hint_bits-1);
    av1_bits(w,1,1); /* signal super-resolution per frame */
    av1_bits(w,1,p->coding.cdef);
    av1_bits(w,1,p->coding.restoration);
    av1_bits(w,6,0); /* 8-bit 4:2:0, unspecified colour and chroma siting */
    av1_bits(w,1,1); /* separate UV quantizer deltas */
    av1_bits(w,1,p->coding.film_grain);
    av1_bits(w,1,1); /* trailing_one_bit */
    av1_align(w);
}

static void av1_tiles(struct nal_writer *w,const DXVA_PicParams_AV1 *p)
{
    UINT sb=p->coding.use_128x128_superblock ? 128 : 64;
    UINT cols=(p->width+sb-1)/sb,rows=(p->height+sb-1)/sb;
    UINT max_width=4096/sb,area=4096*2304/(sb*sb);
    UINT min_cols=av1_log2(max_width,cols),min_area=av1_log2(area,rows*cols);
    UINT min_tiles=max(min_cols,min_area),widest=0;
    /* Explicit tile dimensions preserve the grid for both uniform and
     * non-uniform DXVA pictures, including a partial final superblock. */
    av1_bits(w,1,0);
    UINT left=cols;
    for (UINT i=0;i<p->tiles.cols;i++) {
        UINT width=p->tiles.widths[i];
        if (!width || width>left || width>max_width) { w->hr=E_INVALIDARG; return; }
        av1_ns(w,min(left,max_width),width-1);
        left-=width;
        widest=max(widest,width);
    }
    if (left || !widest) { w->hr=E_INVALIDARG; return; }
    area=cols*rows;
    if (min_tiles) area>>=min_tiles+1;
    UINT max_height=max(1u,area/widest);
    left=rows;
    for (UINT i=0;i<p->tiles.rows;i++) {
        UINT height=p->tiles.heights[i];
        if (!height || height>left || height>max_height) { w->hr=E_INVALIDARG; return; }
        av1_ns(w,min(left,max_height),height-1);
        left-=height;
    }
    if (left) { w->hr=E_INVALIDARG; return; }
    UINT bits=av1_log2(1,p->tiles.cols)+av1_log2(1,p->tiles.rows);
    if (bits) {
        av1_bits(w,bits,p->tiles.context_update_id);
        av1_bits(w,2,3); /* 4-byte little-endian tile lengths */
    }
}
static void av1_delta(struct nal_writer *w,INT value)
{
    av1_bits(w,1,value!=0);
    if (value) av1_bits(w,7,value);
}
static void av1_quantization(struct nal_writer *w,const DXVA_PicParams_AV1 *p)
{
    av1_bits(w,8,p->quantization.base_qindex);
    av1_delta(w,p->quantization.y_dc_delta_q);
    av1_bits(w,1,1);
    av1_delta(w,p->quantization.u_dc_delta_q);
    av1_delta(w,p->quantization.u_ac_delta_q);
    av1_delta(w,p->quantization.v_dc_delta_q);
    av1_delta(w,p->quantization.v_ac_delta_q);
    av1_bits(w,1,p->quantization.qm_y!=255);
    if (p->quantization.qm_y!=255) {
        av1_bits(w,4,p->quantization.qm_y);
        av1_bits(w,4,p->quantization.qm_u);
        av1_bits(w,4,p->quantization.qm_v);
    }
    av1_bits(w,1,p->segmentation.enabled);
    if (p->segmentation.enabled) {
        if (p->primary_ref_frame!=7) {
            av1_bits(w,1,p->segmentation.update_map);
            if (p->segmentation.update_map) av1_bits(w,1,p->segmentation.temporal_update);
            av1_bits(w,1,p->segmentation.update_data);
        }
        if (p->primary_ref_frame==7 || p->segmentation.update_data) {
            static const UINT widths[]={9,7,7,7,7,3,0,0};
            for (UINT i=0;i<8;i++) for (UINT j=0;j<8;j++) {
                BOOL present=(p->segmentation.feature_mask[i].mask>>j)&1;
                av1_bits(w,1,present);
                if (present) av1_bits(w,widths[j],p->segmentation.feature_data[i][j]);
            }
        }
    }
    if (p->quantization.base_qindex) {
        av1_bits(w,1,p->quantization.delta_q_present);
        if (p->quantization.delta_q_present) {
            av1_bits(w,2,p->quantization.delta_q_res);
            if (!p->coding.intrabc) {
                av1_bits(w,1,p->loop_filter.delta_lf_present);
                if (p->loop_filter.delta_lf_present) {
                    av1_bits(w,2,p->loop_filter.delta_lf_res);
                    av1_bits(w,1,p->loop_filter.delta_lf_multi);
                }
            }
        }
    }
}
static void av1_filters(struct nal_writer *w,const DXVA_PicParams_AV1 *p)
{
    if (p->coding.intrabc) return;
    /* ONLY_4X4 is signalled implicitly for coded-lossless pictures. */
    if (p->coding.tx_mode) {
        av1_bits(w,6,p->loop_filter.filter_level[0]);
        av1_bits(w,6,p->loop_filter.filter_level[1]);
        if (p->loop_filter.filter_level[0] || p->loop_filter.filter_level[1]) {
            av1_bits(w,6,p->loop_filter.filter_level_u);
            av1_bits(w,6,p->loop_filter.filter_level_v);
        }
        av1_bits(w,3,p->loop_filter.sharpness_level);
        av1_bits(w,1,p->loop_filter.mode_ref_delta_enabled);
        if (p->loop_filter.mode_ref_delta_enabled) {
            av1_bits(w,1,p->loop_filter.mode_ref_delta_update);
            if (p->loop_filter.mode_ref_delta_update) {
                for (UINT i=0;i<8;i++) av1_bits(w,8,128|(p->loop_filter.ref_deltas[i]&127));
                for (UINT i=0;i<2;i++) av1_bits(w,8,128|(p->loop_filter.mode_deltas[i]&127));
            }
        }
        if (p->coding.cdef) {
            av1_bits(w,2,p->cdef.damping);
            av1_bits(w,2,p->cdef.bits);
            for (UINT i=0;i<(1u<<p->cdef.bits);i++) {
                av1_bits(w,4,p->cdef.y_strengths[i].primary);
                av1_bits(w,2,p->cdef.y_strengths[i].secondary);
                av1_bits(w,4,p->cdef.uv_strengths[i].primary);
                av1_bits(w,2,p->cdef.uv_strengths[i].secondary);
            }
        }
    }
    if (p->coding.restoration && (p->coding.tx_mode || p->coding.superres)) {
        static const BYTE type[]={0,2,3,1};
        const BYTE *lr=p->loop_filter.frame_restoration_type;
        for (UINT i=0;i<3;i++) {
            if (lr[i]>3) { w->hr=E_INVALIDARG; return; }
            av1_bits(w,2,type[lr[i]]);
        }
        if (lr[0] || lr[1] || lr[2]) {
            UINT log=p->loop_filter.log2_restoration_unit_size[0];
            if (!p->coding.use_128x128_superblock) av1_bits(w,1,log>6);
            if (p->coding.use_128x128_superblock || log>6) av1_bits(w,1,log>7);
            if (lr[1] || lr[2]) av1_bits(w,1,p->loop_filter.log2_restoration_unit_size[1]<log);
        }
    }
}

static void av1_points(struct nal_writer *w,UINT count,const BYTE points[][2])
{
    av1_bits(w,4,count);
    for (UINT i=0;i<count;i++) {
        av1_bits(w,8,points[i][0]);
        av1_bits(w,8,points[i][1]);
    }
}
static void av1_grain(struct nal_writer *w,const DXVA_PicParams_AV1 *p)
{
    if (!p->coding.film_grain) return;
    av1_bits(w,1,p->film_grain.apply_grain);
    if (!p->film_grain.apply_grain) return;
    UINT y=p->film_grain.num_y_points,u=p->film_grain.num_cb_points,v=p->film_grain.num_cr_points;
    if (y>14 || u>10 || v>10) { w->hr=E_INVALIDARG; return; }
    av1_bits(w,16,p->film_grain.grain_seed);
    if (p->format.frame_type==1) av1_bits(w,1,1);
    av1_points(w,y,p->film_grain.scaling_points_y);
    av1_bits(w,1,p->film_grain.chroma_scaling_from_luma);
    if (y && !p->film_grain.chroma_scaling_from_luma) {
        av1_points(w,u,p->film_grain.scaling_points_cb);
        av1_points(w,v,p->film_grain.scaling_points_cr);
    }
    av1_bits(w,2,p->film_grain.scaling_shift_minus8);
    UINT lag=p->film_grain.ar_coeff_lag,n=2*lag*(lag+1);
    av1_bits(w,2,lag);
    if (y) {
        for (UINT i=0;i<n;i++) av1_bits(w,8,p->film_grain.ar_coeffs_y[i]);
        n++;
    }
    if (u || p->film_grain.chroma_scaling_from_luma)
        for (UINT i=0;i<n;i++) av1_bits(w,8,p->film_grain.ar_coeffs_cb[i]);
    if (v || p->film_grain.chroma_scaling_from_luma)
        for (UINT i=0;i<n;i++) av1_bits(w,8,p->film_grain.ar_coeffs_cr[i]);
    av1_bits(w,2,p->film_grain.ar_coeff_shift_minus6);
    av1_bits(w,2,p->film_grain.grain_scale_shift);
    if (u) {
        av1_bits(w,8,p->film_grain.cb_mult);
        av1_bits(w,8,p->film_grain.cb_luma_mult);
        av1_bits(w,9,p->film_grain.cb_offset);
    }
    if (v) {
        av1_bits(w,8,p->film_grain.cr_mult);
        av1_bits(w,8,p->film_grain.cr_luma_mult);
        av1_bits(w,9,p->film_grain.cr_offset);
    }
    av1_bits(w,1,p->film_grain.overlap_flag);
    av1_bits(w,1,p->film_grain.clip_to_restricted_range);
}

static void av1_subexp(struct nal_writer *w,UINT n,UINT ref,UINT value)
{
    if (ref>=n || value>=n) { w->hr=E_INVALIDARG; return; }
    if (ref*2>n) { value=n-1-value; ref=n-1-ref; }
    if (value<=2*ref) value=value>=ref ? 2*(value-ref) : 2*(ref-value)-1;
    UINT start=0;
    for (UINT i=0;;i++) {
        UINT bits=i ? 2+i : 3,range=1u<<bits;
        if (n<=start+3*range) { av1_ns(w,n-start,value-start); return; }
        av1_bits(w,1,value>=start+range);
        if (value<start+range) { av1_bits(w,bits,value-start); return; }
        start+=range;
    }
}
static void av1_motion(struct nal_writer *w,const DXVA_PicParams_AV1 *p,const struct av1_reference *prev)
{
    for (UINT i=0;i<7;i++) {
        const DXVA_PicEntry_AV1 *e=&p->frame_refs[i];
        av1_bits(w,1,e->wmtype!=0);
        if (!e->wmtype) continue;
        av1_bits(w,1,e->wmtype==2);
        if (e->wmtype!=2) av1_bits(w,1,e->wmtype==1);
        static const BYTE order[]={2,3,4,5,0,1};
        for (UINT j=0;j<6;j++) {
            UINT k=order[j];
            if ((k>=4 && e->wmtype!=3) || (k>=2 && e->wmtype==1)) continue;
            UINT bits=12,shift=k<2 ? 10 : 1;
            if (e->wmtype==1) {
                bits=8+p->coding.high_precision_mv;
                shift=14-p->coding.high_precision_mv;
            }
            INT base=(k==2 || k==5) ? 65536 : 0;
            INT r=prev ? prev->motion[i][k] : base,limit=1<<bits;
            INT bias=limit-(base>>shift);
            av1_subexp(w,2*limit+1,(r>>shift)+bias,(e->wmmat[k]>>shift)+bias);
        }
    }
}
static INT av1_distance(UINT a,UINT b,UINT bits)
{
    UINT sign=1u<<(bits-1),delta=a-b;
    return (INT)(delta&(sign-1))-(INT)(delta&sign);
}
static BOOL av1_skip_allowed(const DXVA_PicParams_AV1 *p,const struct av1_state *s,const BYTE refs[7])
{
    UINT bits=p->order_hint_bits,forward=0;
    BOOL past=FALSE,future=FALSE;
    if (!bits || !p->coding.reference_mode) return FALSE;
    for (UINT i=0;i<7;i++) {
        UINT hint=s->refs[refs[i]].hint;
        INT d=av1_distance(hint,p->order_hint,bits);
        if (d>0) future=TRUE;
        if (d<0 && (!past || av1_distance(hint,forward,bits)>0)) { past=TRUE; forward=hint; }
    }
    if (!past || future) return past;
    for (UINT i=0;i<7;i++)
        if (av1_distance(s->refs[refs[i]].hint,forward,bits)<0) return TRUE;
    return FALSE;
}

/* DXVA supplies a texture map before the picture, not refresh_frame_flags.
 * Map each texture to one physical decoder slot. Duplicate or dead slots
 * are free even if the guest uses a different logical index for a texture. */
static UINT av1_live(const struct av1_state *s,const DXVA_PicParams_AV1 *p,BYTE map[8])
{
    UINT mask=0;
    for (UINT i=0;i<8;i++) {
        map[i]=255;
        BYTE id=p->RefFrameMapTextureIndex[i];
        if (id==255) continue;
        for (UINT j=0;j<8;j++) if (s->refs[j].texture==id) {
            map[i]=j;
            mask|=1u<<j;
            break;
        }
    }
    return mask;
}
static HRESULT av1_resolve(struct video_stream *stream,const DXVA_PicParams_AV1 *p)
{
    /* Wait for the next texture map when all eight references are live.
     * It identifies the vacated slot and whether this picture was retained.
     * Re-decode only if an early read has forced a zero refresh mask. */
    struct av1_state *s=stream->av1;
    if (!s->packet.data) return S_OK;
    BOOL kept=FALSE;
    if (p->format.frame_type) for (UINT i=0;i<8;i++)
        if (p->RefFrameMapTextureIndex[i]==s->pending.texture) kept=TRUE;
    UINT index=0;
    if (kept) {
        BYTE map[8];
        UINT mask=av1_live(s,p,map);
        if (mask==255) return E_INVALIDARG;
        while (mask&(1u<<index)) index++;
        UINT bit=s->refresh_bit+7-index;
        ((BYTE *)s->packet.data)[bit/8]|=128>>(bit%8);
    }
    HRESULT hr=S_OK;
    if (kept || (!s->submitted && !s->discarded)) {
        if (s->submitted) s->packet.timestamp=++stream->serial;
        if (!video_request(VIDEO_DECODE,&s->packet)) hr=E_FAIL;
        else {
            if (s->submitted || s->discarded) video_request(VIDEO_DROP_FRAME,&s->packet);
            if (kept) s->refs[index]=s->pending;
        }
    }
    heap_free(s->packet.data);
    s->packet.data=NULL;
    return hr;
}
static void av1_frame(struct nal_writer *w,const DXVA_PicParams_AV1 *p,
        struct av1_state *s,UINT *refresh,UINT *refresh_bit)
{
    UINT type=p->format.frame_type;
    BOOL intra=type==0 || type==2,resilient=type==0 || type==3;
    UINT upscaled=p->coding.superres ? p->max_width : p->width;
    BOOL resize=type==3 || upscaled!=p->max_width || p->height!=p->max_height;
    BYTE refs[7]={0},map[8];
    const struct av1_reference *prev=NULL;
    /* DXVA owns presentation order and reuses textures for show_existing.
     * Produce a host surface for every decoded frame, including hidden ones. */
    av1_bits(w,1,0);
    av1_bits(w,2,type);
    av1_bits(w,1,1);
    if (!resilient) av1_bits(w,1,0);
    av1_bits(w,1,p->coding.disable_cdf_update);
    av1_bits(w,1,p->coding.screen_content_tools);
    if (p->coding.screen_content_tools) av1_bits(w,1,p->coding.integer_mv);
    if (type!=3) av1_bits(w,1,resize);
    av1_bits(w,p->order_hint_bits,p->order_hint);
    if (!intra && !resilient) av1_bits(w,3,p->primary_ref_frame);
    *refresh=255;
    if (!resilient) {
        UINT live=av1_live(s,p,map);
        *refresh=(~live)&(live+1)&255;
        *refresh_bit=w->used*8+w->bits;
        av1_bits(w,8,*refresh);
    }
    if (!intra) {
        if (resilient && p->order_hint_bits)
            for (UINT i=0;i<8;i++) av1_bits(w,p->order_hint_bits,s->refs[i].hint);
        if (resilient) av1_live(s,p,map);
        if (p->order_hint_bits) av1_bits(w,1,0); /* explicit reference indexes */
        for (UINT i=0;i<7;i++) {
            UINT j=p->frame_refs[i].Index;
            if (j>7 || map[j]==255) { w->hr=E_INVALIDARG; return; }
            refs[i]=map[j];
            av1_bits(w,3,refs[i]);
        }
        if (p->primary_ref_frame<7) prev=&s->refs[refs[p->primary_ref_frame]];
        if (resize && !resilient) av1_bits(w,7,0);
    }
    if (resize) {
        av1_bits(w,16,upscaled-1);
        av1_bits(w,16,p->height-1);
    }
    av1_bits(w,1,p->coding.superres);
    if (p->coding.superres) av1_bits(w,3,p->superres_denom-9);
    av1_bits(w,1,0); /* render at decoded dimensions */
    if (intra) {
        if (p->coding.screen_content_tools && !p->coding.superres) av1_bits(w,1,p->coding.intrabc);
    } else {
        if (!p->coding.integer_mv) av1_bits(w,1,p->coding.high_precision_mv);
        av1_bits(w,1,p->interp_filter==4);
        if (p->interp_filter!=4) av1_bits(w,2,p->interp_filter);
        av1_bits(w,1,p->coding.switchable_motion_mode);
        if (!resilient && p->coding.enable_ref_frame_mvs) av1_bits(w,1,p->coding.use_ref_frame_mvs);
    }
    if (!p->coding.disable_cdf_update) av1_bits(w,1,p->coding.disable_frame_end_update_cdf);
    av1_tiles(w,p);
    av1_quantization(w,p);
    av1_filters(w,p);
    if (p->coding.tx_mode) av1_bits(w,1,p->coding.tx_mode==2);
    if (!intra) {
        av1_bits(w,1,p->coding.reference_mode);
        if (av1_skip_allowed(p,s,refs)) av1_bits(w,1,p->coding.skip_mode);
        if (!resilient) av1_bits(w,1,p->coding.warped_motion);
    }
    av1_bits(w,1,p->coding.reduced_tx_set);
    if (!intra) av1_motion(w,p,prev);
    av1_grain(w,p);
    av1_align(w);
    if (p->tiles.cols*p->tiles.rows>1) nal_byte(w,0); /* one complete tile group */
}

static HRESULT av1_decode(struct video_decoder *d,struct video_request *r)
{
    struct video_buffer *params=&d->buffers[VIDEO_PICTURE],*ctrl=&d->buffers[VIDEO_SLICE];
    if (params->used<sizeof(DXVA_PicParams_AV1)) return E_INVALIDARG;
    const DXVA_PicParams_AV1 *p=(void *)(params->data+params->offset);
    if (p->seq_profile || p->bitdepth!=8 || p->format.mono_chrome ||
        !p->format.subsampling_x || !p->format.subsampling_y) return DXGI_ERROR_UNSUPPORTED;
    UINT count=p->tiles.cols*p->tiles.rows;
    if (!p->width || !p->height || p->width>p->max_width || p->height>p->max_height ||
        p->max_width>65536 || p->max_height>65536 || p->order_hint_bits>8 ||
        p->primary_ref_frame>7 || p->CurrPicTextureIndex==255 ||
        !count || p->tiles.cols>64 || p->tiles.rows>64 || p->tiles.context_update_id>=count ||
        ctrl->used!=count*sizeof(DXVA_Tile_AV1)) return E_INVALIDARG;
    const DXVA_Tile_AV1 *tile=(void *)(ctrl->data+ctrl->offset);
    UINT length=4*(count-1);
    for (UINT i=0;i<count;i++) {
        if (tile[i].row!=i/p->tiles.cols || tile[i].column!=i%p->tiles.cols ||
            tile[i].DataOffset>d->length || !tile[i].DataSize ||
            tile[i].DataSize>d->length-tile[i].DataOffset ||
            tile[i].DataSize>UINT_MAX-length) return E_INVALIDARG;
        length+=tile[i].DataSize;
    }
    struct av1_state *s=d->stream->av1;
    HRESULT hr=av1_resolve(d->stream,p);
    if (FAILED(hr)) return hr;
    struct nal_writer h={0},w={0};
    av1_obu(&w,2,0); /* temporal delimiter */
    if (!p->format.frame_type) {
        r->flags=VIDEO_KEY_FRAME;
        av1_sequence(&h,p);
        av1_obu(&w,1,h.used);
        for (UINT i=0;i<h.used;i++) nal_byte(&w,h.data[i]);
        h.used=0;
    }
    UINT refresh=0,bit=0;
    av1_frame(&h,p,s,&refresh,&bit);
    if (length>UINT_MAX-h.used) h.hr=E_OUTOFMEMORY;
    av1_obu(&w,6,h.used+length);
    bit+=w.used*8;
    for (UINT i=0;i<h.used;i++) nal_byte(&w,h.data[i]);
    heap_free(h.data);
    if (FAILED(h.hr) || FAILED(w.hr) || length>UINT_MAX-w.used) {
        heap_free(w.data);
        return FAILED(h.hr) ? h.hr : FAILED(w.hr) ? w.hr : E_OUTOFMEMORY;
    }
    length+=w.used;
    BYTE *packet=heap_alloc(length);
    if (!packet) { heap_free(w.data); return E_OUTOFMEMORY; }
    memcpy(packet,w.data,w.used);
    heap_free(w.data);
    BYTE *dst=packet+w.used;
    for (UINT i=0;i<count;i++) {
        if (i+1<count) {
            UINT size=tile[i].DataSize-1;
            memcpy(dst,&size,4);
            dst+=4;
        }
        memcpy(dst,d->packet+tile[i].DataOffset,tile[i].DataSize);
        dst+=tile[i].DataSize;
    }
    struct video_request q=*r;
    q.data=packet;
    q.length=length;
    struct av1_reference current={.texture=p->CurrPicTextureIndex,.hint=p->order_hint};
    for (UINT i=0;i<7;i++) {
        if (p->frame_refs[i].wmtype) memcpy(current.motion[i],p->frame_refs[i].wmmat,sizeof(current.motion[i]));
        else current.motion[i][2]=current.motion[i][5]=65536;
    }
    if (refresh) {
        if (!video_request(VIDEO_DECODE,&q)) { heap_free(packet); return E_FAIL; }
        for (UINT i=0;i<8;i++) {
            if (refresh&(1u<<i)) s->refs[i]=current;
            else if (s->refs[i].texture==current.texture) s->refs[i].texture=255;
        }
        heap_free(packet);
    } else {
        s->pending=current;
        s->packet=q;
        s->submitted=s->discarded=FALSE;
        s->refresh_bit=bit;
    }
    return S_OK;
}
