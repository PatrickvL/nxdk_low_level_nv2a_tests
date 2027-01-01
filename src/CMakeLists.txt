include(XBEUtils REQUIRED)

find_package(NXDK REQUIRED)
find_package(NXDK_SDL2 REQUIRED)
find_package(Threads REQUIRED)

configure_file(configure.h.in configure.h)

find_package(Git QUIET)
set(_GIT_REVISION_HEADER "${CMAKE_CURRENT_BINARY_DIR}/git_revision.h")
add_custom_target(
        git_revision
        ALL
        COMMAND
        "${CMAKE_COMMAND}"
        "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}"
        "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
        "-DINPUT_FILE=${CMAKE_CURRENT_SOURCE_DIR}/git_revision.h.in"
        "-DOUTPUT_FILE=${_GIT_REVISION_HEADER}"
        -P "${CMAKE_SOURCE_DIR}/cmake/modules/GenerateGitRevision.cmake"
        BYPRODUCTS "${_GIT_REVISION_HEADER}"
        COMMENT "Recording git revision"
        VERBATIM
)

# ---------------------------------------------------------------------------
# Vertex Shaders
# ---------------------------------------------------------------------------

include(NV2A_VSH REQUIRED)
generate_nv2a_vshinc_files(
        OUTPUT_VARIABLE _VERTEX_SHADER_FILES
        INCLUDE_DIRECTORIES_VARIABLE _VERTEX_SHADER_INCLUDE_DIRS
        GENERATION_TARGET_VARIABLE _VERTEX_SHADER_GEN_TARGET
        SOURCES
        vsh_tests/vsh_a0_relative.vsh
        vsh_tests/vsh_a0_relative_max_offset.vsh
        vsh_tests/vsh_log.vsh
        vsh_tests/vsh_log_denormal_attr.vsh
        vsh_tests/vsh_log_denormal_const.vsh
        vsh_tests/vsh_mul_denormal_attr.vsh
        vsh_tests/vsh_mul_denormal_const.vsh
        vsh_tests/vsh_compute_round_add.vsh
        vsh_tests/vsh_compute_round_dot.vsh
        vsh_tests/vsh_compute_round_dst.vsh
        vsh_tests/vsh_compute_round_mad.vsh
        vsh_tests/vsh_compute_round_mul.vsh
        vsh_tests/vsh_compute_rugby_projection.vsh
        vsh_tests/vsh_compute_exc_min.vsh
        vsh_tests/vsh_compute_exc_max.vsh
        vsh_tests/vsh_compute_exc_slt.vsh
        vsh_tests/vsh_compute_exc_sge.vsh
        vsh_tests/vsh_compute_exc_rcp.vsh
        vsh_tests/vsh_compute_exc_rcc.vsh
        vsh_tests/vsh_compute_exc_rsq.vsh
        vsh_tests/vsh_compute_exc_expp.vsh
        vsh_tests/vsh_compute_exc_logp.vsh
        vsh_tests/vsh_compute_exc_lit.vsh
        vsh_tests/vsh_compute_exc_mov.vsh
        vsh_tests/vsh_compute_exc_paths_attr.vsh
        vsh_tests/vsh_compute_exc_paths_const.vsh
        vsh_tests/vsh_compute_exc_fog_chain_const.vsh
        vsh_tests/vsh_compute_exc_fog_chain_attr.vsh
        investigatory_tests/vertex_throughput_mov_opos.vsh
)

# ---------------------------------------------------------------------------
# Compiler Options Macros
# ---------------------------------------------------------------------------

macro(set_opt_compile_and_link_options TARGET_NAME)
    target_compile_options(
            "${TARGET_NAME}"
            PRIVATE
            -O3
            -fno-strict-aliasing
            -Wall
            $<$<COMPILE_LANGUAGE:CXX>:-Wno-builtin-macro-redefined>
            -D_USE_MATH_DEFINES
    )
    target_link_options(
            "${TARGET_NAME}"
            PRIVATE
            "/debug:none"
    )
endmacro()

