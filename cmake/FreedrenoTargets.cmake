# SPDX-License-Identifier: MIT
# Native CMake target graph for the Freedreno Gallium driver over the LiberNT
# Adreno render node.

function(mesa_freedreno_options target)
    mesa_target_defaults(${target})
    target_include_directories(${target} BEFORE PRIVATE
        "${PROJECT_SOURCE_DIR}/cmake/freedreno/compat")
    target_include_directories(${target} PRIVATE
        "${PROJECT_BINARY_DIR}/include"
        "${PROJECT_SOURCE_DIR}/include"
        "${PROJECT_BINARY_DIR}/src"
        "${PROJECT_SOURCE_DIR}/src"
        "${PROJECT_BINARY_DIR}/src/util"
        "${PROJECT_BINARY_DIR}/src/util/format"
        "${PROJECT_BINARY_DIR}/src/compiler"
        "${PROJECT_SOURCE_DIR}/src/compiler"
        "${PROJECT_BINARY_DIR}/src/compiler/nir"
        "${PROJECT_SOURCE_DIR}/src/compiler/nir"
        "${PROJECT_SOURCE_DIR}/src/compiler/isaspec"
        "${PROJECT_BINARY_DIR}/src/freedreno"
        "${PROJECT_SOURCE_DIR}/src/freedreno"
        "${PROJECT_SOURCE_DIR}/src/freedreno/drm"
        "${PROJECT_BINARY_DIR}/src/freedreno/registers"
        "${PROJECT_BINARY_DIR}/src/freedreno/registers/adreno"
        "${PROJECT_BINARY_DIR}/src/freedreno/common"
        "${PROJECT_SOURCE_DIR}/src/freedreno/common"
        "${PROJECT_BINARY_DIR}/src/freedreno/isa"
        "${PROJECT_SOURCE_DIR}/src/freedreno/isa"
        "${PROJECT_BINARY_DIR}/src/freedreno/ir3"
        "${PROJECT_SOURCE_DIR}/src/freedreno/ir3"
        "${PROJECT_BINARY_DIR}/src/gallium/auxiliary"
        "${PROJECT_SOURCE_DIR}/src/gallium/auxiliary"
        "${PROJECT_SOURCE_DIR}/src/gallium/include"
        "${PROJECT_SOURCE_DIR}/src/gallium/drivers"
        "${PROJECT_BINARY_DIR}/src/gallium/drivers/freedreno"
        "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno"
        "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/ir3"
        "${PROJECT_SOURCE_DIR}/src/gallium/winsys"
        "${MESA_LIBERNT_INCLUDE_DIR}"
        "${MESA_LIBERNT_INCLUDE_DIR}/libs/zlib")
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:C,CXX>:SHELL:-include ${PROJECT_SOURCE_DIR}/cmake/freedreno/compat/freedreno_win32_compat.h>"
        "$<$<COMPILE_LANGUAGE:C,CXX>:-fvisibility=hidden>"
        "$<$<COMPILE_LANGUAGE:C>:-Wno-initializer-overrides>"
        "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-fno-exceptions -fno-rtti -Wno-c++11-narrowing -Wno-c99-designator -Wno-reorder-init-list -Wno-address-of-temporary -Wno-vla-cxx-extension>")
endfunction()

function(mesa_freedreno_library target)
    add_library(${target} STATIC EXCLUDE_FROM_ALL ${ARGN})
    mesa_freedreno_options(${target})
endfunction()

mesa_freedreno_library(freedreno_common
    "${PROJECT_SOURCE_DIR}/cmake/freedreno/compat/freedreno_win32_compat.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/common/freedreno_dev_info.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/common/freedreno_rd_output.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/common/freedreno_uuid.c")

mesa_freedreno_library(freedreno_isa
    "${PROJECT_BINARY_DIR}/src/freedreno/isa/ir3-isa.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/isa/encode.c"
    "${PROJECT_SOURCE_DIR}/src/compiler/isaspec/isaspec.c")

