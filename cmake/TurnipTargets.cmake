# SPDX-License-Identifier: MIT
# Native CMake target graph for the Turnip Vulkan ICD over the LiberNT Adreno
# render node.
set(_mesa_tu "${PROJECT_SOURCE_DIR}/src/freedreno/vulkan")
set(_mesa_tu_out "${PROJECT_BINARY_DIR}/src/freedreno/vulkan")

function(mesa_turnip_library target)
    mesa_freedreno_library(${target} ${ARGN})
    mesa_turnip_options(${target})
endfunction()

function(mesa_turnip_options target)
    target_include_directories(${target} PRIVATE
        "${PROJECT_SOURCE_DIR}/src/util"
        "${PROJECT_BINARY_DIR}/src/compiler/spirv"
        "${PROJECT_SOURCE_DIR}/src/compiler/spirv"
        "${PROJECT_BINARY_DIR}/src/vulkan/util"
        "${PROJECT_SOURCE_DIR}/src/vulkan/util"
        "${PROJECT_BINARY_DIR}/src/vulkan/wsi"
        "${PROJECT_SOURCE_DIR}/src/vulkan/wsi"
        "${PROJECT_BINARY_DIR}/src/vulkan/runtime"
        "${PROJECT_SOURCE_DIR}/src/vulkan/runtime"
        "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/bvh"
        "${_mesa_tu_out}"
        "${_mesa_tu}"
        "${PROJECT_SOURCE_DIR}/include/winddk")
    target_include_directories(${target} SYSTEM PRIVATE
        "${PROJECT_BINARY_DIR}/reactos-sdk/include"
        "${MESA_LIBERNT_SOURCE_DIR}/sdk/include/ddk")
    target_compile_definitions(${target} PRIVATE
        TU_HAS_LIBERNT
        VK_USE_PLATFORM_WIN32_KHR
        NOMINMAX
        MESA_VK_LOG=0)
endfunction()

if(NOT TARGET vulkan_util)
    mesa_turnip_library(vulkan_util
        "${PROJECT_SOURCE_DIR}/src/vulkan/util/vk_alloc.c"
        "${PROJECT_SOURCE_DIR}/src/vulkan/util/vk_format.c"
        "${PROJECT_SOURCE_DIR}/src/vulkan/util/vk_util.c"
        "${PROJECT_BINARY_DIR}/src/vulkan/util/vk_dispatch_table.c"
        "${PROJECT_BINARY_DIR}/src/vulkan/util/vk_enum_to_str.c"
        "${PROJECT_BINARY_DIR}/src/vulkan/util/vk_extensions.c")
endif()

file(WRITE "${PROJECT_BINARY_DIR}/reactos-sdk/include/directx/d3d12.h" "#pragma once\n#include <d3d12.h>\n")
file(WRITE "${PROJECT_BINARY_DIR}/reactos-sdk/include/dxguids/dxguids.h" "#pragma once\n")

mesa_turnip_library(turnip_vulkan_runtime
    "${PROJECT_SOURCE_DIR}/src/vulkan/wsi/wsi_common.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/wsi/wsi_common_win32.cpp"
    "${PROJECT_BINARY_DIR}/src/vulkan/wsi/wsi_common_entrypoints.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/rmv/vk_rmv_common.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/rmv/vk_rmv_exporter.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_blend.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_buffer.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_buffer_view.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_cmd_copy.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_cmd_enqueue.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_command_buffer.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_command_pool.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_debug_report.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_debug_utils.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_deferred_operation.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_descriptor_set_layout.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_descriptors.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_descriptor_update_template.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_device.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_device_generated_commands.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_device_memory.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_fence.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_framebuffer.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_graphics_state.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_image.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_instance.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_log.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_meta.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_meta_blit_resolve.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_meta_clear.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_meta_copy_fill_update.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_meta_draw_rects.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_meta_object_list.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_nir.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_nir_convert_ycbcr.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_nir_lower_descriptor_heaps.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_object.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_physical_device.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_pipeline.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_pipeline_cache.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_pipeline_layout.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_query_pool.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_queue.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_render_pass.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_sampler.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_semaphore.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_shader.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_shader_module.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_standard_sample_locations.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_sync.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_sync_binary.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_sync_dummy.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_sync_timeline.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_synchronization.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_texcompress_etc2.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_video.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_ycbcr_conversion.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/radix_sort/common/vk/barrier.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/radix_sort/common/util.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/radix_sort/radix_sort_u64.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/radix_sort/radix_sort_u96.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/radix_sort/radix_sort_vk.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_acceleration_structure.c"
    "${PROJECT_SOURCE_DIR}/src/vulkan/runtime/vk_texcompress_astc.c"
    "${PROJECT_BINARY_DIR}/src/vulkan/runtime/vk_cmd_enqueue_entrypoints.c"
    "${PROJECT_BINARY_DIR}/src/vulkan/runtime/vk_cmd_queue.c"
    "${PROJECT_BINARY_DIR}/src/vulkan/runtime/vk_common_entrypoints.c"
    "${PROJECT_BINARY_DIR}/src/vulkan/runtime/vk_dispatch_trampolines.c"
    "${PROJECT_BINARY_DIR}/src/vulkan/runtime/vk_format_info.c"
    "${PROJECT_BINARY_DIR}/src/vulkan/runtime/vk_physical_device_features.c"
    "${PROJECT_BINARY_DIR}/src/vulkan/runtime/vk_physical_device_properties.c"
    "${PROJECT_BINARY_DIR}/src/vulkan/runtime/vk_physical_device_spirv_caps.c"
    "${PROJECT_BINARY_DIR}/src/vulkan/runtime/vk_synchronization_helpers.c")

