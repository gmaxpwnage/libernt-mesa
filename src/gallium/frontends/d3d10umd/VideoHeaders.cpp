/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

/*
 * VideoHeaders.cpp --
 *    Makes a stream out of the pictures that an application sends to a decoder.
 *
 *    The names of the syntax elements are those of ITU-T H.264 and H.265, section 7.3.
 */

#include "VideoHeaders.h"

#include <assert.h>
#include <string.h>

#define UNUSED_ENTRY 0xff

/* Writes a NAL unit, with the bytes in between that keep start codes out of it. */
class Writer
{
   uint8_t *data;
   size_t size;
   size_t used;
   unsigned zeros;
   unsigned current;
   unsigned count;
   bool failed;

   void Raw(uint8_t value)
   {
      if (used == size) {
         failed = true;
         return;
      }
      data[used++] = value;
   }

   void Byte(uint8_t value)
   {
      if (zeros >= 2 && value <= 3) {
         Raw(3);
         zeros = 0;
      }
      Raw(value);
      zeros = value ? 0 : zeros + 1;
   }

public:
   Writer(uint8_t *out, size_t out_size)
      : data(out), size(out_size), used(0), zeros(0), current(0), count(0), failed(false)
   {
   }

   void Start(const uint8_t *header, unsigned header_size)
   {
      assert(!count);
      Raw(0);
      Raw(0);
      Raw(0);
      Raw(1);
      zeros = 0;
      for (unsigned i = 0; i < header_size; i++)
         Byte(header[i]);
   }

   void U(unsigned bits, uint32_t value)
   {
      assert(bits <= 32);
      while (bits--) {
         current = current << 1 | ((value >> bits) & 1);
         if (++count == 8) {
            Byte((uint8_t)current);
            current = count = 0;
         }
      }
   }

   void Ue(uint32_t value)
   {
      assert(value != UINT32_MAX);
      const uint32_t code = value + 1;
      unsigned bits = 0;

      while (code >> bits >> 1)
         bits++;
      U(bits, 0);
      U(bits + 1, code);
   }

   void Se(int32_t value)
   {
      Ue(value > 0 ? 2 * (uint32_t)value - 1 : 2 * (uint32_t)-value);
   }

   /* A one and then zeros to the end of the byte: the end of a header, and of the unit */
   void Trailing()
   {
      U(1, 1);
      while (count)
         U(1, 0);
   }

   /* Bytes that already have what Byte() adds. The last byte before them is not zero. */
   void Append(const uint8_t *source, size_t bytes)
   {
      assert(!count && !zeros);
      if (failed || bytes > size - used) {
         failed = true;
         return;
      }
      memcpy(data + used, source, bytes);
      used += bytes;
   }

   size_t Finish()
   {
      assert(!count);
      return failed ? 0 : used;
   }
};

/* Reads a NAL unit without the bytes that keep start codes out of it. */
class Reader
{
   const uint8_t *data;
   size_t size;
   size_t next;
   unsigned zeros;
   unsigned current;
   unsigned left;
   bool failed;

public:
   Reader(const uint8_t *in, size_t in_size) : data(in), size(in_size), next(0), zeros(0), current(0), left(0), failed(false)
   {
   }

   uint32_t U(unsigned bits)
   {
      uint32_t value = 0;

      assert(bits <= 32);
      while (bits--) {
         if (!left) {
            if (zeros >= 2 && next < size && data[next] == 3) {
               next++;
               zeros = 0;
            }
            if (next >= size) {
               failed = true;
               return 0;
            }
            current = data[next++];
            zeros = current ? 0 : zeros + 1;
            left = 8;
         }
         value = value << 1 | ((current >> --left) & 1);
      }
      return value;
   }

   uint32_t Ue()
   {
      unsigned zero_bits = 0;

      while (!U(1)) {
         if (failed || ++zero_bits == 32) {
            failed = true;
            return 0;
         }
      }
      return (1u << zero_bits) - 1 + U(zero_bits);
   }

   /* Goes to the next byte, after the one and the zeros that end a header */
   void Align()
   {
      if (!U(1))
         failed = true;
      left = 0;
   }

   const uint8_t *Rest(size_t *bytes) const
   {
      assert(!left);
      *bytes = size - next;
      return data + next;
   }

   void Fail() { failed = true; }
   bool Failed() const { return failed; }
};

/* Takes over a header from one unit to another, element by element. */
struct Copier
{
   Reader *reader;
   Writer *writer;