mesa_freedreno_library(freedreno_ir2
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir2/disasm-a2xx.c")

mesa_freedreno_library(freedreno_ir3
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/disasm-a3xx.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_a4xx.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_a6xx.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_alias.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_array_to_ssa.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_assembler.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_compiler_nir.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_compiler.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_context.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_cf.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_cp.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_cse.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_dce.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_delay.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_dominance.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_disk_cache.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_image.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_legalize.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_legalize_relative.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_liveness.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_lower_parallelcopy.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_lower_shared_phi.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_lower_spill.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_lower_subgroups.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_merge_regs.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_analyze_ubo_ranges.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_lower_64b.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_lower_driver_params_to_ubo.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_lower_load_barycentric_at_offset.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_lower_load_sample_pos.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_lower_push_consts_to_preamble.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_lower_shading_rate.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_lower_io_offsets.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_lower_tess.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_lower_tex_prefetch.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_move_varying_inputs.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_lower_layer_id.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_nir_opt_preamble.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_opt_predicates.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_postsched.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_preamble.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_print.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_ra.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_ra_predicates.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_ra_validate.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_reconvergence.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_remove_unreachable.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_rpt.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_sched.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_shader.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_shader_bisect.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_shared_folding.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_shared_ra.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_spill.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/ir3/ir3_validate.c"
    "${PROJECT_BINARY_DIR}/src/freedreno/ir3/ir3_nir_trig.c"
    "${PROJECT_BINARY_DIR}/src/freedreno/ir3/ir3_nir_imul.c"
    "${PROJECT_BINARY_DIR}/src/freedreno/ir3/ir3_nir_branch_and_or_not.c"
    "${PROJECT_BINARY_DIR}/src/freedreno/ir3/ir3_nir_triop_bitwise.c"
    "${PROJECT_BINARY_DIR}/src/freedreno/ir3/ir3_parser.c"
    "${PROJECT_BINARY_DIR}/src/freedreno/ir3/ir3_lexer.c")

mesa_freedreno_library(freedreno_layout
    "${PROJECT_SOURCE_DIR}/src/freedreno/fdl/fd5_layout.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/fdl/fd6_format_table.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/fdl/fd6_layout.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/fdl/fd6_tiled_memcpy.cc"
    "${PROJECT_SOURCE_DIR}/src/freedreno/fdl/fd6_view.cc"
    "${PROJECT_SOURCE_DIR}/src/freedreno/fdl/freedreno_layout.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/fdl/freedreno_lrz_layout.c")

mesa_freedreno_library(freedreno_perfcntrs
    "${PROJECT_SOURCE_DIR}/src/freedreno/perfcntrs/fd2_perfcntr.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/perfcntrs/fd5_perfcntr.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/perfcntrs/fd6_perfcntr.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/perfcntrs/fd7_perfcntr.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/perfcntrs/fd8_perfcntr.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/perfcntrs/freedreno_perfcntr.c")

mesa_freedreno_library(freedreno_drm
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/freedreno_bo.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/freedreno_bo_heap.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/freedreno_bo_cache.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/freedreno_device.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/freedreno_pipe.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/freedreno_ringbuffer.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/freedreno_ringbuffer_sp.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/msm/msm_bo.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/msm/msm_device.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/msm/msm_pipe.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/msm/msm_ringbuffer.c"
    "${PROJECT_SOURCE_DIR}/src/freedreno/drm/msm/msm_ringbuffer_sp.c")

mesa_freedreno_library(freedrenowinsys
    "${PROJECT_SOURCE_DIR}/src/gallium/winsys/freedreno/libernt/freedreno_libernt_drm.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/winsys/freedreno/libernt/freedreno_libernt_winsys.c")

mesa_freedreno_library(freedreno
    "${PROJECT_SOURCE_DIR}/src/gallium/auxiliary/renderonly/renderonly.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_autotune.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_batch.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_batch_cache.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_blitter.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_context.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_draw.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_fence.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_gmem.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_program.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_query.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_query_acc.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_query_hw.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_query_sw.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_resource.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_screen.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_state.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_texture.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_util.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_blend.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_context.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_draw.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_emit.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_gmem.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_program.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_query.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_rasterizer.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_resource.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_screen.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_texture.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_util.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/fd2_zsa.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/ir2.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/ir2_assemble.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/ir2_cp.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/ir2_nir.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a2xx/ir2_ra.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_blend.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_context.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_draw.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_emit.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_format.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_gmem.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_program.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_query.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_rasterizer.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_resource.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_screen.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_texture.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a3xx/fd3_zsa.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_blend.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_compute.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_context.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_draw.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_emit.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_format.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_gmem.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_image.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_program.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_query.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_rasterizer.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_resource.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_screen.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_texture.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a4xx/fd4_zsa.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_blend.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_blitter.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_compute.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_context.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_draw.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_emit.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_format.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_gmem.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_image.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_program.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_query.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_rasterizer.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_resource.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_screen.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_texture.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a5xx/fd5_zsa.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_barrier.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_blend.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_blitter.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_compute.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_const.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_context.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_draw.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_emit.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_gmem.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_image.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_program.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_query.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_rasterizer.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_resource.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_screen.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_texture.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_vsc.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/a6xx/fd6_zsa.cc"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/ir3/ir3_cache.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/ir3/ir3_descriptor.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/ir3/ir3_gallium.c"
    "${PROJECT_BINARY_DIR}/src/gallium/drivers/freedreno/freedreno_tracepoints.c")

# Only the a6xx code, which is the C++ in this target, attaches its buffers itself.
target_compile_definitions(freedreno PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:FD_BO_NO_HARDPIN=1>")

set(_mesa_freedreno_libraries
    freedrenowinsys
    freedreno
    freedreno_drm
    freedreno_ir2
    freedreno_ir3
    freedreno_isa
    freedreno_layout
    freedreno_perfcntrs
    freedreno_common)
target_compile_definitions(mesa_gallium PRIVATE GALLIUM_FREEDRENO)
target_link_libraries(mesa_gallium PRIVATE ${_mesa_freedreno_libraries})

if(MESA_LIBERNT_SOURCE_DIR)
    add_library(adrenod3d SHARED EXCLUDE_FROM_ALL
        ${_mesa_d3d10umd_sources}
        "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d10umd/ShaderNIR.cpp"
        "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d10umd/Video.cpp"
        "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d10umd/VideoDecoder.cpp"
        "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d10umd/VideoHeaders.cpp"
        "${PROJECT_SOURCE_DIR}/src/gallium/targets/d3d10umd/adreno_video.c"
        "${PROJECT_SOURCE_DIR}/src/gallium/targets/d3d10umd/d3d10_adreno.c"
        "${PROJECT_SOURCE_DIR}/src/gallium/targets/d3d10umd/adrenod3d.def")
    mesa_target_defaults(adrenod3d)
    target_include_directories(adrenod3d BEFORE PRIVATE
        "${MESA_LIBERNT_SOURCE_DIR}/sdk/include/ddk")
    target_include_directories(adrenod3d PRIVATE
        "${PROJECT_BINARY_DIR}/include"
        "${PROJECT_SOURCE_DIR}/include"
        "${PROJECT_SOURCE_DIR}/include/winddk"
        "${PROJECT_BINARY_DIR}/src"
        "${PROJECT_SOURCE_DIR}/src"
        "${PROJECT_BINARY_DIR}/src/util"
        "${PROJECT_BINARY_DIR}/src/util/format"
        "${PROJECT_BINARY_DIR}/src/compiler"
        "${PROJECT_SOURCE_DIR}/src/compiler"
        "${PROJECT_BINARY_DIR}/src/compiler/nir"
        "${PROJECT_SOURCE_DIR}/src/compiler/nir"
        "${PROJECT_SOURCE_DIR}/src/compiler/spirv"
        "${PROJECT_SOURCE_DIR}/src/gallium/include"
        "${PROJECT_BINARY_DIR}/src/gallium/auxiliary"
        "${PROJECT_SOURCE_DIR}/src/gallium/auxiliary"
        "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d10umd"
        "${PROJECT_SOURCE_DIR}/src/gallium/winsys"
        "${MESA_LIBERNT_SOURCE_DIR}/sdk/lib/3rdparty/vkd3d/include"
        "${MESA_LIBERNT_INCLUDE_DIR}")
    target_compile_definitions(adrenod3d PRIVATE HAVE_VKD3D_SHADER=1 GALLIUM_FREEDRENO)
    target_compile_options(adrenod3d PRIVATE
        "-idirafter${MESA_LIBERNT_SOURCE_DIR}/sdk/include/psdk")
    target_link_libraries(adrenod3d PRIVATE
        "-Wl,-O1"
        "-Wl,--gc-sections"
        "-Wl,--nxcompat"
        "-Wl,--dynamicbase"
        ${_mesa_freedreno_libraries}
        gallium
        nir
        compiler
        mesa_util
        mesa_util_simd
        blake3
        mesa_util_c11
        vtn
        xmlconfig
        "${MESA_LIBERNT_BUILD_DIR}/sdk/lib/3rdparty/vkd3d/libvkd3d_shader_core.a"
        "${MESA_LIBERNT_BUILD_DIR}/sdk/lib/3rdparty/zlib/libzlib.a"
        "-pthread"
        "-static-libgcc"
        "-static-libstdc++"
        ${MESA_LINK_LIBM}
        "-lkernel32"
        "-luser32"
        "-lgdi32"
        "-ladvapi32"
        ${MESA_LINK_SYNCHRONIZATION}
        "-lws2_32")
    set_target_properties(adrenod3d PROPERTIES
        PREFIX ""
        LINKER_LANGUAGE CXX
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/src/gallium/targets/d3d10umd")
endif()
