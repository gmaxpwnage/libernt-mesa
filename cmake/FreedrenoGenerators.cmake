# SPDX-License-Identifier: MIT
# Native CMake generator rules for the Freedreno driver (Qualcomm Adreno).
set(_mesa_fd "${PROJECT_SOURCE_DIR}/src/freedreno")
set(_mesa_fd_out "${PROJECT_BINARY_DIR}/src/freedreno")
set(_mesa_fd_registers "${_mesa_fd}/registers")
set(_mesa_fd_header "${_mesa_fd_registers}/gen_header.py")
file(GLOB _mesa_fd_xml CONFIGURE_DEPENDS
    "${_mesa_fd_registers}/*.xml" "${_mesa_fd_registers}/adreno/*.xml" "${_mesa_fd_registers}/adreno/*.json")

function(_mesa_fd_registers_generate output xml)
    mesa_generate(
        OUTPUT "${_mesa_fd_out}/registers/${output}"
        CAPTURE "${_mesa_fd_out}/registers/${output}"
        COMMAND "${Python3_EXECUTABLE}" "${_mesa_fd_header}" --rnn "${_mesa_fd_registers}"
            --xml "${_mesa_fd_registers}/${xml}" ${ARGN}
        DEPENDS "${_mesa_fd_header}" ${_mesa_fd_xml} "${Python3_EXECUTABLE}")
    set(MESA_GENERATED_OUTPUTS ${MESA_GENERATED_OUTPUTS} PARENT_SCOPE)
endfunction()

_mesa_fd_registers_generate(adreno.xml.h adreno.xml c-defines)
foreach(_xml a2xx a3xx a4xx a5xx a6xx a6xx_enums a6xx_descriptors a6xx_perfcntrs a7xx_enums a7xx_perfcntrs
        a8xx_enums a8xx_descriptors a8xx_perfcntrs)
    _mesa_fd_registers_generate(adreno/${_xml}.xml.h adreno/${_xml}.xml c-defines)
    _mesa_fd_registers_generate(adreno/${_xml}.py adreno/${_xml}.xml py-defines)
    list(APPEND _mesa_fd_python "${_mesa_fd_out}/registers/adreno/${_xml}.py")
endforeach()
foreach(_xml a6xx_gmu ocmem adreno_control_regs adreno_pipe_regs adreno_common adreno_pm4)
    _mesa_fd_registers_generate(adreno/${_xml}.xml.h adreno/${_xml}.xml c-defines)
endforeach()
_mesa_fd_registers_generate(adreno/adreno-pm4-pack.xml.h adreno/adreno_pm4.xml c-pack-structs)
_mesa_fd_registers_generate(adreno/a6xx-pack.xml.h adreno/a6xx.xml c-pack-structs)
foreach(_entry a2xx:a2xx a5xx:a5xx a6xx:a6xx a6xx:a7xx a6xx:a8xx)
    string(REPLACE ":" ";" _entry "${_entry}")
    list(GET _entry 0 _xml)
    list(GET _entry 1 _json)
    _mesa_fd_registers_generate(adreno/${_json}_perfcntrs.json.h adreno/${_xml}.xml
        perfcntrs --json "${_mesa_fd_registers}/adreno/${_json}_perfcntrs.json")
endforeach()

mesa_generate(
    OUTPUT "${_mesa_fd_out}/common/freedreno_devices.h"
    CAPTURE "${_mesa_fd_out}/common/freedreno_devices.h"
    COMMAND "${Python3_EXECUTABLE}" "${_mesa_fd}/common/freedreno_devices.py" -p "${_mesa_fd_out}/registers/adreno/"
    DEPENDS "${_mesa_fd}/common/freedreno_devices.py" "${_mesa_fd}/common/freedreno_dev_info.py"
        ${_mesa_fd_python} "${Python3_EXECUTABLE}")