   uint32_t U(unsigned bits)
   {
      const uint32_t value = reader->U(bits);

      writer->U(bits, value);
      return value;
   }

   /* Signed elements have the same form */
   uint32_t Ue()
   {
      const uint32_t value = reader->Ue();

      writer->Ue(value);
      return value;
   }
};

static unsigned
CeilLog2(unsigned value)
{
   unsigned bits = 0;

   while ((1u << bits) < value)
      bits++;
   return bits;
}

bool
H264Describable(const DXVA_PicParams_H264 *pPicture)
{
   /* TODO: pic_order_cnt_type 1 needs offsets from the sequence header, which the structure lacks. So do slice groups. */
   return pPicture->chroma_format_idc == 1 && !pPicture->bit_depth_luma_minus8 && !pPicture->bit_depth_chroma_minus8 &&
          !pPicture->residual_colour_transform_flag && !pPicture->sp_for_switch_flag &&
          !pPicture->num_slice_groups_minus1 && (pPicture->pic_order_cnt_type == 0 || pPicture->pic_order_cnt_type == 2) &&
          pPicture->num_ref_frames <= 16 && pPicture->log2_max_frame_num_minus4 <= 12 &&
          pPicture->log2_max_pic_order_cnt_lsb_minus4 <= 12 && pPicture->num_ref_idx_l0_active_minus1 < 32 &&
          pPicture->num_ref_idx_l1_active_minus1 < 32;
}

int
H264SliceParameterSet(const uint8_t *data, size_t size)
{
   if (size < 2)
      return -1;
   Reader reader(data + 1, size - 1);
   reader.Ue(); /* first_mb_in_slice */
   reader.Ue(); /* slice_type */
   const uint32_t id = reader.Ue();
   return reader.Failed() || id > 255 ? -1 : (int)id;
}

/* The lowest level that the sizes and the number of reference pictures allow, but one that leaves the rest free. */
static unsigned
H264Level(const DXVA_PicParams_H264 *pPicture)
{
   static const struct {
      unsigned level, frame, buffer;
   } levels[] = {
      { 41, 8192, 32768 }, { 50, 22080, 110400 }, { 51, 36864, 184320 },
   };
   const unsigned frame = (pPicture->wFrameWidthInMbsMinus1 + 1u) * (pPicture->wFrameHeightInMbsMinus1 + 1u);

   for (const auto &level : levels) {
      if (frame <= level.frame && frame * pPicture->num_ref_frames <= level.buffer)
         return level.level;
   }
   return 52;
}

size_t
H264SequenceHeader(const DXVA_PicParams_H264 *pPicture, uint8_t *out, size_t size)
{
   static const uint8_t header[] = { 3 << 5 | 7 };
   Writer writer(out, size);

   assert(H264Describable(pPicture));
   writer.Start(header, sizeof header);
   writer.U(8, 100); /* profile_idc: High, which allows everything that the structures describe */
   writer.U(8, 0);
   writer.U(8, H264Level(pPicture));
   writer.Ue(0); /* seq_parameter_set_id */
   writer.Ue(pPicture->chroma_format_idc);
   writer.Ue(pPicture->bit_depth_luma_minus8);
   writer.Ue(pPicture->bit_depth_chroma_minus8);
   writer.U(1, 0); /* qpprime_y_zero_transform_bypass_flag */
   writer.U(1, 0); /* seq_scaling_matrix_present_flag: see H264PictureHeader */
   writer.Ue(pPicture->log2_max_frame_num_minus4);
   writer.Ue(pPicture->pic_order_cnt_type);
   if (!pPicture->pic_order_cnt_type)
      writer.Ue(pPicture->log2_max_pic_order_cnt_lsb_minus4);
   writer.Ue(pPicture->num_ref_frames);
   writer.U(1, 1); /* gaps_in_frame_num_value_allowed_flag: unknown, and only matters if there are gaps */
   writer.Ue(pPicture->wFrameWidthInMbsMinus1);
   /* The structure has the height of a frame */
   writer.Ue(pPicture->frame_mbs_only_flag ? pPicture->wFrameHeightInMbsMinus1
                                           : (pPicture->wFrameHeightInMbsMinus1 + 1u) / 2 - 1);
   writer.U(1, pPicture->frame_mbs_only_flag);
   if (!pPicture->frame_mbs_only_flag)
      writer.U(1, pPicture->MbaffFrameFlag);
   writer.U(1, pPicture->direct_8x8_inference_flag);
   writer.U(1, 0); /* frame_cropping_flag */
   writer.U(1, 0); /* vui_parameters_present_flag */
   writer.Trailing();
   return writer.Finish();
}

