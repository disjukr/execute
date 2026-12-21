/* HEVC Main DXVA pictures to Annex B. The client submits slice NALs and
 * decoded parameter values, without VPS/SPS/PPS NALs.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static void hevc_start(struct nal_writer *w,UINT type)
{
    nal_start(w,type<<1);
    nal_bits(w,8,1); /* layer 0, nuh_temporal_id_plus1 */
}
static void hevc_profile(struct nal_writer *w,UINT pixels)
{
    nal_bits(w,8,1); /* Main, main tier */
    nal_bits(w,32,0x60000000); /* Main and Main 10 compatible */
    nal_bits(w,16,0x9000); /* progressive, frame only */
    nal_bits(w,32,0);
    nal_bits(w,8,pixels<=2228224 ? 123 : pixels<=8912896 ? 153 : 186);
}
static void hevc_ordering(struct nal_writer *w,const DXVA_PicParams_HEVC *p)
{
    /* The DXVA client already requests surfaces in display order. Host
     * output must be available without waiting for another input packet. */
    nal_bits(w,1,0);
    nal_ue(w,p->sps_max_dec_pic_buffering_minus1);
    nal_ue(w,0);
    nal_ue(w,0);
}
static void hevc_vps(struct nal_writer *w,const DXVA_PicParams_HEVC *p,UINT pixels)
{
    hevc_start(w,32);
    nal_bits(w,4,0); /* video_parameter_set_id */
    nal_bits(w,2,3);
    nal_bits(w,6,0); /* one layer */
    nal_bits(w,4,1); /* one temporal sublayer, nested */
    nal_bits(w,16,0xffff);
    hevc_profile(w,pixels);
    hevc_ordering(w,p);
    nal_bits(w,6,0);
    nal_ue(w,0);
    nal_bits(w,2,0); /* timing, extension */
    nal_end(w);
}
static void hevc_sps(struct nal_writer *w,const DXVA_PicParams_HEVC *p,UINT width,UINT height)
{
    hevc_start(w,33);
    nal_bits(w,8,1); /* VPS 0, one temporal sublayer, nested */
    hevc_profile(w,width*height);
    nal_ue(w,0);
    nal_ue(w,1); /* 4:2:0 */
    nal_ue(w,width);
    nal_ue(w,height);
    nal_bits(w,1,0); /* DXVA output is the entire coded picture */
    nal_ue(w,0);
    nal_ue(w,0);
    nal_ue(w,p->log2_max_pic_order_cnt_lsb_minus4);
    hevc_ordering(w,p);
    nal_ue(w,p->log2_min_luma_coding_block_size_minus3);
    nal_ue(w,p->log2_diff_max_min_luma_coding_block_size);
    nal_ue(w,p->log2_min_transform_block_size_minus2);
    nal_ue(w,p->log2_diff_max_min_transform_block_size);
    nal_ue(w,p->max_transform_hierarchy_depth_inter);
    nal_ue(w,p->max_transform_hierarchy_depth_intra);
    nal_bits(w,1,p->scaling_list_enabled_flag);
    if (p->scaling_list_enabled_flag) nal_bits(w,1,0); /* signal matrices in PPS */
    nal_bits(w,1,p->amp_enabled_flag);
    nal_bits(w,1,p->sample_adaptive_offset_enabled_flag);
    nal_bits(w,1,p->pcm_enabled_flag);
    if (p->pcm_enabled_flag) {
        nal_bits(w,4,p->pcm_sample_bit_depth_luma_minus1);
        nal_bits(w,4,p->pcm_sample_bit_depth_chroma_minus1);
        nal_ue(w,p->log2_min_pcm_luma_coding_block_size_minus3);
        nal_ue(w,p->log2_diff_max_min_pcm_luma_coding_block_size);
        nal_bits(w,1,p->pcm_loop_filter_disabled_flag);
    }
    nal_ue(w,0); /* short-term sets supplied inline in slice headers */
    nal_bits(w,1,p->long_term_ref_pics_present_flag);
    if (p->long_term_ref_pics_present_flag) nal_ue(w,0);
    nal_bits(w,1,p->sps_temporal_mvp_enabled_flag);
    nal_bits(w,1,p->strong_intra_smoothing_enabled_flag);
    nal_bits(w,2,0); /* VUI, extension */
    nal_end(w);
}
static void hevc_scaling_lists(struct nal_writer *w,const DXVA_Qmatrix_HEVC *qm)
{
    for (UINT size=0;size<4;size++) {
        for (UINT i=0;i<(size==3 ? 2 : 6);i++) {
            const BYTE *list=size==0 ? qm->ucScalingLists0[i] : size==1 ? qm->ucScalingLists1[i] :
                             size==2 ? qm->ucScalingLists2[i] : qm->ucScalingLists3[i];
            nal_bits(w,1,1); /* explicit coefficients, in diagonal scan order */
            int last=8;
            if (size>=2) {
                last=size==2 ? qm->ucScalingListDCCoefSizeID2[i] : qm->ucScalingListDCCoefSizeID3[i];
                nal_se(w,last-8);
            }
            for (UINT j=0;j<(size ? 64 : 16);j++) {
                nal_se(w,((list[j]-last+128)&255)-128);
                last=list[j];
            }
        }
    }
}
static void hevc_pps(struct nal_writer *w,const DXVA_PicParams_HEVC *p,UINT id,const DXVA_Qmatrix_HEVC *qm)
{
    hevc_start(w,34);
    nal_ue(w,id);
    nal_ue(w,0);
    nal_bits(w,1,p->dependent_slice_segments_enabled_flag);
    nal_bits(w,1,p->output_flag_present_flag);
    nal_bits(w,3,p->num_extra_slice_header_bits);
    nal_bits(w,1,p->sign_data_hiding_enabled_flag);
    nal_bits(w,1,p->cabac_init_present_flag);
    nal_ue(w,p->num_ref_idx_l0_default_active_minus1);
    nal_ue(w,p->num_ref_idx_l1_default_active_minus1);
    nal_se(w,p->init_qp_minus26);
    nal_bits(w,1,p->constrained_intra_pred_flag);
    nal_bits(w,1,p->transform_skip_enabled_flag);
    nal_bits(w,1,p->cu_qp_delta_enabled_flag);
    if (p->cu_qp_delta_enabled_flag) nal_ue(w,p->diff_cu_qp_delta_depth);
    nal_se(w,p->pps_cb_qp_offset);
    nal_se(w,p->pps_cr_qp_offset);
    nal_bits(w,1,p->pps_slice_chroma_qp_offsets_present_flag);
    nal_bits(w,1,p->weighted_pred_flag);
    nal_bits(w,1,p->weighted_bipred_flag);
    nal_bits(w,1,p->transquant_bypass_enabled_flag);
    nal_bits(w,1,p->tiles_enabled_flag);
    nal_bits(w,1,p->entropy_coding_sync_enabled_flag);
    if (p->tiles_enabled_flag) {
        nal_ue(w,p->num_tile_columns_minus1);
        nal_ue(w,p->num_tile_rows_minus1);
        nal_bits(w,1,p->uniform_spacing_flag);
        if (!p->uniform_spacing_flag) {
            for (UINT i=0;i<p->num_tile_columns_minus1;i++) nal_ue(w,p->column_width_minus1[i]);
            for (UINT i=0;i<p->num_tile_rows_minus1;i++) nal_ue(w,p->row_height_minus1[i]);
        }
        nal_bits(w,1,p->loop_filter_across_tiles_enabled_flag);
    }
    nal_bits(w,1,p->pps_loop_filter_across_slices_enabled_flag);
    nal_bits(w,1,1); /* deblocking_filter_control_present_flag */
    nal_bits(w,1,p->deblocking_filter_override_enabled_flag);
    nal_bits(w,1,p->pps_deblocking_filter_disabled_flag);
    if (!p->pps_deblocking_filter_disabled_flag) {
        nal_se(w,p->pps_beta_offset_div2);
        nal_se(w,p->pps_tc_offset_div2);
    }
    nal_bits(w,1,qm!=NULL);
    if (qm) hevc_scaling_lists(w,qm);
    nal_bits(w,1,p->lists_modification_present_flag);
    nal_ue(w,p->log2_parallel_merge_level_minus2);
    nal_bits(w,1,p->slice_segment_header_extension_present_flag);
    nal_bits(w,1,0);
    nal_end(w);
}
static HRESULT hevc_decode(struct video_decoder *d,struct video_request *r)
{
    const struct video_buffer *params=&d->buffers[VIDEO_PICTURE],*matrix=&d->buffers[VIDEO_MATRIX];
    const BYTE *nal=nal_first(d->packet,d->length);
    if (!nal || d->packet+d->length-nal<3 || (nal[0]&0x81) || nal[1]>7 || !nal[1] ||
        params->used<sizeof(DXVA_PicParams_HEVC)) return E_INVALIDARG;
    const DXVA_PicParams_HEVC *p=(void *)(params->data+params->offset);
    if (p->chroma_format_idc!=1 || p->bit_depth_luma_minus8 || p->bit_depth_chroma_minus8 ||
        p->num_short_term_ref_pic_sets || p->num_long_term_ref_pics_sps) return DXGI_ERROR_UNSUPPORTED;
    if (p->log2_min_luma_coding_block_size_minus3>3 || p->log2_max_pic_order_cnt_lsb_minus4>12 ||
        p->sps_max_dec_pic_buffering_minus1>15 || p->num_tile_columns_minus1>19 ||
        p->num_tile_rows_minus1>21) return E_INVALIDARG;
    const UINT shift=p->log2_min_luma_coding_block_size_minus3+3;
    const UINT width=p->PicWidthInMinCbsY<<shift,height=p->PicHeightInMinCbsY<<shift;
    if (width!=d->stream->width || height!=d->stream->height) return E_INVALIDARG;
    const UINT type=nal[0]>>1;
    if (type>21) return E_INVALIDARG;
    struct nal_reader slice={.p=nal+2,.end=d->packet+d->length};
    if (!nal_read(&slice,1)) return E_INVALIDARG;
    if (type>=16) nal_read(&slice,1); /* no_output_of_prior_pics_flag */
    UINT id=nal_read_ue(&slice);
    if (slice.failed || id>63) return E_INVALIDARG;
    const DXVA_Qmatrix_HEVC *qm=NULL;
    if (p->scaling_list_enabled_flag) {
        if (matrix->used<sizeof(*qm)) return E_INVALIDARG;
        qm=(void *)(matrix->data+matrix->offset);
    }
    struct nal_writer w={0};
    if (type>=16) {
        r->flags=VIDEO_KEY_FRAME;
        hevc_vps(&w,p,width*height);
        hevc_sps(&w,p,width,height);
    }
    hevc_pps(&w,p,id,qm);
    return nal_submit(&w,r);
}
