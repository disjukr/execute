/* H.264 7.3.2.1 and 7.3.2.2. DXVA short slices include emulation
 * prevention bytes and a PPS id, but no SPS or PPS NALs.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static void avc_sps(struct nal_writer *w,const DXVA_PicParams_H264 *p,UINT width,UINT height)
{
    const UINT columns=p->wFrameWidthInMbsMinus1+1,rows=p->wFrameHeightInMbsMinus1+1;
    const UINT right=(columns*16-width)/2,bottom=(rows*16-height)/2;
    nal_start(w,0x67);
    nal_bits(w,8,100); /* High, 8-bit 4:2:0 */
    nal_bits(w,8,0);
    nal_bits(w,8,columns*rows<=3600 ? 31 : columns*rows<=8704 ? 42 : 52);
    nal_ue(w,0); /* seq_parameter_set_id */
    nal_ue(w,1);
    nal_ue(w,0);
    nal_ue(w,0);
    nal_bits(w,2,0); /* bypass, scaling matrix */
    nal_ue(w,p->log2_max_frame_num_minus4);
    nal_ue(w,p->pic_order_cnt_type);
    if (!p->pic_order_cnt_type) nal_ue(w,p->log2_max_pic_order_cnt_lsb_minus4);
    nal_ue(w,p->num_ref_frames);
    nal_bits(w,1,0);
    nal_ue(w,columns-1);
    nal_ue(w,rows-1);
    nal_bits(w,1,1);
    nal_bits(w,1,p->direct_8x8_inference_flag);
    nal_bits(w,1,!!(right||bottom));
    if (right||bottom) {
        nal_ue(w,0); nal_ue(w,right);
        nal_ue(w,0); nal_ue(w,bottom);
    }
    /* The DXVA client already reorders its output surfaces. Ask for
     * immediate delivery to avoid blocking on a subsequent submission. */
    nal_bits(w,1,1);
    nal_bits(w,8,0);
    nal_bits(w,1,1);
    nal_bits(w,1,1);
    nal_ue(w,0); nal_ue(w,0);
    nal_ue(w,16); nal_ue(w,16);
    nal_ue(w,0);
    nal_ue(w,max(1u,p->num_ref_frames));
    nal_end(w);
}
static void avc_pps(struct nal_writer *w,const DXVA_PicParams_H264 *p,UINT id,const DXVA_Qmatrix_H264 *qm)
{
    nal_start(w,0x68);
    nal_ue(w,id);
    nal_ue(w,0);
    nal_bits(w,1,p->entropy_coding_mode_flag);
    nal_bits(w,1,p->pic_order_present_flag);
    nal_ue(w,0);
    nal_ue(w,p->num_ref_idx_l0_active_minus1);
    nal_ue(w,p->num_ref_idx_l1_active_minus1);
    nal_bits(w,1,p->weighted_pred_flag);
    nal_bits(w,2,p->weighted_bipred_idc);
    nal_se(w,p->pic_init_qp_minus26);
    nal_se(w,p->pic_init_qs_minus26);
    nal_se(w,p->chroma_qp_index_offset);
    nal_bits(w,1,p->deblocking_filter_control_present_flag);
    nal_bits(w,1,p->constrained_intra_pred_flag);
    nal_bits(w,1,p->redundant_pic_cnt_present_flag);
    nal_bits(w,1,p->transform_8x8_mode_flag);
    BOOL custom=FALSE;
    const UINT count=p->transform_8x8_mode_flag ? 8 : 6;
    if (qm) for (UINT i=0;i<count;i++) {
        const BYTE *list=i<6 ? qm->bScalingLists4x4[i] : qm->bScalingLists8x8[i-6];
        for (UINT j=0;j<(i<6 ? 16 : 64);j++) if (list[j]!=16) custom=TRUE;
    }
    nal_bits(w,1,custom);
    if (custom) for (UINT i=0;i<count;i++) {
        const BYTE *list=i<6 ? qm->bScalingLists4x4[i] : qm->bScalingLists8x8[i-6];
        nal_bits(w,1,1);
        int last=8;
        for (UINT j=0;j<(i<6 ? 16 : 64);j++) {
            int scale=list[j];
            nal_se(w,((scale-last+128)&255)-128);
            if (!scale) break;
            last=scale;
        }
    }
    nal_se(w,p->second_chroma_qp_index_offset);
    nal_end(w);
}
static HRESULT avc_decode(struct video_decoder *d,struct video_request *r)
{
    const struct video_buffer *params=&d->buffers[VIDEO_PICTURE],*matrix=&d->buffers[VIDEO_MATRIX];
    const BYTE *nal=nal_first(d->packet,d->length);
    if (!nal || (*nal&0x80) || params->used<offsetof(DXVA_PicParams_H264,SliceGroupMap)) return E_INVALIDARG;
    const DXVA_PicParams_H264 *p=(void *)(params->data+params->offset);
    const DXVA_Qmatrix_H264 *qm=matrix->used>=sizeof(*qm) ? (void *)(matrix->data+matrix->offset) : NULL;
    if (p->chroma_format_idc!=1 || p->bit_depth_luma_minus8 || p->bit_depth_chroma_minus8 ||
        p->num_slice_groups_minus1 || !p->frame_mbs_only_flag || p->field_pic_flag ||
        (p->pic_order_cnt_type!=0 && p->pic_order_cnt_type!=2)) return DXGI_ERROR_UNSUPPORTED;
    const UINT columns=p->wFrameWidthInMbsMinus1+1,rows=p->wFrameHeightInMbsMinus1+1;
    if (columns!=(d->stream->width+15)/16 || rows!=(d->stream->height+15)/16 ||
        p->num_ref_frames>16 || p->log2_max_frame_num_minus4>12 ||
        (!p->pic_order_cnt_type && p->log2_max_pic_order_cnt_lsb_minus4>12)) return E_INVALIDARG;
    const UINT type=*nal&31;
    if (type!=1 && type!=5) return E_INVALIDARG;
    struct nal_reader slice={.p=nal+1,.end=d->packet+d->length};
    nal_read_ue(&slice); /* first_mb_in_slice */
    nal_read_ue(&slice); /* slice_type */
    UINT pps_id=nal_read_ue(&slice);
    if (slice.failed || pps_id>255) return E_INVALIDARG;
    struct nal_writer w={0};
    if (type==5) {
        r->flags=VIDEO_KEY_FRAME;
        avc_sps(&w,p,d->stream->width,d->stream->height);
    }
    avc_pps(&w,p,pps_id,qm);
    return nal_submit(&w,r);
}