static void
H264ScalingList(Writer *writer, const UCHAR *list, unsigned count)
{
   int last = 8;

   writer->U(1, 1); /* pic_scaling_list_present_flag */
   for (unsigned i = 0; i < count; i++) {
      /* A zero would mean that the rest repeats the last one */
      const int value = list[i] ? list[i] : 1;

      writer->Se((int8_t)(value - last));
      last = value;
   }
}

size_t
H264PictureHeader(const DXVA_PicParams_H264 *pPicture, const DXVA_Qmatrix_H264 *pMatrix, unsigned id, uint8_t *out,
                  size_t size)
{
   static const uint8_t header[] = { 3 << 5 | 8 };
   Writer writer(out, size);

   assert(H264Describable(pPicture));
   writer.Start(header, sizeof header);
   writer.Ue(id);
   writer.Ue(0); /* seq_parameter_set_id */
   writer.U(1, pPicture->entropy_coding_mode_flag);
   writer.U(1, pPicture->pic_order_present_flag);
   writer.Ue(0); /* num_slice_groups_minus1 */
   writer.Ue(pPicture->num_ref_idx_l0_active_minus1);
   writer.Ue(pPicture->num_ref_idx_l1_active_minus1);
   writer.U(1, pPicture->weighted_pred_flag);
   writer.U(2, pPicture->weighted_bipred_idc);
   writer.Se(pPicture->pic_init_qp_minus26);
   writer.Se(pPicture->pic_init_qs_minus26);
   writer.Se(pPicture->chroma_qp_index_offset);
   writer.U(1, pPicture->deblocking_filter_control_present_flag);
   writer.U(1, pPicture->constrained_intra_pred_flag);
   writer.U(1, pPicture->redundant_pic_cnt_present_flag);
   writer.U(1, pPicture->transform_8x8_mode_flag);
   writer.U(1, pMatrix != NULL); /* pic_scaling_matrix_present_flag */
   if (pMatrix) {
      for (const auto &list : pMatrix->bScalingLists4x4)
         H264ScalingList(&writer, list, 16);
      if (pPicture->transform_8x8_mode_flag) {
         for (const auto &list : pMatrix->bScalingLists8x8)
            H264ScalingList(&writer, list, 64);
      }
   }
   writer.Se(pPicture->second_chroma_qp_index_offset);
   writer.Trailing();
   return writer.Finish();
}

bool
HevcDescribable(const DXVA_PicParams_HEVC *pPicture)
{
   const unsigned depth = pPicture->bit_depth_luma_minus8;

   return pPicture->chroma_format_idc == 1 && !pPicture->separate_colour_plane_flag && (depth == 0 || depth == 2) &&
          pPicture->bit_depth_chroma_minus8 == depth && pPicture->PicWidthInMinCbsY && pPicture->PicHeightInMinCbsY &&
          pPicture->log2_min_luma_coding_block_size_minus3 <= 3 && pPicture->log2_diff_max_min_luma_coding_block_size <= 3 &&
          pPicture->log2_max_pic_order_cnt_lsb_minus4 <= 12 && pPicture->sps_max_dec_pic_buffering_minus1 <= 15 &&
          pPicture->num_ref_idx_l0_default_active_minus1 <= 14 && pPicture->num_ref_idx_l1_default_active_minus1 <= 14 &&
          pPicture->num_short_term_ref_pic_sets <= 64 && pPicture->num_long_term_ref_pics_sps <= 32 &&
          (!pPicture->tiles_enabled_flag || (pPicture->num_tile_columns_minus1 < 20 && pPicture->num_tile_rows_minus1 < 22));
}

static bool
HevcRandomAccess(unsigned type)
{
   return type >= 16 && type <= 23;
}

int
HevcSliceParameterSet(const uint8_t *data, size_t size)
{
   if (size < 3)
      return -1;
   Reader reader(data + 2, size - 2);
   reader.U(1); /* first_slice_segment_in_pic_flag */
   if (HevcRandomAccess((data[0] >> 1) & 0x3f))
      reader.U(1); /* no_output_of_prior_pics_flag */
   const uint32_t id = reader.Ue();
   return reader.Failed() || id > 63 ? -1 : (int)id;
}

/* Slices keep the number of their temporal layer, so the headers allow all seven. */
#define HEVC_LAYERS 7

