# SPDX-License-Identifier: MIT
# Native CMake generator rules for the Turnip Vulkan ICD (Qualcomm Adreno).
set(_mesa_tu "${PROJECT_SOURCE_DIR}/src/freedreno/vulkan")
set(_mesa_tu_out "${PROJECT_BINARY_DIR}/src/freedreno/vulkan")

mesa_generate(
    OUTPUT "${_mesa_tu_out}/tu_entrypoints.h" "${_mesa_tu_out}/tu_entrypoints.cc"
    COMMAND "${Python3_EXECUTABLE}" "${_mesa_vk_util}/vk_entrypoints_gen.py"
        --xml "${_mesa_vk_xml}" --proto --weak
        --out-h "${_mesa_tu_out}/tu_entrypoints.h" --out-c "${_mesa_tu_out}/tu_entrypoints.cc"
        --prefix tu --include adreno_common.xml.h
        --tmpl-prefix tu --tmpl-param "chip CHIP" --tmpl-variants "<A6XX>" "<A7XX>" "<A8XX>"
        --beta false --device-prefix tu_rmv
    DEPENDS "${_mesa_vk_util}/vk_entrypoints_gen.py" "${_mesa_vk_util}/vk_entrypoints.py"
        "${_mesa_vk_util}/vk_extensions.py" "${_mesa_vk_xml}" "${Python3_EXECUTABLE}")

mesa_generate(
    OUTPUT "${_mesa_tu_out}/tu_drirc.c" "${_mesa_tu_out}/tu_drirc.h"
    COMMAND "${Python3_EXECUTABLE}" "${_mesa_tu}/tu_drirc_gen.py"
        --import-path "${PROJECT_SOURCE_DIR}/src/util"
        --drirc-src "${_mesa_tu_out}/tu_drirc.c" --drirc-hdr "${_mesa_tu_out}/tu_drirc.h"
        --validate "${_mesa_tu}/00-turnip-defaults.conf"
    DEPENDS "${_mesa_tu}/tu_drirc_gen.py" "${_mesa_tu}/00-turnip-defaults.conf"
        "${PROJECT_SOURCE_DIR}/src/util/drirc_gen.py" "${Python3_EXECUTABLE}")

mesa_generate(
    OUTPUT "${_mesa_tu_out}/tu_tracepoints.cc" "${_mesa_tu_out}/tu_tracepoints.h"
        "${_mesa_tu_out}/tu_tracepoints_perfetto.h"
    COMMAND "${Python3_EXECUTABLE}" "${_mesa_tu}/tu_tracepoints.py" -p "${PROJECT_SOURCE_DIR}/src/util/perf/"
        --utrace-src "${_mesa_tu_out}/tu_tracepoints.cc" --utrace-hdr "${_mesa_tu_out}/tu_tracepoints.h"
        --perfetto-hdr "${_mesa_tu_out}/tu_tracepoints_perfetto.h"
    DEPENDS "${_mesa_tu}/tu_tracepoints.py" "${PROJECT_SOURCE_DIR}/src/util/perf/u_trace.py"
        "${Python3_EXECUTABLE}")

mesa_generate(
    OUTPUT "${_mesa_tu_out}/float32_spv.h"
    COMMAND "${MESA_GLSLANG_VALIDATOR}" --no-link -V -S comp -x -o "${_mesa_tu_out}/float32_spv.h"
        "${PROJECT_SOURCE_DIR}/src/compiler/glsl/float32.glsl" --quiet
    DEPENDS "${PROJECT_SOURCE_DIR}/src/compiler/glsl/float32.glsl" "${MESA_GLSLANG_VALIDATOR}")
mesa_generate(
    OUTPUT "${_mesa_tu_out}/float64_spv.h"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/src/util/glsl2spirv.py"
        "${PROJECT_SOURCE_DIR}/src/compiler/glsl/float64.glsl" "${_mesa_tu_out}/float64_spv.h"
        "${MESA_GLSLANG_VALIDATOR}" --vn float64_spv_source --glsl-version 450 -Olib
    DEPENDS "${PROJECT_SOURCE_DIR}/src/util/glsl2spirv.py" "${PROJECT_SOURCE_DIR}/src/compiler/glsl/float64.glsl"
        "${MESA_GLSLANG_VALIDATOR}" "${Python3_EXECUTABLE}")

foreach(_shader encode header copy)
    mesa_generate(
        OUTPUT "${_mesa_tu_out}/bvh/${_shader}.spv.h"
        COMMAND "${MESA_GLSLANG_VALIDATOR}" -V "-I${_mesa_bvh_dir}" "-I${_mesa_tu}/bvh"
            --target-env spirv1.5 -x -o "${_mesa_tu_out}/bvh/${_shader}.spv.h"
            "${_mesa_tu}/bvh/${_shader}.comp" --quiet ${_mesa_bvh_preamble}
        DEPENDS "${_mesa_tu}/bvh/${_shader}.comp" "${_mesa_tu}/bvh/tu_bvh_defines.h" ${_mesa_bvh_deps}
            "${MESA_GLSLANG_VALIDATOR}")
endforeach()

set(MESA_TURNIP_MANIFEST "${_mesa_tu_out}/freedreno_icd.json")
mesa_generate(
    OUTPUT "${MESA_TURNIP_MANIFEST}"
    COMMAND "${Python3_EXECUTABLE}" "${_mesa_vk_util}/vk_icd_gen.py"
        --api-version 1.4 --xml "${_mesa_vk_xml}" --sizeof-pointer "${CMAKE_SIZEOF_VOID_P}"
        --icd-lib-path . --icd-filename vulkan_freedreno.dll --out "${MESA_TURNIP_MANIFEST}" --use-backslash
    DEPENDS "${_mesa_vk_util}/vk_icd_gen.py" "${_mesa_vk_xml}" "${Python3_EXECUTABLE}")