macro(set_compile_and_link_options TARGET_NAME)
    if (CMAKE_BUILD_TYPE MATCHES Debug)
        target_compile_options(
                "${TARGET_NAME}"
                PRIVATE
                -g
                -gdwarf-4
                -O0
                -Wall
                -fstandalone-debug
                $<$<COMPILE_LANGUAGE:CXX>:-Wno-builtin-macro-redefined>
                -D_USE_MATH_DEFINES
        )
        target_link_options(
                "${TARGET_NAME}"
                PRIVATE
                "/debug:full"
        )
    else ()
        set_opt_compile_and_link_options("${TARGET_NAME}")
    endif ()
endmacro()

# ---------------------------------------------------------------------------
# Test Artifact Generation Macro
# Usage: create_nxdk_test_artifact(target_name "XBE Title" source1.cpp source2.cpp ...)
# ---------------------------------------------------------------------------

macro(create_test_xiso TARGET_NAME XBE_TITLE)
    add_executable(
            ${TARGET_NAME}
            ${ARGN}
            ${_VERTEX_SHADER_FILES}
    )

    split_debug(${TARGET_NAME})

    set_compile_and_link_options(${TARGET_NAME})

    target_include_directories(
            ${TARGET_NAME}
            PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}"
            "${CMAKE_CURRENT_BINARY_DIR}"
            ${_VERTEX_SHADER_INCLUDE_DIRS}
            "${CMAKE_SOURCE_DIR}/third_party"
    )

    target_link_libraries(
            ${TARGET_NAME}
            PRIVATE
            test_util
            NXDK::NXDK
            NXDK::NXDK_CXX
            NXDK::SDL2
            pbkitplusplus
            PRIVATE
            printf
    )

    if (DEFINED _VERTEX_SHADER_GEN_TARGET)
        add_dependencies(
                ${TARGET_NAME}
                ${_VERTEX_SHADER_GEN_TARGET}
        )
    endif ()

    set(XBE_TARGET "${TARGET_NAME}_xiso")

    add_xbe(
            ${XBE_TARGET} "${CMAKE_CURRENT_BINARY_DIR}/${TARGET_NAME}.exe"
            TITLE "${XBE_TITLE}"
            RESOURCE_ROOTS
            "${CMAKE_SOURCE_DIR}/resources"
            RESOURCE_DIRS
            "${CMAKE_SOURCE_DIR}/resources"
    )

    add_xiso(${TARGET_NAME}_xiso ${XBE_TARGET})

endmacro()


# ---------------------------------------------------------------------------
# Test Support Library
# ---------------------------------------------------------------------------

add_library(
        test_util
        STATIC
        test_log.cpp
        test_log.h
        test_runner.cpp
        test_runner.h
        test_util.cpp
        test_util.h
)
set_compile_and_link_options(test_util)
target_include_directories(
        test_util
        PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/third_party"
        "${CMAKE_CURRENT_BINARY_DIR}"
)
add_dependencies(test_util git_revision)
target_link_libraries(
        test_util
        PUBLIC
        NXDK::NXDK
        NXDK::NXDK_CXX
        NXDK::SDL2
        pbkitplusplus
        printf
)


# ---------------------------------------------------------------------------
# Target Definitions
# ---------------------------------------------------------------------------