static void
HevcProfile(Writer *writer, const DXVA_PicParams_HEVC *pPicture)
{
   static const struct {
      unsigned level, picture;
   } levels[] = {
      { 123, 2228224 }, { 153, 8912896 }, { 183, 35651584 },
   };
   const unsigned block = 8u << pPicture->log2_min_luma_coding_block_size_minus3;
   const unsigned picture = pPicture->PicWidthInMinCbsY * block * pPicture->PicHeightInMinCbsY * block;
   const unsigned pictures = pPicture->sps_max_dec_pic_buffering_minus1 + 1;
   const unsigned profile = pPicture->bit_depth_luma_minus8 ? 2 : 1;
   unsigned number = 186;

   for (const auto &level : levels) {
      /* Small pictures may have more references: A.4.2 */
      const unsigned limit = picture <= level.picture / 4       ? 16
                             : picture <= level.picture / 2     ? 12
                             : picture <= level.picture / 4 * 3 ? 8
                                                                : 6;
      if (picture <= level.picture && pictures <= limit) {
         number = level.level;
         break;
      }
   }
   writer->U(8, profile); /* general_profile_space, general_tier_flag, general_profile_idc */
   /* general_profile_compatibility_flag: what decodes the first profile also decodes the second */
   writer->U(32, profile == 1 ? 0x60000000 : 0x20000000);
   writer->U(4, 9);       /* progressive, and only frames */
   writer->U(32, 0);
   writer->U(12, 0);
   writer->U(8, number);
   writer->U(2 * 8, 0);   /* No profile and level of their own for the lower layers, and padding */
}

static void
HevcBuffering(Writer *writer, const DXVA_PicParams_HEVC *pPicture)
{
   writer->U(1, 0); /* sub_layer_ordering_info_present_flag: one for all */
   writer->Ue(pPicture->sps_max_dec_pic_buffering_minus1);
   writer->Ue(pPicture->NoPicReorderingFlag ? 0 : pPicture->sps_max_dec_pic_buffering_minus1);
   writer->Ue(0);   /* sps_max_latency_increase_plus1 */
}

size_t
HevcSequenceHeader(const DXVA_PicParams_HEVC *pPicture, uint8_t *out, size_t size)
{
   static const uint8_t video_header[] = { 32 << 1, 1 }, sequence_header[] = { 33 << 1, 1 };
   const unsigned block = 8u << pPicture->log2_min_luma_coding_block_size_minus3;
   Writer writer(out, size);

   assert(HevcDescribable(pPicture));
   writer.Start(video_header, sizeof video_header);
   writer.U(4, 0);      /* vps_video_parameter_set_id */
   writer.U(2, 3);      /* vps_base_layer_internal_flag, vps_base_layer_available_flag */
   writer.U(6, 0);      /* vps_max_layers_minus1 */
   writer.U(3, HEVC_LAYERS - 1);
   writer.U(1, 0);      /* vps_temporal_id_nesting_flag */
   writer.U(16, 0xffff);
   HevcProfile(&writer, pPicture);
   HevcBuffering(&writer, pPicture);
   writer.U(6, 0);      /* vps_max_layer_id */
   writer.Ue(0);        /* vps_num_layer_sets_minus1 */
   writer.U(1, 0);      /* vps_timing_info_present_flag */
   writer.U(1, 0);      /* vps_extension_flag */
   writer.Trailing();

   writer.Start(sequence_header, sizeof sequence_header);
   writer.U(4, 0);      /* sps_video_parameter_set_id */
   writer.U(3, HEVC_LAYERS - 1);
   writer.U(1, 0);      /* sps_temporal_id_nesting_flag */
   HevcProfile(&writer, pPicture);
   writer.Ue(0);        /* sps_seq_parameter_set_id */
   writer.Ue(pPicture->chroma_format_idc);
   writer.Ue(pPicture->PicWidthInMinCbsY * block);
   writer.Ue(pPicture->PicHeightInMinCbsY * block);
   writer.U(1, 0);      /* conformance_window_flag */
   writer.Ue(pPicture->bit_depth_luma_minus8);
   writer.Ue(pPicture->bit_depth_chroma_minus8);
   writer.Ue(pPicture->log2_max_pic_order_cnt_lsb_minus4);
   HevcBuffering(&writer, pPicture);
   writer.Ue(pPicture->log2_min_luma_coding_block_size_minus3);
   writer.Ue(pPicture->log2_diff_max_min_luma_coding_block_size);
   writer.Ue(pPicture->log2_min_transform_block_size_minus2);
   writer.Ue(pPicture->log2_diff_max_min_transform_block_size);
   writer.Ue(pPicture->max_transform_hierarchy_depth_inter);
   writer.Ue(pPicture->max_transform_hierarchy_depth_intra);
   writer.U(1, pPicture->scaling_list_enabled_flag);
   if (pPicture->scaling_list_enabled_flag)
      writer.U(1, 0);   /* sps_scaling_list_data_present_flag: see HevcPictureHeader */
   writer.U(1, pPicture->amp_enabled_flag);
   writer.U(1, pPicture->sample_adaptive_offset_enabled_flag);
   writer.U(1, pPicture->pcm_enabled_flag);
   if (pPicture->pcm_enabled_flag) {
      writer.U(4, pPicture->pcm_sample_bit_depth_luma_minus1);
      writer.U(4, pPicture->pcm_sample_bit_depth_chroma_minus1);
      writer.Ue(pPicture->log2_min_pcm_luma_coding_block_size_minus3);
      writer.Ue(pPicture->log2_diff_max_min_pcm_luma_coding_block_size);
      writer.U(1, pPicture->pcm_loop_filter_disabled_flag);
   }
   writer.Ue(0);        /* num_short_term_ref_pic_sets: see HevcSlice */
   writer.U(1, pPicture->long_term_ref_pics_present_flag);
   if (pPicture->long_term_ref_pics_present_flag)
      writer.Ue(0);     /* num_long_term_ref_pics_sps */
   writer.U(1, pPicture->sps_temporal_mvp_enabled_flag);
   writer.U(1, pPicture->strong_intra_smoothing_enabled_flag);
   writer.U(1, 0);      /* vui_parameters_present_flag */
   writer.U(1, 0);      /* sps_extension_present_flag */
   writer.Trailing();
   return writer.Finish();
}

