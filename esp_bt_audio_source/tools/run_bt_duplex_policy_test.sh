#!/usr/bin/env bash
set -euo pipefail

project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
repo_dir="$(cd "${project_dir}/.." && pwd)"
unity_dir="${repo_dir}/esp_i2s_source/test/third_party/unity/src"
test_dir="${project_dir}/test/host_test"
build_dir="${test_dir}/build_host_tests/bt_duplex_policy"
binary="${build_dir}/test_bt_duplex_policy"
capability_binary="${build_dir}/test_bt_duplex_policy_capability"
ordering_binary="${build_dir}/test_bt_duplex_policy_ordering"

if [[ ! -f "${unity_dir}/unity.c" || ! -f "${unity_dir}/unity.h" ]]; then
    echo "ERROR: vendored Unity source not found at ${unity_dir}" >&2
    exit 2
fi

mkdir -p "${build_dir}"

common_flags=(
    -std=c11
    -Wall -Wextra -Werror
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -pthread
    -DUNIT_TEST
    -include inttypes.h
    -include stdio.h
    -I"${unity_dir}"
    -I"${test_dir}/mocks/include"
    -I"${test_dir}/mocks"
    -I"${project_dir}/components/command_interface/include"
    -I"${project_dir}/components/bt_manager/include"
    -I"${project_dir}/components/util_safe/include"
    -I"${project_dir}/components/audio_processor/include"
    -I"${project_dir}/components/platform_shim"
)

"${CC:-cc}" "${common_flags[@]}" \
    "${unity_dir}/unity.c" \
    "${project_dir}/components/platform_shim/platform_sync_host.c" \
    "${project_dir}/components/bt_manager/bt_hfp_event_contract.c" \
    "${project_dir}/components/bt_manager/bt_duplex_state_core.c" \
    "${project_dir}/components/bt_manager/bt_duplex_state_audio.c" \
    "${project_dir}/components/bt_manager/bt_duplex_state_mode.c" \
    "${project_dir}/components/bt_manager/bt_duplex_state_transitions.c" \
    "${project_dir}/components/bt_manager/bt_duplex_policy.c" \
    "${project_dir}/components/bt_manager/bt_hfp_manager_fd16.c" \
    "${test_dir}/mocks/bt_hfp_event_command_stub.c" \
    "${test_dir}/mocks/bt_duplex_policy_manager_stub.c" \
    "${test_dir}/test_bt_duplex_policy.c" \
    -o "${binary}"

"${CC:-cc}" "${common_flags[@]}" \
    "${unity_dir}/unity.c" \
    "${project_dir}/components/bt_manager/bt_hfp_event_contract.c" \
    "${project_dir}/components/bt_manager/bt_duplex_policy.c" \
    "${test_dir}/mocks/bt_hfp_event_command_stub.c" \
    "${test_dir}/test_bt_duplex_policy_capability.c" \
    -o "${capability_binary}"

"${CC:-cc}" "${common_flags[@]}" \
    "${unity_dir}/unity.c" \
    "${project_dir}/components/bt_manager/bt_duplex_policy.c" \
    "${test_dir}/test_bt_duplex_policy_ordering.c" \
    -o "${ordering_binary}"

ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" \
UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" \
    "${binary}"

ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" \
UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" \
    "${capability_binary}"

ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" \
UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" \
    "${ordering_binary}"

# A2DP identity binding is the event-side FD-16 boundary. Exercise the real
# manager and event-handler lifecycle targets under ASan and UBSan after the
# pure policy tests complete.
bash "${project_dir}/tools/run_bt_a2dp_binding_lifecycle_test.sh"