# ptimer_alarm_test
create_test_xiso(
        ptimer_alarm_test
        "PTIMER alarm test"
        ptimer_alarm_main.cpp
        test_suite.h
        ptimer_tests/ptimer_test_common.cpp
        ptimer_tests/ptimer_test_common.h
        ptimer_tests/test_alarm_adjust_preserves_pending_flag.cpp
        ptimer_tests/test_alarm_adjust_preserves_pending_flag.h
        ptimer_tests/test_alarm_rearm.cpp
        ptimer_tests/test_alarm_rearm.h
        ptimer_tests/test_alarm_rollover_and_periodicity.cpp
        ptimer_tests/test_alarm_rollover_and_periodicity.h
        ptimer_tests/test_alarm_set_in_the_past.cpp
        ptimer_tests/test_alarm_set_in_the_past.h
        ptimer_tests/test_alarm_target_zero.cpp
        ptimer_tests/test_alarm_target_zero.h
        ptimer_tests/test_alarm_unaligned_target.cpp
        ptimer_tests/test_alarm_unaligned_target.h
        ptimer_tests/test_alarm_unprogrammed.cpp
        ptimer_tests/test_alarm_unprogrammed.h
        ptimer_tests/test_clock_scaling_ratios.cpp
        ptimer_tests/test_clock_scaling_ratios.h
        ptimer_tests/test_interrupt_acknowledge.cpp
        ptimer_tests/test_interrupt_acknowledge.h
        ptimer_tests/test_interrupt_masking.cpp
        ptimer_tests/test_interrupt_masking.h
        ptimer_tests/test_alarm_flag_is_set_while_masked.cpp
        ptimer_tests/test_alarm_flag_is_set_while_masked.h
        ptimer_tests/test_alarm_flag_is_set_while_masked_reset_time.cpp
        ptimer_tests/test_alarm_flag_is_set_while_masked_reset_time.h
        ptimer_tests/test_register_bitmasks.cpp
        ptimer_tests/test_register_bitmasks.h
        ptimer_tests/test_time_register_read_write.cpp
        ptimer_tests/test_time_register_read_write.h
        ptimer_tests/test_time_register_rollover.cpp
        ptimer_tests/test_time_register_rollover.h
        ptimer_tests/test_zero_divisor_clock.cpp
        ptimer_tests/test_zero_divisor_clock.h
)

# pfifo_test
create_test_xiso(
        pfifo_test
        "NV2A PFIFO test"
        pfifo_main.cpp
        test_suite.h
        pfifo_tests/pfifo_test_common.cpp
        pfifo_tests/pfifo_test_common.h
        pfifo_tests/test_pfifo_cache1_depth.cpp
        pfifo_tests/test_pfifo_cache1_depth.h
        pfifo_tests/test_pfifo_cache1_status_flags.cpp
        pfifo_tests/test_pfifo_cache1_status_flags.h
        pfifo_tests/pfifo_pusher_test_common.cpp
        pfifo_tests/pfifo_pusher_test_common.h
        pfifo_tests/test_pfifo_pusher_errors.cpp
        pfifo_tests/test_pfifo_pusher_errors.h
)

# pfifo_kick_latency_test
create_test_xiso(
        pfifo_kick_latency_test
        "NV2A PFIFO kick latency test"
        investigatory_tests/pfifo_kick_latency_main.cpp
        investigatory_tests/test_pfifo_kick_latency.cpp
        investigatory_tests/test_pfifo_kick_latency.h
        pfifo_tests/pfifo_test_common.cpp
        pfifo_tests/pfifo_test_common.h
        test_suite.h
)

# pfifo_pusher_subroutines_test
create_test_xiso(
        pfifo_pusher_subroutines_test
        "NV2A PFIFO pusher subroutines test"
        investigatory_tests/pfifo_pusher_subroutines_main.cpp
        investigatory_tests/test_pfifo_pusher_subroutines.cpp
        investigatory_tests/test_pfifo_pusher_subroutines.h
        pfifo_tests/pfifo_pusher_test_common.cpp
        pfifo_tests/pfifo_pusher_test_common.h
        pfifo_tests/pfifo_test_common.cpp
        pfifo_tests/pfifo_test_common.h
        test_suite.h
)

# pgraph_flip_stall_test
create_test_xiso(
        pgraph_flip_stall_test
        "NV2A PGRAPH flip stall test"
        investigatory_tests/pgraph_flip_stall_main.cpp
        investigatory_tests/test_pgraph_flip_stall.cpp
        investigatory_tests/test_pgraph_flip_stall.h
        pfifo_tests/pfifo_test_common.cpp
        pfifo_tests/pfifo_test_common.h
        test_suite.h
)

# pgraph_errors_test
create_test_xiso(
        pgraph_errors_test
        "NV2A PGRAPH errors test"
        investigatory_tests/pgraph_errors_main.cpp
        investigatory_tests/pgraph_error_common.cpp
        investigatory_tests/pgraph_error_common.h
        investigatory_tests/test_pgraph_errors.cpp
        investigatory_tests/test_pgraph_errors.h
        pfifo_tests/pfifo_test_common.cpp
        pfifo_tests/pfifo_test_common.h
        test_suite.h
)