static void
HevcScalingList(Writer *writer, const UCHAR *list, unsigned count, const UCHAR *first)
{
   int last = 8;

   writer->U(1, 1); /* scaling_list_pred_mode_flag */
   if (first) {
      last = *first;
      writer->Se(last - 8);
   }
   for (unsigned i = 0; i < count; i++) {
      writer->Se((int8_t)(list[i] - last));
      last = list[i];
   }
}

size_t
HevcPictureHeader(const DXVA_PicParams_HEVC *pPicture, const DXVA_Qmatrix_HEVC *pMatrix, unsigned id, uint8_t *out,
                  size_t size)
{
   static const uint8_t header[] = { 34 << 1, 1 };
   Writer writer(out, size);

   assert(HevcDescribable(pPicture));
   if (pPicture->scaling_list_enabled_flag && !pMatrix)
      return 0;
   writer.Start(header, sizeof header);
   writer.Ue(id);
   writer.Ue(0);        /* pps_seq_parameter_set_id */
   writer.U(1, pPicture->dependent_slice_segments_enabled_flag);
   writer.U(1, 0);      /* output_flag_present_flag: see HevcSlice */
   writer.U(3, pPicture->num_extra_slice_header_bits);
   writer.U(1, pPicture->sign_data_hiding_enabled_flag);
   writer.U(1, pPicture->cabac_init_present_flag);
   writer.Ue(pPicture->num_ref_idx_l0_default_active_minus1);
   writer.Ue(pPicture->num_ref_idx_l1_default_active_minus1);
   writer.Se(pPicture->init_qp_minus26);
   writer.U(1, pPicture->constrained_intra_pred_flag);
   writer.U(1, pPicture->transform_skip_enabled_flag);
   writer.U(1, pPicture->cu_qp_delta_enabled_flag);
   if (pPicture->cu_qp_delta_enabled_flag)
      writer.Ue(pPicture->diff_cu_qp_delta_depth);
   writer.Se(pPicture->pps_cb_qp_offset);
   writer.Se(pPicture->pps_cr_qp_offset);
   writer.U(1, pPicture->pps_slice_chroma_qp_offsets_present_flag);
   writer.U(1, pPicture->weighted_pred_flag);
   writer.U(1, pPicture->weighted_bipred_flag);
   writer.U(1, pPicture->transquant_bypass_enabled_flag);
   writer.U(1, pPicture->tiles_enabled_flag);
   writer.U(1, pPicture->entropy_coding_sync_enabled_flag);
   if (pPicture->tiles_enabled_flag) {
      writer.Ue(pPicture->num_tile_columns_minus1);
      writer.Ue(pPicture->num_tile_rows_minus1);
      writer.U(1, pPicture->uniform_spacing_flag);
      if (!pPicture->uniform_spacing_flag) {
         for (unsigned i = 0; i < pPicture->num_tile_columns_minus1; i++)
            writer.Ue(pPicture->column_width_minus1[i]);
         for (unsigned i = 0; i < pPicture->num_tile_rows_minus1; i++)
            writer.Ue(pPicture->row_height_minus1[i]);
      }
      writer.U(1, pPicture->loop_filter_across_tiles_enabled_flag);
   }
   writer.U(1, pPicture->pps_loop_filter_across_slices_enabled_flag);
   writer.U(1, 1);      /* deblocking_filter_control_present_flag */
   writer.U(1, pPicture->deblocking_filter_override_enabled_flag);
   writer.U(1, pPicture->pps_deblocking_filter_disabled_flag);
   if (!pPicture->pps_deblocking_filter_disabled_flag) {
      writer.Se(pPicture->pps_beta_offset_div2);
      writer.Se(pPicture->pps_tc_offset_div2);
   }
   writer.U(1, pPicture->scaling_list_enabled_flag); /* pps_scaling_list_data_present_flag */
   if (pPicture->scaling_list_enabled_flag) {
      for (const auto &list : pMatrix->ucScalingLists0)
         HevcScalingList(&writer, list, 16, NULL);
      for (const auto &list : pMatrix->ucScalingLists1)
         HevcScalingList(&writer, list, 64, NULL);
      for (unsigned i = 0; i < 6; i++)
         HevcScalingList(&writer, pMatrix->ucScalingLists2[i], 64, &pMatrix->ucScalingListDCCoefSizeID2[i]);
      for (unsigned i = 0; i < 2; i++)
         HevcScalingList(&writer, pMatrix->ucScalingLists3[i], 64, &pMatrix->ucScalingListDCCoefSizeID3[i]);
   }
   writer.U(1, pPicture->lists_modification_present_flag);
   writer.Ue(pPicture->log2_parallel_merge_level_minus2);
   writer.U(1, pPicture->slice_segment_header_extension_present_flag);
   writer.U(1, 0);      /* pps_extension_present_flag */
   writer.Trailing();
   return writer.Finish();
}

