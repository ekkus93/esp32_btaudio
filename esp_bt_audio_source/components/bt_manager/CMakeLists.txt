set(priv_requires
    nvs_flash
    nvs_storage
    command_interface
    util_safe
    audio_processor
    platform_shim
    esp_timer
    esp_system
    heap)

idf_component_register(
    SRCS
        "bt_manager.c"
        "bt_manager_profiles.c"
        "bt_ctx_lock.c"
        "bt_manager_ops.c"
        "bt_manager_mocks.c"
        "bt_pairing_store.c"
        "bt_scan.c"
        "bt_connection.c"
        "bt_events_gap.c"
        "bt_events_a2dp.c"
        "bt_events_a2dp_binding.c"
        "bt_events_a2dp_data.c"
        "bt_events_avrc.c"
        "bt_app_core.c"
        "bt_connection_manager.c"
        "bt_streaming_manager.c"
        "bt_duplex_state_core.c"
        "bt_duplex_state_audio.c"
        "bt_duplex_state_mode.c"
        "bt_duplex_state_profile.c"
        "bt_duplex_state_transitions.c"
        "bt_duplex_state_strings.c"
        "bt_duplex_state_events.c"
        "bt_duplex_policy.c"
        "bt_hfp_event_contract.c"
        "bt_hfp_ag_lifecycle.c"
        "bt_hfp_ag_events.c"
        "bt_link_role.c"
        "bt_hfp_connection.c"
        "bt_hfp_audio.c"
        "bt_link_sniff.c"
        "bt_afh.c"
        "bt_link_acl.c"
        "bt_hfp_downlink.c"
        "bt_hfp_downlink_alert.c"
        "bt_hfp_sco_raw.c"
        "bt_acl_accept_role.c"
        "bt_a2dp_tx_shrink.c"
        "bt_hfp_msbc.c"
        "bt_hfp_plc.c"
        "bt_hfp_codec_pref.c"
        "bt_hfp_audio_control.c"
        "bt_hfp_audio_control_i2s.c"
        "bt_hfp_audio_control_work.c"
        "bt_hfp_audio_control_events.c"
        "bt_hfp_manager_fd11.c"
        "bt_hfp_manager_fd13.c"
        "bt_hfp_manager_fd16.c"
    INCLUDE_DIRS "include"
    # bt_stack_stub listed BEFORE bt: when CONFIG_APP_NO_BLOBS=y its
    # esp_bt.h wrapper (which #include_next-s the real one and patches the
    # BT_CONTROLLER_INIT_CONFIG_DEFAULT() static_assert poison) must win the
    # header search over the real components/bt/include/**/esp_bt.h — CMake
    # searches -I dirs in REQUIRES list order. Always listed (not gated on
    # CONFIG_APP_NO_BLOBS): that symbol is unresolved during CMake's early
    # requirements-expansion pass (runs before sdkconfig.cmake is generated
    # — see tools/cmake/build.cmake), so a conditional REQUIRES here would
    # always evaluate false regardless of the real Kconfig value. bt_stack_stub
    # itself is a no-op (no sources, no include dir) unless APP_NO_BLOBS=y,
    # matching the pattern components/bt/CMakeLists.txt uses for its own
    # always-unconditional PRIV_REQUIRES.
    REQUIRES bt_stack_stub bt
    PRIV_REQUIRES ${priv_requires}
)

# bt_hfp_msbc.c drives the SBC codec Bluedroid bundles (there is no public
# mSBC API in ESP-IDF 6.1). Its headers are private to the bt component, so
# the include directories are added for that one source file only.
if(CONFIG_BT_ENABLED AND NOT CONFIG_APP_NO_BLOBS)
    idf_component_get_property(bt_dir bt COMPONENT_DIR)
    set(bluedroid_dir "${bt_dir}/host/bluedroid")
    set_source_files_properties(bt_hfp_msbc.c PROPERTIES INCLUDE_DIRECTORIES
        "${bluedroid_dir}/external/sbc/decoder/include;${bluedroid_dir}/external/sbc/encoder/include;${bluedroid_dir}/common/include;${bluedroid_dir}/stack/include;${bluedroid_dir}/config/include;${bt_dir}/common/include;${bt_dir}/common/osi/include")
endif()

# bt_hfp_plc.c runs its search inside the Bluetooth audio callback, which has
# a 2 ms budget. The project default (-Og) leaves its loops unoptimised.
set_source_files_properties(bt_hfp_plc.c PROPERTIES COMPILE_OPTIONS "-O2")

# bt_acl_accept_role.c replaces the role Bluedroid asks for when it accepts an
# incoming link, withholds the role switch it offers when it opens one, and
# keeps the failure of a page from ending a link that is up (see that file). The -u keeps the wrapper in the link: nothing
# else refers to it by name.
if(CONFIG_BT_ENABLED AND NOT CONFIG_APP_NO_BLOBS)
    target_link_libraries(${COMPONENT_LIB} INTERFACE
        "-Wl,--wrap=btsnd_hcic_accept_conn"
        "-u __wrap_btsnd_hcic_accept_conn"
        "-Wl,--wrap=btsnd_hcic_create_conn"
        "-u __wrap_btsnd_hcic_create_conn"
        "-Wl,--wrap=btm_acl_connected"
        "-u __wrap_btm_acl_connected")
endif()

# bt_a2dp_tx_shrink.c gives back the unused three quarters of every A2DP media
# packet buffer as the encoder queues it, and drops packets when the heap is
# low (see that file).
if(CONFIG_BT_ENABLED AND NOT CONFIG_APP_NO_BLOBS)
    target_link_libraries(${COMPONENT_LIB} INTERFACE
        "-Wl,--wrap=fixed_queue_enqueue"
        "-u __wrap_fixed_queue_enqueue")
endif()