# pgraph_vertex_throughput_test
create_test_xiso(
        pgraph_vertex_throughput_test
        "NV2A PGRAPH vertex throughput test"
        investigatory_tests/pgraph_vertex_throughput_main.cpp
        investigatory_tests/pgraph_error_common.cpp
        investigatory_tests/pgraph_error_common.h
        investigatory_tests/test_pgraph_vertex_throughput.cpp
        investigatory_tests/test_pgraph_vertex_throughput.h
        pfifo_tests/pfifo_test_common.cpp
        pfifo_tests/pfifo_test_common.h
        test_suite.h
)

# pgraph_write_nothing_test: may hang PGRAPH on hardware, so it runs on its own.
option(
        INCLUDE_HARD_REBOOT_REQUIRED_TESTS
        "Include test cases known to hang the hardware until a power cycle"
        OFF
)
create_test_xiso(
        pgraph_write_nothing_test
        "NV2A PGRAPH write nothing test"
        investigatory_tests/pgraph_write_nothing_main.cpp
        investigatory_tests/pgraph_error_common.cpp
        investigatory_tests/pgraph_error_common.h
        investigatory_tests/test_pgraph_write_nothing.cpp
        investigatory_tests/test_pgraph_write_nothing.h
        pfifo_tests/pfifo_test_common.cpp
        pfifo_tests/pfifo_test_common.h
        test_suite.h
)
if (INCLUDE_HARD_REBOOT_REQUIRED_TESTS)
    target_compile_definitions(
            pgraph_write_nothing_test
            PRIVATE
            INCLUDE_HARD_REBOOT_REQUIRED_TESTS
    )
endif ()

# pfifo_cache1_test
create_test_xiso(
        pfifo_cache1_test
        "PFIFO CACHE1 test"
        investigatory_tests/pfifo_cache1_main.cpp
)

# clock_test
create_test_xiso(
        clock_test
        "Clock test"
        investigatory_tests/clock_main.cpp
)

# m2mf_test
create_test_xiso(
        m2mf_test
        "NV2A Class 0x39 M2MF test"
        m2mf_main.cpp
        test_suite.h
        m2mf_tests/m2mf_test_common.cpp
        m2mf_tests/m2mf_test_common.h
        m2mf_tests/test_m2mf_alignment_odd_sizes.cpp
        m2mf_tests/test_m2mf_alignment_odd_sizes.h
        m2mf_tests/test_m2mf_alignment_phases.cpp
        m2mf_tests/test_m2mf_alignment_phases.h
        m2mf_tests/test_m2mf_batching_causal_chain.cpp
        m2mf_tests/test_m2mf_batching_causal_chain.h
        m2mf_tests/test_m2mf_batching_independent.cpp
        m2mf_tests/test_m2mf_batching_independent.h
        m2mf_tests/test_m2mf_format.cpp
        m2mf_tests/test_m2mf_format.h
        m2mf_tests/test_m2mf_framebuffer.cpp
        m2mf_tests/test_m2mf_framebuffer.h
        m2mf_tests/test_m2mf_large_pitch.cpp
        m2mf_tests/test_m2mf_large_pitch.h
        m2mf_tests/test_m2mf_linear_copy.cpp
        m2mf_tests/test_m2mf_linear_copy.h
        m2mf_tests/test_m2mf_max_line_count.cpp
        m2mf_tests/test_m2mf_max_line_count.h
        m2mf_tests/test_m2mf_min_transfer.cpp
        m2mf_tests/test_m2mf_min_transfer.h
        m2mf_tests/test_m2mf_notifier_record.cpp
        m2mf_tests/test_m2mf_notifier_record.h
        m2mf_tests/test_m2mf_notifier_switching.cpp
        m2mf_tests/test_m2mf_notifier_switching.h
        m2mf_tests/test_m2mf_pitched_asymmetric.cpp
        m2mf_tests/test_m2mf_pitched_asymmetric.h
        m2mf_tests/test_m2mf_pitched_packing.cpp
        m2mf_tests/test_m2mf_pitched_packing.h
        m2mf_tests/test_m2mf_pitched_symmetric.cpp
        m2mf_tests/test_m2mf_pitched_symmetric.h
        m2mf_tests/test_m2mf_sysmem_to_vram.cpp
        m2mf_tests/test_m2mf_sysmem_to_vram.h
        m2mf_tests/test_m2mf_vram_to_sysmem.cpp
        m2mf_tests/test_m2mf_vram_to_sysmem.h
        m2mf_tests/test_m2mf_vram_to_vram.cpp
        m2mf_tests/test_m2mf_vram_to_vram.h
        m2mf_tests/test_m2mf_zero_size.cpp
        m2mf_tests/test_m2mf_zero_size.h
)