struct HevcReference
{
   int distance;
   bool used;
};

static bool
HevcInSet(const UCHAR (&set)[8], unsigned index)
{
   for (const UCHAR entry : set) {
      if (entry == index)
         return true;
   }
   return false;
}

static unsigned
HevcSetSize(const UCHAR (&set)[8])
{
   unsigned count = 0;

   for (const UCHAR entry : set)
      count += entry != UNUSED_ENTRY;
   return count;
}

/* All pictures that stay in memory, also those that only later pictures refer to */
static void
HevcWriteReferences(Writer *writer, const DXVA_PicParams_HEVC *pPicture)
{
   const unsigned low_bits = pPicture->log2_max_pic_order_cnt_lsb_minus4 + 4;
   const int current = pPicture->CurrPicOrderCntVal;
   HevcReference before[15], after[15];
   unsigned before_count = 0, after_count = 0, long_count = 0;
   struct {
      unsigned low;
      int cycles;
      bool used;
   } distant[8 + 15];
   const auto add_distant = [&](unsigned index, unsigned place, bool used) {
      const int value = pPicture->PicOrderCntValList[index];

      for (unsigned i = long_count++; i > place; i--)
         distant[i] = distant[i - 1];
      distant[place].low = (unsigned)value & ((1u << low_bits) - 1);
      distant[place].cycles = (current >> low_bits) - (value >> low_bits);
      distant[place].used = used;
   };

   /* The order of the long-term ones that the picture uses is that of the reference lists */
   for (const UCHAR entry : pPicture->RefPicSetLtCurr) {
      if (entry < 15)
         add_distant(entry, long_count, true);
   }
   for (unsigned i = 0; i < 15; i++) {
      const DXVA_PicEntry_HEVC *entry = &pPicture->RefPicList[i];

      if (entry->bPicEntry == UNUSED_ENTRY)
         continue;
      if (entry->AssociatedFlag) {
         if (!HevcInSet(pPicture->RefPicSetLtCurr, i)) {
            const int cycles = (current >> low_bits) - (pPicture->PicOrderCntValList[i] >> low_bits);
            unsigned place = 0;

            /* The distances must not decrease, see below */
            while (place < long_count && distant[place].cycles <= cycles)
               place++;
            add_distant(i, place, false);
         }
         continue;
      }
      const int distance = pPicture->PicOrderCntValList[i] - current;
      if (!distance)
         continue;
      HevcReference *list = distance < 0 ? before : after;
      unsigned *count = distance < 0 ? &before_count : &after_count;
      unsigned place = (*count)++;
      const int size = distance < 0 ? -distance : distance;
      /* The nearest first */
      for (; place && list[place - 1].distance > size; place--)
         list[place] = list[place - 1];
      list[place].distance = size;
      list[place].used = HevcInSet(distance < 0 ? pPicture->RefPicSetStCurrBefore : pPicture->RefPicSetStCurrAfter, i);
   }

   writer->U(1, 0); /* short_term_ref_pic_set_sps_flag */
   writer->Ue(before_count);
   writer->Ue(after_count);
   int last = 0;
   for (unsigned i = 0; i < before_count; i++) {
      writer->Ue(before[i].distance > last ? before[i].distance - last - 1 : 0);
      writer->U(1, before[i].used);
      last = before[i].distance;
   }
   last = 0;
   for (unsigned i = 0; i < after_count; i++) {
      writer->Ue(after[i].distance > last ? after[i].distance - last - 1 : 0);
      writer->U(1, after[i].used);
      last = after[i].distance;
   }

   if (!pPicture->long_term_ref_pics_present_flag)
      return;
   writer->Ue(long_count);
   int cycles = 0;
   for (unsigned i = 0; i < long_count; i++) {
      writer->U(low_bits, distant[i].low);
      writer->U(1, distant[i].used);
      /* The distance counts on from that of the last one. Where it is smaller, the low bits have to be enough. */
      const bool precise = distant[i].cycles >= cycles;
      writer->U(1, precise); /* delta_poc_msb_present_flag */
      if (precise) {
         writer->Ue(distant[i].cycles - cycles);
         cycles = distant[i].cycles;
      }
   }
}

