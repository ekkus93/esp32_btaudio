cmake_minimum_required(VERSION 3.10)

project(esp_i2s_source_tests C)

# Host build: pure logic compiled off-device (SPEC §7). Mirrors the
# esp_bt_audio_source host_test harness pattern.
add_compile_definitions(UNIT_TEST)

# Production code uses strcasestr(), a glibc extension gated behind
# _GNU_SOURCE. On-device this is newlib, which does not need the macro.
add_compile_definitions(_GNU_SOURCE)

# Code coverage (gcov/lcov) — used by DOC-1b's run_all_tests-style entry.
option(ENABLE_COVERAGE "Enable code coverage reporting with gcov/lcov" OFF)
if(ENABLE_COVERAGE)
    add_compile_options(--coverage -fprofile-arcs -ftest-coverage)
    add_link_options(--coverage)
endif()

# AddressSanitizer
option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
if(ENABLE_ASAN)
    add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address)
endif()

# UndefinedBehaviorSanitizer
option(ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
if(ENABLE_UBSAN)
    add_compile_options(-fsanitize=undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=undefined)
endif()

# Strict warnings-as-errors (release gate requirement, spec SPEC §18/§17.1)
option(ENABLE_STRICT "Enable strict compiler warnings" ON)
if(ENABLE_STRICT)
    add_compile_options(
        -Wall
        -Wextra
        -Wpedantic
        -Werror
        -Wshadow
        -Wconversion
        -Wsign-conversion
        -Wformat=2
        -Wundef
        -Wcast-qual
        -Wstrict-prototypes
    )
endif()

include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# Unity test framework (vendored — no network fetch, ever).
# Source is a verbatim copy of ThrowTheSwitch/Unity v2.6.0 under
# test/third_party/unity/. Do not reintroduce FetchContent/find_package here:
# a clean offline machine must be able to build and run these tests.
set(UNITY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/unity)
add_library(unity STATIC ${UNITY_DIR}/src/unity.c)
target_include_directories(unity PUBLIC ${UNITY_DIR}/src)

enable_testing()

# --- Component source roots (added per task as host-testable code lands) ---
set(SIGNAL_GEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../components/signal_gen)
set(I2S_OUT_DIR    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/i2s_out)
set(BT_LINK_DIR    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/bt_link)
set(RADIO_DIR      ${CMAKE_CURRENT_SOURCE_DIR}/../../components/radio)
set(WIFI_MGR_DIR   ${CMAKE_CURRENT_SOURCE_DIR}/../../components/wifi_mgr)
set(CTRL_DIR       ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ctrl)

# --- Sanity: proves the harness builds and CTest runs (INFRA-1c) ---
add_executable(test_sanity test_sanity.c)
target_link_libraries(test_sanity unity)
add_test(NAME test_sanity COMMAND test_sanity)

# SIG-1a: signal_gen producers (pure sample math)
add_executable(test_signal_gen test_signal_gen.c ${SIGNAL_GEN_DIR}/signal_gen.c)
target_include_directories(test_signal_gen PRIVATE ${SIGNAL_GEN_DIR}/include)
target_link_libraries(test_signal_gen unity m)
add_test(NAME test_signal_gen COMMAND test_signal_gen)

# WEB-1d: tone controllable test-tone source
add_executable(test_tone test_tone.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/tone/tone.c
    ${SIGNAL_GEN_DIR}/signal_gen.c
    mocks/fake_semphr.c
    mocks/fake_task.c)
target_include_directories(test_tone PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/tone/include
    ${SIGNAL_GEN_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include)
target_link_libraries(test_tone unity m)
add_test(NAME test_tone COMMAND test_tone)

# mic_in: pure tone meter (level, frequency, tone share)
add_executable(test_mic_meter test_mic_meter.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/mic_in/mic_meter.c)
target_include_directories(test_mic_meter PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/mic_in/include)
target_link_libraries(test_mic_meter unity m)
add_test(NAME test_mic_meter COMMAND test_mic_meter)

# afh_feed: pure Wi-Fi channel report for the WROOM32's Bluetooth channel map
add_executable(test_afh_report test_afh_report.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/afh_feed/afh_report.c)
target_include_directories(test_afh_report PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/afh_feed/include)
target_link_libraries(test_afh_report unity)
add_test(NAME test_afh_report COMMAND test_afh_report)

# PR #5 review R7: mic_in.c's reader against a driver mock that takes the
# timeout as the real driver does, in milliseconds. Built once per tick rate:
# the reviewed bug only shows when a tick is not 1 ms. Real threads (the
# reader really blocks in the read), mock time runs 10x fast.
find_package(Threads REQUIRED)
foreach(MIC_IN_TICK_HZ 100 1000)
    add_executable(test_mic_in_${MIC_IN_TICK_HZ}hz test_mic_in.c
        ${CMAKE_CURRENT_SOURCE_DIR}/../../components/mic_in/mic_in.c
        ${CMAKE_CURRENT_SOURCE_DIR}/../../components/mic_in/mic_meter.c
        mocks/fake_esp_err.c)
    target_include_directories(test_mic_in_${MIC_IN_TICK_HZ}hz PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../../components/mic_in/include
        ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs
        ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include)
    target_compile_definitions(test_mic_in_${MIC_IN_TICK_HZ}hz PRIVATE
        UNIT_TEST ESP_PLATFORM configTICK_RATE_HZ=${MIC_IN_TICK_HZ}U)
    target_link_libraries(test_mic_in_${MIC_IN_TICK_HZ}hz unity m Threads::Threads)
    add_test(NAME test_mic_in_${MIC_IN_TICK_HZ}hz COMMAND test_mic_in_${MIC_IN_TICK_HZ}hz)
endforeach()

# SIG-1b: pcm_ring SPSC ring
add_executable(test_pcm_ring test_pcm_ring.c ${I2S_OUT_DIR}/pcm_ring.c)
target_include_directories(test_pcm_ring PRIVATE ${I2S_OUT_DIR}/include)
target_link_libraries(test_pcm_ring unity)
add_test(NAME test_pcm_ring COMMAND test_pcm_ring)

# SIG-1b: i2s_out pure pump (drain / zero-fill / stats)
add_executable(test_i2s_out_pump test_i2s_out_pump.c
    ${I2S_OUT_DIR}/i2s_out_pump.c ${I2S_OUT_DIR}/pcm_ring.c)
target_include_directories(test_i2s_out_pump PRIVATE ${I2S_OUT_DIR}/include)
target_link_libraries(test_i2s_out_pump unity)
add_test(NAME test_i2s_out_pump COMMAND test_i2s_out_pump)

# S3 pre-I2S volume: pure gain scaler
add_executable(test_i2s_out_gain test_i2s_out_gain.c ${I2S_OUT_DIR}/i2s_out_gain.c)
target_include_directories(test_i2s_out_gain PRIVATE ${I2S_OUT_DIR}/include)
target_link_libraries(test_i2s_out_gain unity)
add_test(NAME test_i2s_out_gain COMMAND test_i2s_out_gain)

# LINK-1a: bt_link line/response parser
add_executable(test_bt_link_parser test_bt_link_parser.c ${BT_LINK_DIR}/bt_link_parser.c)
target_include_directories(test_bt_link_parser PRIVATE ${BT_LINK_DIR}/include)
target_link_libraries(test_bt_link_parser unity)
add_test(NAME test_bt_link_parser COMMAND test_bt_link_parser)

# LINK-1b: bt_link session state machine
add_executable(test_bt_link_session test_bt_link_session.c
    ${BT_LINK_DIR}/bt_link_session.c ${BT_LINK_DIR}/bt_link_parser.c)
target_include_directories(test_bt_link_session PRIVATE ${BT_LINK_DIR}/include)
target_link_libraries(test_bt_link_session unity)
add_test(NAME test_bt_link_session COMMAND test_bt_link_session)

# WIFI-1a: wifi_sm STA/AP fallback state machine
add_executable(test_wifi_sm test_wifi_sm.c ${WIFI_MGR_DIR}/wifi_sm.c)
target_include_directories(test_wifi_sm PRIVATE ${WIFI_MGR_DIR}/include)
target_link_libraries(test_wifi_sm unity)
add_test(NAME test_wifi_sm COMMAND test_wifi_sm)

# FIX3 Phase 6: wifi_creds_core pure credential-validation / NVS-string-
# exactness logic. NVS I/O and esp_wifi/esp_netif/mdns are device glue
# (wifi_mgr.c) and are not host-tested, same split as elsewhere in this
# codebase. Two targets from the same source: default (strict) and the
# CONFIG_ESP_I2S_SOURCE_STA_HEX_PSK override, since that Kconfig branch is a
# compile-time #ifdef (same pattern as test_url_policy).
add_executable(test_wifi_creds_core test_wifi_creds_core.c ${WIFI_MGR_DIR}/wifi_creds_core.c)
target_include_directories(test_wifi_creds_core PRIVATE ${WIFI_MGR_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs)
target_link_libraries(test_wifi_creds_core unity)
add_test(NAME test_wifi_creds_core COMMAND test_wifi_creds_core)

add_executable(test_wifi_creds_core_hex_psk_allowed test_wifi_creds_core.c ${WIFI_MGR_DIR}/wifi_creds_core.c)
target_include_directories(test_wifi_creds_core_hex_psk_allowed PRIVATE ${WIFI_MGR_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs)
target_compile_definitions(test_wifi_creds_core_hex_psk_allowed PRIVATE
    CONFIG_ESP_I2S_SOURCE_STA_HEX_PSK RUN_HEX_PSK_ALLOWED_VARIANT)
target_link_libraries(test_wifi_creds_core_hex_psk_allowed unity)
add_test(NAME test_wifi_creds_core_hex_psk_allowed COMMAND test_wifi_creds_core_hex_psk_allowed)

# RADIO-1a: playlist (.pls/.m3u) + ICY metadata parsers
add_executable(test_radio_parse test_radio_parse.c ${RADIO_DIR}/radio_parse.c)
target_include_directories(test_radio_parse PRIVATE ${RADIO_DIR}/include)
target_link_libraries(test_radio_parse unity)
add_test(NAME test_radio_parse COMMAND test_radio_parse)

# RADIO-1c: station store CRUD
add_executable(test_station_store test_station_store.c ${RADIO_DIR}/station_store.c ${RADIO_DIR}/url_policy.c)
target_include_directories(test_station_store PRIVATE ${RADIO_DIR}/include)
target_link_libraries(test_station_store unity)
add_test(NAME test_station_store COMMAND test_station_store)

# RADIO-2b: resampler math
add_executable(test_radio_resampler test_radio_resampler.c ${RADIO_DIR}/radio_resampler.c)
target_include_directories(test_radio_resampler PRIVATE ${RADIO_DIR}/include)
target_link_libraries(test_radio_resampler unity m)
add_test(NAME test_radio_resampler COMMAND test_radio_resampler)

# CTRL-1a: ctrl_cfg MAC validator (NVS glue is ESP_PLATFORM-guarded out on host)
add_executable(test_ctrl_cfg test_ctrl_cfg.c ${CTRL_DIR}/ctrl_cfg.c)
target_include_directories(test_ctrl_cfg PRIVATE
    ${CTRL_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs)
target_link_libraries(test_ctrl_cfg unity)
add_test(NAME test_ctrl_cfg COMMAND test_ctrl_cfg)

# CTRL-1b: boot orchestrator state machine (pure)
add_executable(test_ctrl_sm test_ctrl_sm.c ${CTRL_DIR}/ctrl_sm.c)
target_include_directories(test_ctrl_sm PRIVATE ${CTRL_DIR}/include)
target_link_libraries(test_ctrl_sm unity)
add_test(NAME test_ctrl_sm COMMAND test_ctrl_sm)

# RH-S3-03: radio lifecycle — task creation failure paths
add_executable(test_radio_lifecycle test_radio_lifecycle.c
    test_radio_lifecycle_faults.c
    ${RADIO_DIR}/radio.c
    ${RADIO_DIR}/radio_prebuffer.c
    ${RADIO_DIR}/radio_ring.c
    ${RADIO_DIR}/radio_stream.c
    ${RADIO_DIR}/radio_decode.c
    ${RADIO_DIR}/radio_parse.c
    ${RADIO_DIR}/radio_resampler.c
    ${RADIO_DIR}/url_policy.c
    mocks/freertos_event_group.c
    mocks/fake_semphr.c
    mocks/fake_queue.c
    mocks/fake_esp_err.c
    mocks/compat_strlcpy.c)
target_include_directories(test_radio_lifecycle PRIVATE
    ${RADIO_DIR}
    ${RADIO_DIR}/include
    ${I2S_OUT_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include)
target_compile_definitions(test_radio_lifecycle PRIVATE UNIT_TEST)
target_compile_options(test_radio_lifecycle PRIVATE
    -include ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include/compat_string.h)
target_link_libraries(test_radio_lifecycle unity m)
add_test(NAME test_radio_lifecycle COMMAND test_radio_lifecycle)

# RH-S3-06: pack_s16_msb — signed sample packing without UB
add_executable(test_pack_s16_msb test_pack_s16_msb.c)
target_link_libraries(test_pack_s16_msb unity)
add_test(NAME test_pack_s16_msb COMMAND test_pack_s16_msb)

# RH-S3-01: bt_link request lifecycle — ownership safety
add_executable(test_bt_link_lifecycle test_bt_link_lifecycle.c
    ${BT_LINK_DIR}/bt_link.c
    ${BT_LINK_DIR}/bt_link_session.c
    ${BT_LINK_DIR}/bt_link_parser.c
    mocks/freertos_event_group.c
    mocks/fake_semphr.c
    mocks/fake_esp_err.c
    mocks/fake_uart.c
    mocks/fake_queue.c)
target_include_directories(test_bt_link_lifecycle PRIVATE
    ${BT_LINK_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include)
target_compile_definitions(test_bt_link_lifecycle PRIVATE UNIT_TEST ESP_PLATFORM)
target_link_libraries(test_bt_link_lifecycle unity)
add_test(NAME test_bt_link_lifecycle COMMAND test_bt_link_lifecycle)

# RH-S3-10: ctrl_init() startup ordering — mutex before web UI
add_executable(test_ctrl_init test_ctrl_init.c
    ${CTRL_DIR}/ctrl.c
    ${CTRL_DIR}/ctrl_cfg.c
    ${CTRL_DIR}/ctrl_sm.c
    mocks/fake_semphr.c
    mocks/fake_task.c
    mocks/fake_esp_err.c
    mocks/stubs/ctrl_cfg_host.c
    mocks/stubs/ctrl_device_stubs.c
    mocks/compat_strlcpy.c)
target_include_directories(test_ctrl_init PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs  # stubs take precedence
    ${CTRL_DIR}
    ${CTRL_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include)
target_compile_definitions(test_ctrl_init PRIVATE UNIT_TEST)
target_compile_options(test_ctrl_init PRIVATE
    -include ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include/compat_string.h)
target_link_libraries(test_ctrl_init unity)
add_test(NAME test_ctrl_init COMMAND test_ctrl_init)

# 2.8: boot-sequence — every singleton initializer/start called exactly
# once, read-only WROOM probe. Compiles the real main/main.c; ESP_PLATFORM
# is defined so it sees the real bt_link.h/i2s_out.h device-API
# declarations. Real component include dirs come before mocks/stubs so
# main.c's radio.h/wifi_mgr.h/stations.h/bt_link.h resolve to the real
# headers, not the older simplified stubs those files use for ctrl tests.
set(MAIN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../main)
add_executable(test_main_boot test_main_boot.c
    ${MAIN_DIR}/main.c
    mocks/fake_task.c
    mocks/fake_esp_err.c)
target_include_directories(test_main_boot PRIVATE
    ${MAIN_DIR}
    ${RADIO_DIR}/include
    ${WIFI_MGR_DIR}/include
    ${BT_LINK_DIR}/include
    ${I2S_OUT_DIR}/include
    ${CTRL_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/cmd_console/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/web_ui/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/tone/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/runtime_capabilities/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/afh_feed/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include)
target_compile_definitions(test_main_boot PRIVATE UNIT_TEST ESP_PLATFORM CONFIG_SPIRAM=0)
target_link_libraries(test_main_boot unity)
add_test(NAME test_main_boot COMMAND test_main_boot)

# FIX3 Phase 5A: stations_persist_core pure CRC/blob-validation/migration
# logic. NVS I/O and the mutex are device glue (stations.c) and are not
# host-tested, same split as elsewhere in this codebase.
add_executable(test_stations_persistence test_stations_persistence.c
    ${RADIO_DIR}/stations_persist_core.c
    ${RADIO_DIR}/station_store.c
    ${RADIO_DIR}/url_policy.c)
target_include_directories(test_stations_persistence PRIVATE ${RADIO_DIR}/include)
target_link_libraries(test_stations_persistence unity)
add_test(NAME test_stations_persistence COMMAND test_stations_persistence)

# FIX3 Phase 5B: url_policy pure IPv4/IPv6 SSRF range checks, literal
# parsing, and host extraction. Two targets from the same source: default
# (strict) and the CONFIG_ESP_I2S_SOURCE_ALLOW_LOCAL_STREAMS override,
# since that Kconfig branch is a compile-time #ifdef.
add_executable(test_url_policy test_url_policy.c ${RADIO_DIR}/url_policy.c)
target_include_directories(test_url_policy PRIVATE ${RADIO_DIR}/include)
target_link_libraries(test_url_policy unity)
add_test(NAME test_url_policy COMMAND test_url_policy)

add_executable(test_url_policy_local_streams_allowed test_url_policy.c ${RADIO_DIR}/url_policy.c)
target_include_directories(test_url_policy_local_streams_allowed PRIVATE ${RADIO_DIR}/include)
target_compile_definitions(test_url_policy_local_streams_allowed PRIVATE
    CONFIG_ESP_I2S_SOURCE_ALLOW_LOCAL_STREAMS RUN_LOCAL_STREAMS_ALLOWED_VARIANT)
target_link_libraries(test_url_policy_local_streams_allowed unity)
add_test(NAME test_url_policy_local_streams_allowed COMMAND test_url_policy_local_streams_allowed)

# I2S-1 (docs/UNIT_TESTS2_TODO.md): radio_stream.c's redirect/SSRF-policy
# re-check (resolve_redirect_location, redirect_target_allowed,
# connect_with_redirects), de-static'd via radio_internal.h, plus
# codec_from_ct/ci_contains/reconnect_delay_ms. Links radio_stream.c +
# the real radio_parse.c + url_policy.c; stream_task's (never called)
# references to radio.c-core/radio_ring.c symbols get link-only stubs
# inside the test file itself rather than pulling in that whole subsystem.
add_executable(test_radio_stream_redirects test_radio_stream_redirects.c
    ${RADIO_DIR}/radio_stream.c
    ${RADIO_DIR}/radio_parse.c
    ${RADIO_DIR}/url_policy.c
    mocks/fake_http_client.c
    mocks/fake_semphr.c
    mocks/freertos_event_group.c
    mocks/fake_task.c
    mocks/compat_strlcpy.c)
target_include_directories(test_radio_stream_redirects PRIVATE
    ${RADIO_DIR}
    ${RADIO_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include)
target_compile_definitions(test_radio_stream_redirects PRIVATE UNIT_TEST)
target_compile_options(test_radio_stream_redirects PRIVATE
    -include ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include/compat_string.h)
target_link_libraries(test_radio_stream_redirects unity m)
add_test(NAME test_radio_stream_redirects COMMAND test_radio_stream_redirects)

# I2S-2 (docs/UNIT_TESTS2_TODO.md): radio_ring.c's two SPSC byte rings
# (ring_write/radio_read, pcm_write/radio_pcm_read) — pure logic, no
# ESP_PLATFORM gate; only needs the semaphore mock (no HTTP/event-group/task
# mocks — these functions never touch those).
add_executable(test_radio_ring test_radio_ring.c
    ${RADIO_DIR}/radio_ring.c
    mocks/fake_semphr.c)
target_include_directories(test_radio_ring PRIVATE
    ${RADIO_DIR}
    ${RADIO_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include)
target_compile_definitions(test_radio_ring PRIVATE UNIT_TEST)
target_link_libraries(test_radio_ring unity)
add_test(NAME test_radio_ring COMMAND test_radio_ring)

# FIX3 Phase 3: i2s_out.c lifecycle — join-safety, truthful state
# publication, channel-enabled tracking. Local mocks for the I2S driver,
# xTaskCreate, and the event group (queue-based wait results) — see
# test_i2s_lifecycle.c header comment for why. ESP_PLATFORM is defined so
# i2s_out.h exposes the device API and pcm_ring.c takes its heap_caps
# branch (mocked, not real PSRAM) against a real driver/i2s_std.h stub.
add_executable(test_i2s_lifecycle test_i2s_lifecycle.c
    ${I2S_OUT_DIR}/i2s_out.c
    ${I2S_OUT_DIR}/i2s_out_pump.c
    ${I2S_OUT_DIR}/pcm_ring.c
    mocks/fake_semphr.c
    mocks/fake_esp_err.c)
target_include_directories(test_i2s_lifecycle PRIVATE
    ${I2S_OUT_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/include)
target_compile_definitions(test_i2s_lifecycle PRIVATE UNIT_TEST ESP_PLATFORM configTICK_RATE_HZ=100U)
target_link_libraries(test_i2s_lifecycle unity)
add_test(NAME test_i2s_lifecycle COMMAND test_i2s_lifecycle)