# vsh_test
create_test_xiso(
        vsh_test
        "NV2A programmable vertex shader tests"
        vsh_main.cpp
        test_suite.h
        vsh_tests/vsh_test_common.cpp
        vsh_tests/vsh_test_common.h
        vsh_tests/test_vsh_a0_before_start.cpp
        vsh_tests/test_vsh_a0_before_start.h
        vsh_tests/test_vsh_a0_beyond_end.cpp
        vsh_tests/test_vsh_a0_beyond_end.h
        vsh_tests/test_vsh_a0_offset_beyond_end.cpp
        vsh_tests/test_vsh_a0_offset_beyond_end.h
        vsh_tests/test_vsh_log_negative_exponent.cpp
        vsh_tests/test_vsh_log_negative_exponent.h
        vsh_tests/test_vsh_log_denormal.cpp
        vsh_tests/test_vsh_log_denormal.h
        vsh_tests/vsh_rounding_common.cpp
        vsh_tests/vsh_rounding_common.h
        vsh_tests/test_vsh_rounding_add.cpp
        vsh_tests/test_vsh_rounding_add.h
        vsh_tests/test_vsh_rounding_dot.cpp
        vsh_tests/test_vsh_rounding_dot.h
        vsh_tests/test_vsh_rounding_dst.cpp
        vsh_tests/test_vsh_rounding_dst.h
        vsh_tests/test_vsh_rounding_expp.cpp
        vsh_tests/test_vsh_rounding_expp.h
        vsh_tests/test_vsh_rounding_lit.cpp
        vsh_tests/test_vsh_rounding_lit.h
        vsh_tests/test_vsh_rounding_logp.cpp
        vsh_tests/test_vsh_rounding_logp.h
        vsh_tests/test_vsh_rounding_mad.cpp
        vsh_tests/test_vsh_rounding_mad.h
        vsh_tests/test_vsh_rounding_mul.cpp
        vsh_tests/test_vsh_rounding_mul.h
        vsh_tests/test_vsh_rounding_rcp.cpp
        vsh_tests/test_vsh_rounding_rcp.h
        vsh_tests/test_vsh_rounding_rsq.cpp
        vsh_tests/test_vsh_rounding_rsq.h
        vsh_tests/test_vsh_rugby_projection.cpp
        vsh_tests/test_vsh_rugby_projection.h
        vsh_tests/vsh_exceptional_common.cpp
        vsh_tests/vsh_exceptional_common.h
        vsh_tests/test_vsh_exceptional_mac.cpp
        vsh_tests/test_vsh_exceptional_mac.h
        vsh_tests/test_vsh_exceptional_ilu.cpp
        vsh_tests/test_vsh_exceptional_ilu.h
        vsh_tests/test_vsh_exceptional_paths.cpp
        vsh_tests/test_vsh_exceptional_paths.h
)

# pgraph_ctx_switch_test
create_test_xiso(
        pgraph_ctx_switch_test
        "NV2A PGRAPH context switch test"
        pgraph_ctx_switch_main.cpp
        test_suite.h
        pgraph_ctx_switch_tests/test_pgraph_ctx_vsh_constants.cpp
        pgraph_ctx_switch_tests/test_pgraph_ctx_vsh_constants.h
)

# xemu_guest_info
create_test_xiso(
        xemu_guest_info_test
        "xemu guest info test"
        investigatory_tests/xemu_guest_info_test.cpp
        investigatory_tests/xemu_guest_info.h
        logger.cpp
        logger.h
)