static void
HevcSkipReferences(Reader *reader, const DXVA_PicParams_HEVC *pPicture)
{
   if (!reader->U(1)) { /* short_term_ref_pic_set_sps_flag */
      for (unsigned bits = pPicture->wNumBitsForShortTermRPSInSlice; bits && !reader->Failed(); bits--)
         reader->U(1);
   } else {
      reader->U(CeilLog2(pPicture->num_short_term_ref_pic_sets));
   }
   if (!pPicture->long_term_ref_pics_present_flag)
      return;
   const uint32_t from_sequence = pPicture->num_long_term_ref_pics_sps ? reader->Ue() : 0;
   const uint32_t own = reader->Ue();
   if (from_sequence > 32 || own > 32) {
      reader->Fail();
      return;
   }
   for (uint32_t i = 0; i < from_sequence + own; i++) {
      if (i < from_sequence)
         reader->U(CeilLog2(pPicture->num_long_term_ref_pics_sps));
      else
         reader->U(pPicture->log2_max_pic_order_cnt_lsb_minus4 + 4 + 1);
      if (reader->U(1))
         reader->Ue();
   }
}

static void
HevcCopyWeights(Copier *copy, const unsigned (&active)[2], unsigned lists)
{
   copy->Ue(); /* luma_log2_weight_denom */
   copy->Ue(); /* delta_chroma_log2_weight_denom */
   for (unsigned list = 0; list < lists; list++) {
      uint32_t luma = 0, chroma = 0;

      for (unsigned i = 0; i < active[list]; i++)
         luma |= copy->U(1) << i;
      for (unsigned i = 0; i < active[list]; i++)
         chroma |= copy->U(1) << i;
      for (unsigned i = 0; i < active[list]; i++) {
         for (unsigned n = (luma >> i & 1) * 2 + (chroma >> i & 1) * 4; n; n--)
            copy->Ue();
      }
   }
}