add_library(vulkan_freedreno SHARED EXCLUDE_FROM_ALL
    "${_mesa_tu}/layers/tu_rmv_layer.cc"
    "${_mesa_tu}/tu_acceleration_structure.cc"
    "${_mesa_tu}/tu_autotune.cc"
    "${_mesa_tu}/tu_buffer.cc"
    "${_mesa_tu}/tu_buffer_view.cc"
    "${_mesa_tu}/tu_clear_blit.cc"
    "${_mesa_tu}/tu_cmd_buffer.cc"
    "${_mesa_tu}/tu_cs.cc"
    "${_mesa_tu}/tu_device.cc"
    "${_mesa_tu}/tu_descriptor_set.cc"
    "${_mesa_tu}/tu_dynamic_rendering.cc"
    "${_mesa_tu}/tu_event.cc"
    "${_mesa_tu}/tu_formats.cc"
    "${_mesa_tu}/tu_image.cc"
    "${_mesa_tu}/tu_knl.cc"
    "${_mesa_tu}/tu_lrz.cc"
    "${_mesa_tu}/tu_nir_lower_demote_samples.cc"
    "${_mesa_tu}/tu_nir_lower_multiview.cc"
    "${_mesa_tu}/tu_nir_lower_ray_query.cc"
    "${_mesa_tu}/tu_pass.cc"
    "${_mesa_tu}/tu_pipeline.cc"
    "${_mesa_tu}/tu_sampler.cc"
    "${_mesa_tu}/tu_query_pool.cc"
    "${_mesa_tu}/tu_queue.cc"
    "${_mesa_tu}/tu_rmv.cc"
    "${_mesa_tu}/tu_shader.cc"
    "${_mesa_tu}/tu_suballoc.cc"
    "${_mesa_tu}/tu_subsampled_image.cc"
    "${_mesa_tu}/tu_tile_config.cc"
    "${_mesa_tu}/tu_util.cc"
    "${_mesa_tu}/tu_wsi.cc"
    "${_mesa_tu}/tu_knl_libernt.cc"
    "${_mesa_tu_out}/tu_entrypoints.cc"
    "${_mesa_tu_out}/tu_tracepoints.cc"
    "${_mesa_tu_out}/tu_drirc.c"
    "${MESA_VULKAN_DEF}")
mesa_freedreno_options(vulkan_freedreno)
mesa_turnip_options(vulkan_freedreno)
target_link_libraries(vulkan_freedreno PRIVATE
    "-Wl,-O1"
    "-Wl,--whole-archive"
    turnip_vulkan_runtime
    "-Wl,--no-whole-archive"
    "-Wl,--nxcompat"
    "-Wl,--dynamicbase"
    "-Wl,--gc-sections"
    freedreno_ir3
    freedreno_isa
    freedreno_layout
    freedreno_perfcntrs
    freedreno_common
    vulkan_util
    vtn
    nir
    compiler
    xmlconfig
    mesa_util
    mesa_util_simd
    blake3
    mesa_util_c11
    "${MESA_LIBERNT_BUILD_DIR}/sdk/lib/3rdparty/zlib/libzlib.a"
    "-pthread"
    "-static-libgcc"
    "-static-libstdc++"
    ${MESA_LINK_LIBM}
    "-lkernel32"
    "-luser32"
    "-lgdi32"
    "-ladvapi32"
    "-lole32"
    "-lshell32"
    "-luuid"
    ${MESA_LINK_SYNCHRONIZATION}
    "-lws2_32")
set_target_properties(vulkan_freedreno PROPERTIES
    PREFIX ""
    LINKER_LANGUAGE CXX
    RUNTIME_OUTPUT_DIRECTORY "${_mesa_tu_out}")

add_custom_target(freedreno_icd DEPENDS "${MESA_TURNIP_MANIFEST}")