file(GLOB _mesa_fd_isa_xml CONFIGURE_DEPENDS "${_mesa_fd}/isa/*.xml")
set(_mesa_isaspec "${PROJECT_SOURCE_DIR}/src/compiler/isaspec")
mesa_generate(
    OUTPUT "${_mesa_fd_out}/isa/ir3-isa.c" "${_mesa_fd_out}/isa/ir3-isa.h"
    COMMAND "${Python3_EXECUTABLE}" "${_mesa_isaspec}/decode.py" --xml "${_mesa_fd}/isa/ir3.xml"
        --out-c "${_mesa_fd_out}/isa/ir3-isa.c" --out-h "${_mesa_fd_out}/isa/ir3-isa.h"
    DEPENDS "${_mesa_isaspec}/decode.py" "${_mesa_isaspec}/isa.py" ${_mesa_fd_isa_xml} "${Python3_EXECUTABLE}")
mesa_generate(
    OUTPUT "${_mesa_fd_out}/isa/encode.h"
    COMMAND "${Python3_EXECUTABLE}" "${_mesa_isaspec}/encode.py" --xml "${_mesa_fd}/isa/ir3.xml"
        --out-h "${_mesa_fd_out}/isa/encode.h"
    DEPENDS "${_mesa_isaspec}/encode.py" "${_mesa_isaspec}/isa.py" ${_mesa_fd_isa_xml} "${Python3_EXECUTABLE}")

foreach(_pass trig imul branch_and_or_not triop_bitwise)
    mesa_generate(
        OUTPUT "${_mesa_fd_out}/ir3/ir3_nir_${_pass}.c"
        CAPTURE "${_mesa_fd_out}/ir3/ir3_nir_${_pass}.c"
        COMMAND "${Python3_EXECUTABLE}" "${_mesa_fd}/ir3/ir3_nir_${_pass}.py"
            -p "${PROJECT_SOURCE_DIR}/src/compiler/nir/"
        DEPENDS "${_mesa_fd}/ir3/ir3_nir_${_pass}.py"
            "${PROJECT_SOURCE_DIR}/src/compiler/nir/nir_algebraic.py"
            "${PROJECT_SOURCE_DIR}/src/compiler/nir/nir_opcodes.py" "${Python3_EXECUTABLE}")
endforeach()
mesa_generate(
    OUTPUT "${_mesa_fd_out}/ir3/ir3_parser.c" "${_mesa_fd_out}/ir3/ir3_parser.h"
    COMMAND "${BISON_EXECUTABLE}" "${_mesa_fd}/ir3/ir3_parser.y" --name-prefix=ir3_yy
        "--defines=${_mesa_fd_out}/ir3/ir3_parser.h" "--output=${_mesa_fd_out}/ir3/ir3_parser.c"
    DEPENDS "${_mesa_fd}/ir3/ir3_parser.y" "${BISON_EXECUTABLE}")
mesa_generate(
    OUTPUT "${_mesa_fd_out}/ir3/ir3_lexer.c"
    COMMAND "${FLEX_EXECUTABLE}" -o "${_mesa_fd_out}/ir3/ir3_lexer.c" "${_mesa_fd}/ir3/ir3_lexer.l"
    DEPENDS "${_mesa_fd}/ir3/ir3_lexer.l" "${FLEX_EXECUTABLE}")

set(_mesa_fd_gallium_out "${PROJECT_BINARY_DIR}/src/gallium/drivers/freedreno")
mesa_generate(
    OUTPUT "${_mesa_fd_gallium_out}/freedreno_tracepoints.c" "${_mesa_fd_gallium_out}/freedreno_tracepoints.h"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_tracepoints.py"
        -p "${PROJECT_SOURCE_DIR}/src/util/perf/"
        -C "${_mesa_fd_gallium_out}/freedreno_tracepoints.c" -H "${_mesa_fd_gallium_out}/freedreno_tracepoints.h"
    DEPENDS "${PROJECT_SOURCE_DIR}/src/gallium/drivers/freedreno/freedreno_tracepoints.py"
        "${PROJECT_SOURCE_DIR}/src/util/perf/u_trace.py" "${Python3_EXECUTABLE}")