size_t
HevcSlice(const DXVA_PicParams_HEVC *pPicture, const uint8_t *data, size_t data_size, uint8_t *out, size_t size)
{
   assert(HevcDescribable(pPicture));
   if (data_size < 3)
      return 0;
   const unsigned type = (data[0] >> 1) & 0x3f;
   const unsigned tree = 8u << pPicture->log2_min_luma_coding_block_size_minus3 << pPicture->log2_diff_max_min_luma_coding_block_size;
   const unsigned block = 8u << pPicture->log2_min_luma_coding_block_size_minus3;
   const unsigned trees = (pPicture->PicWidthInMinCbsY * block + tree - 1) / tree *
                          ((pPicture->PicHeightInMinCbsY * block + tree - 1) / tree);
   Reader reader(data + 2, data_size - 2);
   Writer writer(out, size);
   Copier copy = { &reader, &writer };
   bool dependent = false;

   if (type > 31)
      return 0;
   writer.Start(data, 2);
   const bool first = copy.U(1);
   if (HevcRandomAccess(type))
      copy.U(1); /* no_output_of_prior_pics_flag */
   copy.Ue();    /* slice_pic_parameter_set_id */
   if (!first) {
      if (pPicture->dependent_slice_segments_enabled_flag)
         dependent = copy.U(1);
      copy.U(CeilLog2(trees)); /* slice_segment_address */
   }
   if (!dependent) {
      bool temporal = false, sao = false;

      copy.U(pPicture->num_extra_slice_header_bits);
      const uint32_t kind = copy.Ue(); /* B, P, I */
      if (pPicture->output_flag_present_flag)
         reader.U(1); /* The application decides what it shows, and wants every picture back */
      if (type != 19 && type != 20) {
         copy.U(pPicture->log2_max_pic_order_cnt_lsb_minus4 + 4);
         HevcSkipReferences(&reader, pPicture);
         HevcWriteReferences(&writer, pPicture);
         if (pPicture->sps_temporal_mvp_enabled_flag)
            temporal = copy.U(1);
      }
      if (pPicture->sample_adaptive_offset_enabled_flag) {
         sao = copy.U(1);
         sao |= copy.U(1);
      }
      if (kind < 2) {
         const unsigned pictures = HevcSetSize(pPicture->RefPicSetStCurrBefore) + HevcSetSize(pPicture->RefPicSetStCurrAfter) +
                                   HevcSetSize(pPicture->RefPicSetLtCurr);
         const unsigned lists = kind == 0 ? 2 : 1;
         unsigned active[2] = { pPicture->num_ref_idx_l0_default_active_minus1 + 1u,
                                pPicture->num_ref_idx_l1_default_active_minus1 + 1u };

         if (copy.U(1)) { /* num_ref_idx_active_override_flag */
            for (unsigned list = 0; list < lists; list++)
               active[list] = copy.Ue() + 1;
         }
         if (active[0] > 16 || active[1] > 16)
            return 0;
         if (pPicture->lists_modification_present_flag && pictures > 1) {
            for (unsigned list = 0; list < lists; list++) {
               if (copy.U(1)) {
                  for (unsigned i = 0; i < active[list]; i++)
                     copy.U(CeilLog2(pictures));
               }
            }
         }
         if (kind == 0)
            copy.U(1); /* mvd_l1_zero_flag */
         if (pPicture->cabac_init_present_flag)
            copy.U(1);
         if (temporal) {
            const bool from_first = kind == 0 ? copy.U(1) : true;
            if (active[from_first ? 0 : 1] > 1)
               copy.Ue(); /* collocated_ref_idx */
         }
         if (kind == 1 ? pPicture->weighted_pred_flag : pPicture->weighted_bipred_flag)
            HevcCopyWeights(&copy, active, lists);
         copy.Ue(); /* five_minus_max_num_merge_cand */
      }
      copy.Ue(); /* slice_qp_delta */
      if (pPicture->pps_slice_chroma_qp_offsets_present_flag) {
         copy.Ue();
         copy.Ue();
      }
      bool disabled = pPicture->pps_deblocking_filter_disabled_flag;
      if (pPicture->deblocking_filter_override_enabled_flag && copy.U(1)) {
         disabled = copy.U(1);
         if (!disabled) {
            copy.Ue();
            copy.Ue();
         }
      }
      if (pPicture->pps_loop_filter_across_slices_enabled_flag && (sao || !disabled))
         copy.U(1);
   }
   if (pPicture->tiles_enabled_flag || pPicture->entropy_coding_sync_enabled_flag) {
      const uint32_t points = copy.Ue();
      if (points > trees)
         return 0;
      if (points) {
         const uint32_t bits = copy.Ue() + 1;
         if (bits > 32)
            return 0;
         for (uint32_t i = 0; i < points && !reader.Failed(); i++)
            copy.U(bits);
      }
   }
   if (pPicture->slice_segment_header_extension_present_flag) {
      const uint32_t bytes = copy.Ue();
      if (bytes > 256)
         return 0;
      for (uint32_t i = 0; i < bytes; i++)
         copy.U(8);
   }
   reader.Align();
   writer.Trailing();
   if (reader.Failed())
      return 0;
   size_t rest;
   const uint8_t *slice = reader.Rest(&rest);
   writer.Append(slice, rest);
   return writer.Finish();
}
