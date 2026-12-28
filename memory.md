<!-- Entries dated before 2026-09-11 (3-month window) were moved to memory_archive.md on 2026-12-11. See that file for full history back to 2025-01-13. -->

## 2026-11-07T23:48:49Z - Claude Sonnet 5.5 - /init review of root CLAUDE.md

- Added esp_i2s_source host/verify/device-gate commands, serial port split (S3 ttyACM, WROOM32 ttyUSB0), bt CI sanitizer/layering scripts, run_all_tests.py location, project skills list, AGENTS.md sync note.
- Synced AGENTS.md as a copy of CLAUDE.md.
- Pending (not done): .claude/settings.json layering hook has stale path (/home/phil/work/esp32/...); bbgw_i2s_source_ci.yml targets moved dir; lint-n-test-i2s suite count stale; ESP-IDF path differs between CLAUDE.md (esp/v5.5.1/esp-idf) and CI (esp/esp-idf), unverified.

## 2026-11-07T23:56:09Z - Claude Sonnet 5.5 - Follow-up fixes after /init review

- Fixed stale layering-hook path in .claude/settings.json (now /home/phil/work/esp32_btaudio/...).
- Repointed bbgw_i2s_source_ci.yml paths/working-directory/coverage file to archive/bbgw_i2s_source (workflow not run; consider deleting since project is archived).
- Added "Python environment" section to CLAUDE.md (reuse root uv-managed .venv, uv pip install, no pyproject/uv.lock); AGENTS.md re-synced.

## 2026-11-08T01:23:17Z - Claude Sonnet 5.5 - ESP-IDF 5.5.1 -> 6.1 upgrade (sdkconfig, CI, docs)

- Firmware and test_manager/test_app_audio/test_bluetooth build on IDF 6.1 (EIM install at ~/.espressif/v6.1). Host tests 1206/1206, 15 sanitizer scripts pass. Not run on hardware.
- Code port (commit 9826a509): i2s_port_t -> int, esp_driver_* requirements, bt_idf_compat.h (STOPPED/REMOTE_SUSPEND/MEDIA_CTRL_STOP were already aliases in 5.5.1, so no behavior change), malloc instead of osi_malloc, test_utils path moved to tools/test_apps.
- Regenerated esp_bt_audio_source/sdkconfig with 6.1 (143 options removed, 219 added, 5 changed; none referenced by project code). CI no longer greps CONFIG_BTDM_CTRL_BR_EDR_MAX_SYNC_CONN_EFF (option removed in 6.1). ci-device-build.yml now installs v6.1.
- Docs updated to EIM activation (. $HOME/.espressif/tools/activate_idf_v6.1.sh). Historical closeouts/specs deliberately left at v5.5.1.
- Pending: scripts still hardcode $HOME/esp/esp-idf/export.sh (tools/run_unity.py, tools/run_all_tests.py help, esp_bt_audio_source/tools/flash_*.{py,sh}); esp_i2s_source still on 5.5.1 incl. test_device unit-test-app path; test_app_audio/dependencies.lock holds a machine-local path and is uncommitted; CI on 6.1 and hardware runs unverified.

## 2026-11-08T01:27:42Z - Claude Sonnet 5.5 - IDF env scripts: support EIM activation

- Added esp_bt_audio_source/tools/idf_env.py (finds EIM activate_idf_<ver>.sh, else $IDF_PATH/export.sh, else ~/esp/esp-idf/export.sh; `--idf-path` prints the IDF dir) with 12 pytest cases in tools/tests/test_idf_env.py.
- run_unity.py, flash_and_verify_spiffs.py and flash_with_spiffs.sh now use it instead of hardcoded $HOME/esp/esp-idf/export.sh; run_all_tests.py help/docstring point at the activate script.
- GOTCHA: EIM activate_idf_*.sh calls `exit 1` when sourced from inside a script file (it checks $0 against bash/sh/dash) and fails under `set -u`. Always source it via `bash -c`/`sh -c` (as run_unity.py, tools/rat and flash_with_spiffs.sh do), never from a script body.
- Verified without hardware: flash_with_spiffs.sh structure under set -euo pipefail with flash commands swapped for version checks; nothing was flashed.
- Still on 5.5.1 paths: esp_i2s_source scripts (s3_device_gate.sh, s3_flash_run.sh) and docs.

## 2026-11-08T02:10:45Z - Claude Sonnet 5.5 - esp_i2s_source ported to ESP-IDF 6.1

- esp_i2s_source (esp32s3), test/test_device and test/wifi_simple all build on IDF 6.1; host tests 27/27 (also under -std=gnu23). Not flashed or run on hardware.
- web_ui: IDF 6.0 removed the built-in `json` component -> espressif/cjson (declared in main/idf_component.yml, required as espressif__cjson). main manifest now requires idf >=6.1; dependencies.lock regenerated (cjson 1.7.19~2, idf 6.1.0, lock format 3.0.0).
- bt_link/i2s_out: legacy `driver` requirement -> esp_driver_uart / esp_driver_i2s.
- test_device: same test_utils fix as bt test_app_audio (version-aware EXTRA_COMPONENT_DIRS, manifest and machine-local lock deleted). 6.x also errors on nonexistent INCLUDE_DIRS: removed main "include" and made the empty test_command_interface stub `idf_component_register()`.
- tools/s3_flash_run.sh and s3_device_gate.sh: no longer source export.sh in the script body; they re-exec themselves inside the IDF env via esp_bt_audio_source/tools/idf_env.py (see EIM exit-1 gotcha above). esptool.py/underscore spellings -> esptool + hyphenated (esptool 5; old forms still work but warn, and one call hides all output).
- sdkconfig.defaults: all 12 entries survive in the 6.1 config. For esp_bt_audio_source, 7 defaults differ from the tracked sdkconfig (GOEPC, WIFI, COEX, GATT*, SMP) but identically before and after the upgrade (tracked sdkconfig wins over defaults).
- NOTE: /dev/ttyACM0 is the S3 (Espressif USB-JTAG) and the user is not in the dialout group, so serial access fails with EACCES until that is fixed. During testing, s3_flash_run.sh/s3_device_gate.sh --no-flash were run against it by mistake; both failed with permission denied before reaching the device.

## 2026-11-08T02:16:15Z - Claude Sonnet 5.5 - CI workflow for esp_i2s_source

- Added .github/workflows/ci-i2s-source.yml: host-tests job (run_host_tests.sh --strict, --strict --asan, --strict --ubsan, pytest tools/test_s3_gate_assert.py) and device-build job (ESP-IDF v6.1, install.sh esp32s3, clean reconfigure + dependencies.lock must not change, idf.py build of the firmware, test/test_device and test/wifi_simple). Compile only; no flash. Triggers on esp_i2s_source/** and the workflow file. The tracked main/www/index.html.gz means no Node step is needed. Not yet run on GitHub.
- Found and fixed existing LeakSanitizer failures in test_radio_ring and test_radio_stream_redirects: setUp created mutexes with the mock xSemaphoreCreateMutex() and tearDown was empty. tearDown now calls vSemaphoreDelete. esp_i2s_source had no CI, so `run_host_tests.sh --asan` had been failing unnoticed (2/27).
- idf.py infers esp32s3 from sdkconfig.defaults (no IDF_TARGET needed). Verified locally: strict/asan/ubsan 27/27, and the CI reconfigure leaves dependencies.lock unchanged.

## 2026-11-08T02:31:17Z - Claude Sonnet 5.5 - S3 device gate on IDF 6.1: PASS

- Ran tools/s3_device_gate.sh (build + flash + boot + assert) on the ESP32-S3 at /dev/ttyACM0 (QFN56 rev v0.2), via `sg dialout -c` because the login session predates the dialout group change. User approved the flash.
- GATE: PASS. no_crash, boot_complete (BOOT|COMPLETE required_ok=1, web UI on :80), boot_ready (psram 8192 KB) OK. Warnings only: wifi_sta not associated (no stored creds, NVS_NOT_FOUND), i2s idle (bytes=0, no clock from the WROOM32), link self-test absent (WROOM32 not attached). Those need the companion board / a known AP; they are warn-only by default.
- Validated for real: the idf_env.py re-exec preamble under EIM, esptool 5.6.0 with hyphenated args (write-flash, watchdog-reset), and the ACM0->ACM1 re-enumeration rescan. App was 1,837,184 bytes. The S3 now runs the IDF 6.1 build.
- Not covered: Gates B-F (UART link, I2S clocks, tone, radio, soak) need the WROOM32 / network.

## 2026-12-11T12:11:08Z - Claude Opus 5.5 - Refresh root CLAUDE.md/AGENTS.md via /init review

- Fixed stale claims: ci_check_main_layering.sh is not run by any CI workflow (only the .claude hook and lint skills); esp_i2s_source is now covered by ci-i2s-source.yml.
- Documented the flake8 gate, verify_host.sh's vitest step, s3_device_gate.sh --no-flash, and the sdkconfig HFP/SCO lines checked by ci-device-build.yml.
- Archived the 53 pre-2026-09-11 entries (2026-07-21..2026-08-01) from memory.md to the top of memory_archive.md, in original order; updated both header comments.
- Pending: esp_bt_audio_source/CLAUDE.md should say to run run_all_tests.py from the repo root.

## 2026-12-11T12:14:40Z - Claude Opus 5.5 - Fix test-runner paths in esp_bt_audio_source/CLAUDE.md

- The Python section said `python tools/run_all_tests.py` with no working directory; that script exists only in the root `tools/`. The note now says to run it from the repo root.
- `run_unity.py` is no longer shown as a bare command: it flashes a device test project, requires `--port`, and uses cwd as `--project-root`. The note says so and asks for confirmation before running it directly.

## 2026-12-11T12:15:48Z - Claude Opus 5.5 - Fix broken references in untracked .agents/skills

- `.agents/skills/` (untracked Codex copies of the four .claude skills) pointed lint-n-test and lint-n-test-bt at `esp_bt_audio_source/AGENTS.md`, which doesn't exist. Repointed both to `esp_bt_audio_source/CLAUDE.md`. Kept the copies at the user's request, still untracked.

## 2026-12-11T12:22:29Z - Claude Opus 5.5 - /lint-n-test host-only pass at 20860124

- Host sweep (`tools/run_all_tests.py --no-device --no-standalone`): 1206/1206 cases passed. Device suites not run: no WROOM32 on /dev/ttyUSB0; the user will supply one later.
- clang-tidy and the main.c layering check had nothing to check (no C changes). flake8 (advisory): 248 findings, mostly E231/E501/W293, concentrated in tools/rat/host.py and tools/jitter_report.py.
- Skill path mismatch: run_all_tests.py writes its summary to repo-root `tmp/run_all_tests_summary.json`, not the `esp_bt_audio_source/tmp/` path the lint-n-test skill names.

## 2026-12-11T12:23:01Z - Claude Opus 5.5 - Fix summary path in lint-n-test skills

- lint-n-test and lint-n-test-bt (in .claude/skills and the untracked .agents/skills copies) named `esp_bt_audio_source/tmp/run_all_tests_summary.json`; run_all_tests.py writes `tmp/run_all_tests_summary.json` at the repo root. Corrected all four.

## 2026-12-24T22:20:38Z - Claude Fable 5.2 - Status check: no GitHub Actions runs since 2026-08-01

- GitHub shows zero workflow runs created after 2026-08-01, and zero check runs on 9826a509 (IDF 6.1 port) and 65f71604 (branch head), although both are pushed and the workflows are listed as active. `ci-i2s-source.yml` does not appear in `gh workflow list` at all. Cause not investigated.
- So the IDF 6.1 port of both projects is verified only locally (builds, host tests 1206/1206, S3 gate A); CI on 6.1 and WROOM32 hardware runs are still outstanding.
- Branch feature/esp-bt-audio-duplex is 194 commits ahead of master and 4 behind; PR #2 merged 2026-07-27 and there is no open PR. docs/ACTIVE_TODOS_TODO.md has 0 of 34 boxes checked.

## 2026-12-24T22:50:38Z - Claude Fable 5.2 - Duplex test rig plan; arisu Bluetooth survey (read-only)

- Plan agreed with the user: test full duplex with the S3 on the WROOM32's wired side (S3 tone generator plus on-device measurement of the returned mic audio first; USB audio to the computer as a later option) and the laptop arisu (ssh phil@arisu.local, key auth) as the Bluetooth peer.
- arisu: Ubuntu 22.04.5, kernel 6.8, BlueZ 5.64, PulseAudio 15.99.1 with module-bluez5-discover (PipeWire 0.3.48 runs but is not the audio server; no wireplumber, no ofono). Adapter E8:FB:1C:25:E4:C2 is the "laptop adapter" MAC hardcoded in laptop_bt_tests/conftest.py. This dev machine is kawa (adapter 98:5F:41:11:AB:74).
- arisu registers A2DP sink/source, Headset and Handsfree Audio Gateway, but NOT Hands-Free (0x111E), so as configured it cannot be the headset for the WROOM32's HFP AG. PulseAudio 15 needs oFono for that role; sudo on arisu needs a password, so nothing can be installed non-interactively.
- No-install alternative: python3-dbus and python3-gi are present and Python has BTPROTO_SCO, so a script can register the Hands-Free profile with BlueZ, do the AT handshake and exchange raw 8 kHz PCM over an SCO socket. Unverified risk: PulseAudio may also claim the SCO link.
- arisu's cached record for ESP_A2DP_SRC (A0:B7:65:2B:E6:5E, paired, trusted) lists only A2DP/AVRCP, no HFP AG UUID; probably cached before the duplex firmware. Recheck with the board. No serial devices are attached to arisu or kawa right now.

## 2026-12-24T22:58:07Z - Claude Fable 5.2 - kawa (dev machine) set up as the Bluetooth test peer

- Decision: use kawa's own adapter (98:5F:41:11:AB:74) as the Bluetooth peer for WROOM32 duplex tests instead of arisu. kawa: Debian 13, BlueZ 5.82, PipeWire 1.4.2 / WirePlumber 0.5.8, whose native backend includes the HFP hands-free role (no oFono, no custom AT/SCO script).
- kawa was send-only: ~/.config/wireplumber/wireplumber.conf.d/51-bluez-send-only.conf sets roles [a2dp_source], and /etc/wireplumber/wireplumber.conf.d/99-bluez-a2dp-source.conf overrides to [a2dp_source hsp_ag hfp_ag].
- Added ~/.config/wireplumber/wireplumber.conf.d/99-zz-esp32-test-peer.conf with override.bluez5.roles = [ a2dp_source a2dp_sink hsp_ag hfp_ag hfp_hf ] (name sorts after the /etc file so it wins; no sudo). After `systemctl --user restart wireplumber` the adapter advertises Audio Sink and Handsfree (0x111E). Undo: delete the file and restart wireplumber.
- The existing 51 file limits codecs to [sbc], so HFP will negotiate CVSD (8 kHz), not mSBC.
- Echo-2HK (74:75:48:C5:01:38) dropped on the restart and was reconnected; it still works as an output. Disconnect it during tests (user approved).
- Not yet verified (needs the WROOM32): pairing kawa with it, HFP service-level connection, SCO audio in both directions.

## 2026-12-24T23:12:01Z - Claude Fable 5.2 - First hardware run of the IDF 6.1 firmware on a WROOM32: two blockers found

- New board on /dev/ttyUSB0: ESP32-D0WD-V3 rev 3.1, 4 MB flash (image header says 2 MB), base MAC a0:b7:65:2c:86:ec, Bluetooth MAC A0:B7:65:2C:86:EE. Not the board in laptop_bt_tests/conftest.py (A0:B7:65:2B:E6:5E). The user gave standing permission to flash and overwrite this board. The S3 is also attached on /dev/ttyACM0.
- Built 65f71604 on IDF 6.1 and flashed with tools/flash_with_spiffs.sh. Boots cleanly; console, HELP (36 commands) and HFP STATUS work. Opening /dev/ttyUSB0 resets the board (auto-reset circuit), so a test session must hold the port open.
- Paired with kawa (98:5F:41:11:AB:74) via `PAIR` from the board with a NoInputNoOutput agent on kawa; kawa trusts the board. A2DP profile connects. kawa sees the board's HFP AG service (0x111F).
- BLOCKER 1: A2DP streaming never starts. bt_start_audio (bt_manager_ops.c) requires free DRAM > 64 KiB, but MEM reports DRAM=62372 idle after boot and ~56.5 KiB with A2DP connected ("skipping start due to low memory ... Auto-start after connect -> ESP_ERR_NO_MEM"). `START` still answers OK|START|STARTED while HFP STATUS shows A2DP_AUDIO=STOPPED and DIAG shows STREAM=0.
- BLOCKER 2: `HFP MODE HFP_FULL` (A2DP connected) prints EVENT|HFP|MODE|DISABLED|HFP_FULL|COMMAND|1 and then panics: "A stack overflow in task cmd_proc has been detected"; the board reboots. cmd_proc is created in main.c with a 4096-byte stack.
- Static RAM (idf.py size): DRAM .bss+.data 77391 bytes, libbt.a 38441 of it; IRAM 90% used. sdkconfig has BTDM dual-mode controller, GOEPC and Wi-Fi enabled although only Classic BT is used; candidates for reclaiming memory, not yet tried.
- Not reached: HFP service-level connection, SCO audio in either direction, I2S0 mic output (GPIO32/33/27). Whether either blocker predates the 6.1 port is unknown; the duplex firmware had not been run on hardware before.
- kawa left with the Echo reconnected, discoverable off, test helpers stopped. Scratch serial log is not preserved.

## 2026-12-25T00:10:25Z - Claude Fable 5.2 - Hardware bring-up of duplex firmware against kawa: 6 fixes, call audio still silent

Tested on the WROOM32 (BT A0:B7:65:2C:86:EE) with kawa as A2DP sink + HFP hands-free peer (PipeWire 1.4.2 native hfp_hf). All changes uncommitted. Host tests 1206/1206, device build OK, `idf.py reconfigure` leaves sdkconfig unchanged, layering check passes.

Fixed (each reproduced on hardware first):
- sdkconfig: BTDM dual-mode controller -> BR/EDR only, Wi-Fi SW coexistence off. IRAM 90% -> 77%; internal free +15 KiB. (GOEPC and ESP_WIFI_ENABLED are promptless in IDF 6.1; the lines for them in sdkconfig.defaults have no effect.) The mode change invalidated the stored bond with kawa; re-paired.
- bt_start_audio memory gate 64 KiB/32 KiB -> 32 KiB/16 KiB (bt_manager_ops.c). Free DRAM is ~62 KiB idle and 50-56 KiB connected, so A2DP could never start. A2DP now autostarts; kawa records the stream at -11 dBFS.
- cmd_proc stack 4096 -> 8192 (main.c). `HFP MODE HFP_FULL` overflowed it; measured peak use about 5.2 KiB.
- bt_app_task_start_up() was never called outside host tests, so every HFP request failed with "bt_app_queue is not initialized". bt_manager_init now starts it (new bt_app_task_is_running()), and rollback/deinit stop it after Bluedroid callbacks stop.
- No reply to AT+CIND? (also COPS/CLCC/CNUM/dial): Bluedroid waits for the app, so the SLC dropped after 5 s. bt_hfp_ag_events.c now answers: no calls, service available, no operator/number, dial rejected. SLC connects.
- hfp_i2s_tx (prio 5) holds the output mutex across the blocking I2S write and retakes it at once; cmd_proc (prio 1) starved forever in hfp_i2s_output_get_snapshot, so HFP STATUS/STATS hung while SCO audio ran (found via panic gdbstub backtraces). Added lock_waiters; the writer does vTaskDelay(1) when another task is waiting.
- CONFIG_BT_HFP_USE_EXTERNAL_CODEC=y (sdkconfig + defaults). esp_hf_ag_register_audio_data_callback only fires with it; before, RX callbacks stayed at 0.
- MEM now also reports LARGEST, MIN_FREE and CMD_STACK_MIN.

Working now: A2DP connect/autostart/stream to kawa; HFP SLC; SCO/CVSD link (HFP AUDIO START -> CONNECTED_CVSD); I2S0 writer at ~136 writes/s; RX callbacks ~125/s with 120-byte frames.

Still broken / open:
- SCO audio carries no data in either direction. The controller flags every RX packet "no data" (esp_hf_ag_pkt_stat_nums_get: rx_none == rx_total, payload all zero), so the firmware drops them as bad and I2S0 outputs silence. A temporary downlink tone (esp_hf_ag_audio_data_send, tx_total counted up) was recorded on kawa as digital silence. kawa itself writes 96-byte SCO packets at 16 kB/s and reads 48-byte packets at ~333/s. Not yet known whether the ESP32 or kawa's Intel USB adapter is at fault; next step is a reference test of kawa's SCO audio against another AG (arisu or a phone).
- HFP AUDIO START fails at once (AUDIO CONNECTING -> DISCONNECTED, ESP_FAIL, clean rollback) when kawa initiated the SLC; it works after HFP DISCONNECT + HFP CONNECT from the board.
- Firmware never sends downlink audio in HFP_FULL (policy reports HFP_DOWNLINK_NOT_IMPLEMENTED).
- MIN_FREE dropped to 220 bytes once, during an A2DP reconnect-retry storm while kawa held a stale ACL (L2CAP status 0x0b); heap recovered. Not investigated.
- `START` still answers OK|START|STARTED when bt_start_audio refuses.
- S3 side (I2S receive + tone measurement) not started; I2S0 pins GPIO32/33/27 not yet wired or probed.

Test notes: opening /dev/ttyUSB0 resets the board, so hold the port for a session. Runtime gdbstub breaks the UART0 command console; use panic gdbstub + task-WDT panic instead. kawa: disconnect Echo-2HK during tests; route audio with pw-cat/pw-record using node.autoconnect=false plus pw-link to bluez_output.A0_B7_65_2C_86_EE.* / bluez_input.*. numpy was added to the root .venv.

## 2026-12-25T00:25:13Z - Claude Fable 5.2 - Silent call audio narrowed to ESP32 <-> kawa link, not our firmware

- Reference test arisu (HFP AG, PulseAudio) <-> kawa (HFP HF, PipeWire): tones cross both ways on mSBC and on CVSD (700 Hz and 1000 Hz measured). kawa's adapter and audio routing are fine. arisu and kawa had to be re-paired first (stale keys).
- Espressif's stock hfp_ag example (IDF 6.1, HCI data path, internal codec, BR/EDR only), flashed on the same WROOM32 against kawa: eSCO link connects, kawa records digital silence. So the silence is not caused by our firmware code.
- The stock example also shows the "AUDIO connecting -> disconnected" failure when kawa opened the SLC; it works after the board reconnects the SLC itself.
- Not yet known: negotiated eSCO parameters (packet type, air mode) on the board<->kawa link. Next: log BTM_ReadEScoLinkParms in the example, try SCO-only/other packet types, and try the board against a real headset or phone.
- kawa always becomes ACL central (BlueZ); link is eSCO in both the working (arisu) and failing (board) cases.
- State left: our uncommitted firmware is reflashed on the board; kawa config restored (mSBC setting reverted), Echo unblocked and reconnected; helpers on kawa and arisu stopped. Reference example copy is in the session scratchpad only.

## 2026-12-25T00:47:06Z - Claude Fable 5.2 - Silent SCO root cause: ACL role. Board must be central; uplink audio now reaches I2S

- Root cause of the empty SCO link: the ESP32 was the ACL peripheral. BlueZ (kawa) takes the central role on every link. As peripheral the ESP32 controller flagged nearly all SCO packets "no data" (0% with 2-EV3 or HV3, under 10% with EV3) and kawa received nothing; as central 99% arrive and kawa records the board's audio. Shown first on Espressif's stock hfp_ag example (same failure, same cure), so it is not specific to our code. RSSI/link quality were fine; packet type and the Echo's second link were ruled out.
- Fix (uncommitted): bt_hfp_ag_events.c calls Bluedroid-internal BTM_GetRole/BTM_SwitchRole (no public ESP-IDF 6.1 API; AG is not in bta_dm_rm_cfg) to request the central role when the SLC connects.
- Verified on the WROOM32 against kawa, HFP_FULL, CVSD, 1 kHz tone from kawa: RX CALLBACKS=1611, ACCEPT_FRAMES=1602, BAD=9, PUSH=1602, DEGRADED=0. Host tests 1206/1206; device build OK.
- Not yet verified: the I2S0 pins themselves (needs the S3 or a probe), a kawa-initiated SLC, behaviour when a peer refuses the role switch.
- New observation: MIN_FREE heap fell to 5168 bytes during A2DP + HFP call on this run (free 41 KiB afterwards), plus one "btc_media_aa_prep_sbc_2_send no buffer" at the role switch. Memory headroom with both profiles active needs a look.
- Plain SCO (HV3) on the stock example crashed Bluedroid (LoadProhibited) once; not pursued.
- Test note: block Echo-2HK on kawa during tests (it reconnects by itself otherwise) and unblock after. kawa <-> arisu pairing was redone this session.

## 2026-12-25T00:54:13Z - Claude Fable 5.2 - S3 mic_in component + TONE/MIC console commands (built, not flashed)

- Firmware fixes committed as cb30d277 (not pushed).
- New esp_i2s_source component `mic_in` (uncommitted): I2S_NUM_1 slave RX for the WROOM32's HFP mic output (16 kHz, mono left slot, 16-bit Philips) feeding a pure `mic_meter` (RMS/dBFS, peak, clipping, zero-crossing frequency, Goertzel share at an expected tone). Wiring it expects: WROOM32 GPIO32 BCLK -> S3 GPIO9, GPIO33 WS -> S3 GPIO10, GPIO27 DOUT -> S3 GPIO11, plus common ground.
- Console (USB-Serial-JTAG): `TONE <hz> [amp] | OFF | STATUS` (the tone generator was web-only before) and `MIC START | STOP | STATUS | RESET | EXPECT <hz>`.
- Host: new test_mic_meter (10 cases); strict, ASan and UBSan runs pass 28/28; gate-assert pytest passes. `idf.py build` for the S3 is clean and leaves sdkconfig unchanged.
- verify_host.sh fails at `npm ci` in web/ because package-lock.json is out of sync with package.json (missing @emnapi/*); web/ is untouched by this work. It also needs the root .venv active for pytest.
- Not done: nothing flashed or run on an S3. No S3 is attached: /dev/ttyACM0 is a Samsung Android phone's modem port (a "STATUS" line was sent to it by mistake; it answered ERROR). GPIO9/10/11 are an untested pin choice (i2s_out notes GPIO5/6 never synced as clock inputs on this board).

## 2026-12-25T03:48:48Z - Claude Fable 5.2 - S3 flashed with mic_in build; a different WROOM32 is now attached

- S3 is on `/dev/ttyACM1` (`/dev/ttyACM0` is a Samsung phone, so always pass the port; do not use `s3_device_gate.sh`, which picks its own). Flashed commit 4f70940f's `esp_i2s_source` build with user approval. Boot completes (`DIAG|BOOT|COMPLETE|required_ok=1`); `TONE STATUS` and `MIC START` answer; `MIC` reports `STATE=WAITING_FOR_CLOCK` with no call running, as expected.
- The WROOM32 now on `/dev/ttyUSB0` is a different board from the one used earlier this month: base MAC `a0:b7:65:2b:e6:5c` (earlier board's BT address was `A0:B7:65:2C:86:EE`). It runs an old Unity device-test app (18 tests, 0 failures at boot), not the A2DP/HFP firmware, and has no pairing with kawa.
- Pending: user approval to flash this second WROOM32, then pair it with kawa and run the mic-path test (kawa 1 kHz tone -> HFP call -> WROOM32 I2S0 GPIO32/33/27 -> S3 GPIO9/10/11 -> `MIC STATUS`).

## 2026-12-25T03:56:57Z - Claude Fable 5.2 - Mic path verified end to end: kawa tone -> HFP -> WROOM32 I2S0 -> S3 mic_in

- Flashed `esp_bt_audio_source` (4f70940f build) to the second WROOM32 (BT `A0:B7:65:2B:E6:5E`) with user approval; paired and trusted it on kawa. Wiring WROOM32 GPIO32/33/27 -> S3 GPIO9/10/11 works.
- Result with a 1 kHz tone from kawa in a CVSD call: S3 `MIC STATUS` -> `STATE=RUNNING, RMS=5159, DBFS=-16.1, PEAK=8043, CLIPPED=0, HZ=918, EXPECT=1000, TONE_PCT=88`, 16000 samples/s, no timeouts/errors. With no tone the S3 reads digital silence. First hardware proof of the HFP mic I2S output.
- Uplink loss on this board was 7.4% (`BAD_FRAMES=979` of `CALLBACKS=13194`, `DEGRADED=1`, 1294 silence intervals) vs 0.6% on the first board; the gaps explain HZ=918 (zero-crossing count) and TONE_PCT=88. Not investigated.
- New crash: right after `HFP CONNECT` with A2DP streaming, the board ran out of heap (`BT_OSI: calloc failed ... heap info: free=28`, `assert failed: host_recv_pkt_cb hci_hal_h4.c:646`) and rebooted. This board has less free DRAM (23 KB with A2DP streaming, 16.7 KB in a call, MIN_FREE 3956) than the first (41 KB); its NVS holds an I2S input config (port 1, bclk 18, ws 19, din 22). Worked on retry after `STOP` (A2DP stream stopped) before `HFP MODE HFP_FULL`.
- Other findings: `HFP MODE` is not persisted across reboot; `HFP CONNECT` returns ESP_ERR_INVALID_STATE unless A2DP is connected to the same peer; `HFP AUDIO START` worked this time with a kawa-initiated SLC; opening `/dev/ttyACM1` resets the S3, so MIC commands must share one serial session (the first pairing attempt also needed the BlueZ "Authorize service" prompt answered, then `trust`).
- kawa restored (Echo unblocked and reconnected, discoverable off, helpers stopped). Board left paired with kawa, mode HFP_FULL until next reboot.

## 2026-12-25T03:59:42Z - Claude Fable 5.2 - Memory-shortage investigation started (no code changes yet)

- Static DRAM is 71 KB (.bss 47 KB, .data 24 KB); libbt.a alone holds 33 KB of it.
- Leads not yet tried: `CONFIG_BT_AVRCP_CT_COVER_ART_ENABLED=y` still pulls in `CONFIG_BT_GOEPC_ENABLED=y` (no cover-art use found in main/ or components/); `CONFIG_BT_ACL_CONNECTIONS=4`; `CONFIG_LWIP_ENABLE=y` with Wi-Fi unused; 8192-byte stacks for BtAppTask, cmd_proc and BTC; audio_processor work buffers and ring buffer sizes not yet measured.
- Stopped by the usage limit before measuring or changing anything.

## 2026-12-25T05:37:33Z - Claude Fable 5.2 - Fix heap exhaustion: request central role at A2DP connect, before streaming

- Root cause of the out-of-heap crash: the HFP-SLC role switch pauses the ACL for a few hundred ms; with A2DP streaming, Bluedroid queues ~10 media packets in 4112-byte buffers (`BTC_MEDIA_AA_BUF_SIZE`, queue limits are plain #defines in IDF). Reproduced on the second WROOM32: free DRAM 42 KB -> 4.4 KB within a second (`btc_media_aa_prep_sbc_2_send no buffer`), then back to 40 KB. Steady-state memory is fine: 52 KB idle, 47 KB streaming, 33-39 KB in a call. The earlier "23 KB streaming" reading was a boot that had already been through the burst.
- Fix: new `components/bt_manager/bt_link_role.c/.h` (`bt_link_request_central_role`, device-only; inline no-op on host). Called on A2DP CONNECTED (before autostart) and still at HFP SLC. `bt_hfp_ag_events.c` uses the helper.
- Result on hardware: same sequence (streaming, then `HFP CONNECT`, then `HFP AUDIO START`) now has MIN_FREE 28.8 KB, no "no buffer" errors, no second role switch. Call audio still reaches the S3 (`DBFS=-16.1, TONE_PCT=87`).
- Tried and reverted: `CONFIG_BT_AVRCP_CT_COVER_ART_ENABLED=n` (drops GOEPC). It shrinks `BTM_SEC_MAX_SERVICE_RECORDS` to 6 and outgoing `HFP CONNECT` fails with "BTM_SEC_REG: Out of Service Records"; it saved only 556 bytes. `sdkconfig.defaults` now sets cover art =y with a comment and drops the ineffective `CONFIG_BT_GOEPC_ENABLED=n` line; `sdkconfig` is unchanged.
- Still open: any other ACL stall during streaming (interference, a peer-initiated role switch) can cause the same burst, since the queue sizes cannot be configured; uplink loss on this board is still ~6% (333 bad of 5527); at one boot the A2DP open failed (`BTA_AV_OPEN_EVT::FAILED status: 3`) while kawa connected HFP on its own; one boot failed authentication (reason 5) and needed re-pairing.
- Checks: host sweep 1206/1206; device build clean; `idf.py reconfigure` leaves sdkconfig unchanged. Not committed.

## 2026-12-25T06:04:37Z - Claude Fable 5.2 - Fix HFP uplink loss: block ACL sniff mode while SCO audio is open

- Root cause of the ~7.8% call-audio loss on the second WROOM32: Bluedroid's power manager (AG "sco open" spec in bta_dm_cfg.c) puts the ACL into sniff mode 7 s after SCO opens (interval 156 slots = 97.5 ms). From then on the ESP32, as ACL central, misses exactly one eSCO packet per sniff interval, all counted as rx_none (`esp_hf_ag_pkt_stat_nums_get`: 5 of 751 missing before sniff, 159 of 2954 after). The first board's 0.6% figure came from a window short enough to be mostly before sniff started.
- Ruled out by measurement: the S3's Wi-Fi SoftAP (same loss with the S3 parked in its bootloader), specific channels (same loss on four 25-channel AFH ranges set with `esp_bt_gap_set_afh_channels`), the board's page/inquiry scan (same loss with scan mode off), and whether audio is playing.
- Fix: `bt_link_set_sniff_allowed()` in `bt_link_role.c` (Bluedroid-internal `bta_sys_clear_policy`/`bta_sys_set_policy` with BTA_ID_AG and HCI_ENABLE_SNIFF_MODE). `bt_hfp_ag_events.c` blocks sniff on HFP audio CONNECTED/CONNECTED_MSBC and allows it on DISCONNECTED. Sniff returns about 7 s after the call ends (verified in the log).
- Result: loss 0.2-0.7% over 20-30 s windows well past the 7 s mark; S3 `MIC STATUS` with a 1 kHz tone now `HZ=993-997, TONE_PCT=96, DBFS=-15.5` (was HZ=911, TONE_PCT=87). Free DRAM in a call 38.7 KB, MIN_FREE 26 KB.
- Also learned: kawa's adapter can get stuck (board connects fail with HCI 0x22/0x10, `bluetoothctl connect` gives br-connection-unknown); `bluetoothctl power off`/`on` clears it. `hcitool con|lq|afh` work without root on kawa. One S3 `MIC STATUS` showed `STATE=WAITING_FOR_CLOCK` with TIMEOUTS=13 while samples kept arriving at full rate; not investigated.
- Checks: host sweep 1206/1206; device build clean; reconfigure leaves sdkconfig unchanged; temporary DEBUG AFH experiment code removed. Not committed.

## 2026-12-25T07:02:16Z - Claude Fable 5.2 - HFP downlink (FD-18/FD-19) implemented and run on hardware

- New `audio_processor/hfp_downlink.c` (voice tap: playback PCM via `audio_processor_read()` -> mono -> boxcar to 8 kHz -> 4096-byte ring -> 120-byte frames, counted silence padding) and `bt_manager/bt_hfp_downlink.c` (`hfp_dl_tx` task, woken by each incoming SCO frame, pushes with `esp_hf_ag_audio_buff_alloc`/`esp_hf_ag_audio_data_send`; IDF 6.1 external-codec mode has no outgoing callback).
- Policy: `HFP_FULL` with CVSD SCO up is now `SATISFIED` and runs the downlink; while A2DP is still streaming it reports `WAITING|WAITING_A2DP_SUSPEND` (new reason) and does not run it. The firmware does not suspend A2DP itself; a peer that keeps A2DP started (kawa did once, after a BEEP had started A2DP before the call) leaves the downlink waiting.
- `audio_processor_read()` now admits one reader at a time; a second reader gets silence and is counted (`READ_CONTENDED`). `HFP STATS` has new `STATS_DL1..4` lines (device only).
- Beep fixes found while testing: the beep was mixed with the I2S capture depth (32-bit default) into the 16-bit playback ring (half-pitch tone in noise, A2DP included); now mixed as 16-bit. Its per-frame double `sin()` starved lower-priority tasks (a third of SCO frames skipped); now `sinf`. `BEEP` during a call no longer tries to start A2DP.
- Hardware (second WROOM32 + kawa as HFP HF, S3 on mic pins): board beep received at kawa 262-263 Hz, 100% tone share, 133 frames/s, no send/alloc failures; at the same time kawa's 1 kHz tone reached the S3 at 993 Hz, 92%, uplink loss 0.7%. Free DRAM in call about 21 KB (MIN_FREE 18.8 KB). With A2DP streaming and a call together MIN_FREE fell to 3.4 KB.
- The synth source is a 20 kHz low-level tone, not usable as a call test signal. The WROOM32 I2S input (GPIO18/19/22) is not wired to the S3, so the I2S source over the downlink is untested.
- Checks: host sweep 1224/1224 (15 new downlink cases, 3 new policy cases), sanitizer scripts pass, device build clean, `idf.py reconfigure` leaves sdkconfig unchanged. FD-18/19/20 checklist updated in the TODO doc with what is still open (underrun threshold, codec-transition/timing tests, earbuds).
- Not committed. Board runs this build. Kawa restored (Echo reconnected).

## 2026-12-25T07:40:31Z - Claude Fable 5.2 - Firmware suspends A2DP for HFP_FULL calls

- Decision (user): the firmware stops A2DP itself when a full-duplex call starts. Policy result has `request_a2dp_suspend` (true exactly when the reason is `WAITING_A2DP_SUSPEND`); `bt_hfp_manager_fd16.c` sends one `esp_a2d_media_ctrl(SUSPEND)` per streaming episode and, if it suspended, one `START` when the call no longer owns playback and A2DP is still connected.
- Hardware: with kawa holding the A2DP stream open (a `pw-record` linked to the A2DP input keeps WirePlumber from suspending), the board logged the suspend request, the downlink started 50 ms later, the beep arrived at 262 Hz 100%, and A2DP returned to STARTED after `HFP AUDIO STOP`. MIN_FREE 17.3 KB. Without a listener kawa suspends A2DP itself at SLC connect and does not resume it afterwards; the firmware leaves that alone.
- `HFP STATUS` shows a firmware-initiated suspend as `A2DP_AUDIO=REMOTE_SUSPENDED`.
- Checks: host sweep 1224/1224, device build clean, sdkconfig unchanged. Not committed. Kawa restored.

## 2026-12-25T07:55:14Z - Claude Fable 5.2 - HFP downlink underrun alert and timing tests

- Underrun alert in `hfp_downlink.c`: a frame underruns when it needed silence padding or the sender skipped its slot (`hfp_downlink_note_skipped_frames`, fed from the task notification count). 20 in a row raise the alert, 133 clean frames in a row clear it; a new session starts clear. `hfp_downlink_take_alert()` reports each change once.
- `bt_hfp_downlink.c`: the sender task turns the alert into duplex health `DEGRADED` (`ESP_ERR_TIMEOUT`, text "HFP downlink underrun") and back to `OK`; it never overrides another health state and only clears a `DEGRADED` that still carries its text. The alert is also cleared when the downlink stops. New `STATS_DL5` line in `HFP STATS`.
- Hardware (forced source failure through a temporary debug switch, since removed): `EVENT|HFP|HEALTH|DEGRADED|TIMEOUT` after 20 frames, `EVENT|HFP|HEALTH|OK|RECOVERED` about 1 s after audio returned, and again at call end with the alert still active.
- 15 new host cases (9 alert, 6 timing: first frame full at every input rate, real-time source consumption, ring latency under 45 ms, at most 2 pulls per tick, no catch-up burst after missed ticks, no drift over 10 minutes). Host sweep 1239/1239, HFP sanitizer scripts pass, device build clean, sdkconfig unchanged.
- Still open for FD-19: codec-transition tests (no second codec yet). The skipped-slot path is covered by host tests only; it was not provoked on hardware.
- Not committed. Board runs this build. Kawa restored.

## 2026-12-25T08:29:52Z - Claude Fable 5.2 - mSBC (wide band speech) for HFP, work in progress, uncommitted

- Added `bt_hfp_msbc.c/.h` (wrapper around Bluedroid's bundled SBC decoder/encoder via private include dirs set in `bt_manager/CMakeLists.txt`), `hfp_i2s_output_push_pcm16k()`, mSBC routing in `bt_hfp_audio.c` (received frames are 58 bytes: 57-byte frame plus padding, located with `bt_hfp_msbc_find_frame`), mSBC encode in `bt_hfp_downlink.c`, codec-based rate in `bt_hfp_manager_fd16.c`, removed the "mSBC unsupported" fault paths, `CONFIG_BT_HFP_WBS_ENABLE=y` in sdkconfig and sdkconfig.defaults.
- Hardware (second WROOM32, kawa as HF): call negotiates mSBC; downlink beep at kawa 260 Hz, 100% share; decoded uplink captured on the board is clean (70 dB SNR) and what the writer hands to I2S is a clean tone. Forced-CVSD run (kawa `bluez5.enable-msbc = false`, since removed) still works both ways. Free DRAM in an mSBC call ~17.4 KB, MIN_FREE ~13 KB. Decode in the callback takes ~0.67 ms, one 2.09 ms over-budget hit.
- OPEN: the S3 reads the mSBC uplink tone at 97% (400 Hz), 90% (800 Hz), 65% (1600 Hz) share. That matches adjacent samples being swapped pairwise somewhere between the I2S writer and the S3 meter (sin^2 of the per-sample phase step); CVSD hides it because each sample is sent twice (its own numbers match zero-order-hold imaging). `slot_cfg.msb_right = false` on the WROOM32 made no difference (reverted). Not yet known whether the swap is in the WROOM32 I2S TX or the S3 RX.
- Not done: host tests for the new code, host sweep, `idf.py reconfigure` check, TODO doc update, policy comment/tests that still say mSBC has no downlink. The board is running an experimental build (capture code + msb_right=false), not the working tree.

## 2026-12-25T10:34:02Z - Claude Fable 5.2 - mSBC finished: I2S pair-swap fixed, tests added (uncommitted)

- Cause of the open item above: in 16-bit MONO slot mode the WROOM32 I2S transmitter sends each adjacent pair of samples swapped. CVSD hid it (every sample sent twice). Fix in `hfp_i2s_output_platform.c`: STEREO slot mode, each mono sample in the left slot, right slot zero; wire format unchanged (16 kHz, two 16-bit slots). S3 tone share on mSBC went from 90% (800 Hz) / 65% (1600 Hz) to 99% / 99%.
- Final build on the board (second WROOM32, kawa as HF, mSBC): downlink beep 261 Hz, 100% share at kawa; no send/alloc/frame failures; uplink frame loss about 1.5%. Free DRAM in the call 15.5 KB, MIN_FREE 10.1 KB (CVSD: about 21 KB / 17 KB). Incoming callback: typical 0.6 ms, 4 runs over the 2 ms budget in about 8000, worst 14.5 ms.
- Tests: host sweep 1252/1252 (new: mSBC routing, frame location, bad/invalid frames, CVSD<->mSBC route change, 16 kHz push, wideband downlink timing, old-rate flush; the two "mSBC is rejected" tests now assert it is accepted). All 11 HFP sanitizer scripts pass (`run_bt_hfp_audio_test.sh` now also compiles `bt_hfp_msbc.c`). Device build clean, `idf.py reconfigure` leaves sdkconfig unchanged, app 0xf6970 bytes with 43% of the partition free.
- Still open (TODO doc FD-20/21): no way to prefer or force CVSD and no fallback reason event; no packet-loss concealment (a lost mSBC frame is 7.5 ms of silence); callback over-budget hits and the lower MIN_FREE on mSBC not investigated; flash growth vs the CVSD-only build not measured; not tested with earbuds.
- kawa restored (Echo connected, temporary CVSD-only WirePlumber file removed). All experiment code removed.

## 2026-12-25T12:41:24Z - Claude Fable 5.2 - mSBC packet-loss concealment added (uncommitted)

- New `esp_bt_audio_source/components/bt_manager/bt_hfp_plc.c` (+ `include/bt_hfp_plc.h`): waveform-substitution concealment per HFP 1.6 appendix B for decoded mSBC (16 kHz, 120-sample frames). Own implementation because Bluedroid's `sbc_plc.c` is compiled out (`PLC_INCLUDED FALSE`) when `CONFIG_BT_HFP_USE_EXTERNAL_CODEC=y`. Integer maths except one float comparison per candidate; no allocation; 1.1 KB static state.
- Differences from the spec version: the substitute fades out from the 2nd lost frame and stops after 8 in a row (60 ms), after which history is cleared so audio fades in from silence; the search is coarse (every 2nd position, every 2nd sample) then refined, and scores are compared by cross-multiplication (the ESP32 FPU has no divide). The file is compiled with `-O2` (set in `bt_manager/CMakeLists.txt`).
- `bt_hfp_audio.c`: every mSBC callback without a usable frame (bad flag, no data, wrong size, decoder reject) calls `conceal_msbc_gap()`: decode the zero frame (`bt_hfp_msbc_decode_zero_frame`), substitute, push to the I2S output. Good frames pass through `bt_hfp_plc_good_frame`. State resets at each mSBC activation. New counter `concealed_frames`, shown as `HFP STATS` line `STATS_RX5|CONCEALED_FRAMES=`. CVSD is unchanged (no concealment).
- Tests: new `test_bt_hfp_plc` (12 cases) and `tools/run_bt_hfp_plc_test.sh` (added as a step in `.github/workflows/ci-host-tests.yml`); 7 new receive-path cases in `test_bt_hfp_audio`. Host sweep 1271/1271; all 16 `run_hfp_*`/`run_bt_*` sanitizer scripts pass; device build clean; `idf.py reconfigure` leaves sdkconfig unchanged.
- Hardware (second WROOM32, kawa as HF, mSBC): 85 of 90 lost frames concealed in the final run (the rest fall before the first good frame or past the 8-frame limit). With temporary on-board diagnostics (removed) and an 800 Hz tone: good frames 100% of energy at the tone, concealed frames avg 99% / min 96%, first frame after a loss 70% raw from the decoder vs avg 99% / min 75% after concealment; concealed peak matches the tone peak. Timing: first version took ~2 ms per lost frame (callback up to 4.4 ms, over budget on almost every loss); after the speed-up concealment takes <=0.9 ms and a 75 s run had OVER_BUDGET=0, MAX 1.7 ms. Final run (with a beep playing): OVER_BUDGET=4, MAX 2.07 ms. DRAM in call 13.7 KB, MIN_FREE 9.7 KB. Downlink beep still 261 Hz, 100% share at kawa.
- RIG PROBLEM found, not caused by this change: the S3 mic meter now reports ~320-430 full-scale samples per 6.3 s window (`PEAK=32768`, TONE_PCT 75% at 800 Hz, was 99% on 2026-12-25 morning) whenever audio is non-silent, at any tone level, with concealment on or off, and with the committed `70d40af9` build too. Firmware-side peaks are in range, and digital silence reads clean. Exact full-scale values fit bit slips on the BCLK/WS/data jumpers between WROOM32 (GPIO32/33/27) and S3 (GPIO9/10/11). The S3 tone share cannot be used until the wiring is checked.
- Kawa restored (Echo connected). Board runs the final build. Nothing committed.

## 2026-12-25T19:06:23Z - Claude Fable 5.2 - S3 mic spikes were a floating ground; rig reads clean again

- The S3's GND jumper to the WROOM32 had come off; user reconnected it. This was the cause of the full-scale spikes (PEAK=32768, CLIPPED in the hundreds) reported with the mSBC concealment work.
- Re-measured on build `0b6e1255` (mSBC call, kawa as HF): 1 kHz tone reads HZ=1000, TONE_PCT=100, PEAK=16800, CLIPPED=0 in two windows; a quiet 800 Hz tone reads HZ=800, TONE_PCT=100, PEAK=315; silence reads 0.
- That is end-to-end with concealment active: 64 of 64 lost frames concealed across the measurement span (about 0.9% loss), with no visible effect on tone share.
- Kawa restored (Echo reconnected). No code changes.

## 2026-12-25T19:26:17Z - Claude Fable 5.2 - HFP codec preference (forced CVSD) and CVSD reason event (uncommitted)

- New `bt_hfp_codec_pref.c`: `HFP CODEC AUTO|CVSD` sets the codec for the next audio connection; default AUTO, not stored across reboots. `HFP CODEC` now also reports `PREF`, `PEER_MSBC` and `CVSD_REASON`.
- New event `EVENT|HFP|CODEC|CVSD|<reason>|<gen>` on every call that comes up on CVSD: `FORCED`, `PEER_NO_CODEC_NEGOTIATION`, `PEER_NO_MSBC`, `MSBC_SETUP_FAILED`.
- Mechanism: Bluedroid-internal `BTA_AgSetCodec(1, codec)` (no public API; AG handle is always 1 because `BTA_AG_NUM_SCB` is 1). The peer's mSBC support is read from the first `ESP_HF_WBS_RESPONSE_EVT` after its codec list; the stack echoes each of our own selections with the same event, so those are counted and skipped.
- Hardware (second WROOM32, kawa as HF): forced CVSD before connect gives `CONNECTED_CVSD` + `FORCED`; switching AUTO/CVSD on a live link takes effect at the next `HFP AUDIO START`; S3 reads 1 kHz at 100% tone share on mSBC and 93-94% on CVSD after each switch. Only `FORCED` seen on hardware.
- Host tests 1288/1288 (13 new module cases, 2 command, 2 event-contract); 17 sanitizer scripts pass incl. new `run_bt_hfp_codec_pref_test.sh` (added to ci-host-tests.yml). Device build clean, sdkconfig unchanged.
- Not done: strict mSBC-only mode; persistence of the preference.
- Kawa restored (Echo reconnected). Board runs this build.

## 2026-12-25T19:43:34Z - Claude Fable 5.2 - CVSD packet-loss concealment added (uncommitted)

- `bt_hfp_plc.c` now runs at 8 kHz too: `bt_hfp_plc_reset_narrowband()` halves every length (60-sample frame, 128-position search, 32-sample template, 8-sample cross-fade). The two rates are separate constant-length copies of the same always-inline code, so the 16 kHz path is unchanged (its tests pass untouched). No decoder tail at 8 kHz: the substitute starts directly.
- `bt_hfp_audio.c`: one shared state, reset for the session's codec at activation; `conceal_gap()` covers both codecs. CVSD is concealed only for 120-byte (60-sample) frames, which is what the ESP32 controller delivers (confirmed: ACCEPT_BYTES/ACCEPT_FRAMES = 120); any other length passes through and restarts concealment.
- Hardware (second WROOM32, kawa as HF, forced CVSD, 1 kHz tone): 103/103 lost frames concealed (about 1% loss); S3 tone share 95-96% and HZ 996-1000 against 93-94% and 973-982 before; callback max 1.0 ms, none over budget. mSBC re-checked after: 100% tone share.
- CVSD stays below 100% even with concealment; an earlier low-loss CVSD run also read 96%, so the rest looks like the codec itself, not checked further.
- Host tests 1296/1296 (4 new module cases, 4 new receive-path cases, 1 renamed); all 17 sanitizer scripts pass. Device build clean, sdkconfig unchanged. Board runs this build.
- Kawa restored (Echo reconnected).

## 2026-12-25T20:03:55Z - Claude Fable 5.2 - Strict mSBC-only codec preference added (uncommitted)

- `HFP CODEC MSBC`: third preference in `bt_hfp_codec_pref.c`. `HFP AUDIO START` replies `ERR|HFP|MSBC_UNAVAILABLE|<reason>` without opening audio when the connected peer does not offer mSBC, and also when the link comes up on CVSD anyway.
- Any CVSD audio connection under this preference (peer-opened or Bluedroid's own fallback) emits `EVENT|HFP|CODEC|REJECTED|<reason>|<gen>` and is closed with `esp_hf_ag_audio_disconnect` from the AG callback. `HFP CODEC` gains `REJECT_REASON`, kept until an mSBC call, a preference change or disconnect.
- Hardware (second WROOM32, kawa as HF): with mSBC offered, strict call comes up `CONNECTED_MSBC`. With kawa made CVSD-only (`bluez5.enable-msbc = false` in the test-peer wireplumber conf, since reverted) kawa sends no codec list: start refused with `PEER_NO_CODEC_NEGOTIATION`; under AUTO the call is CVSD with that reason (second reason now seen on hardware). Temporary build with the up-front check off: `CONNECTED_CVSD`, `REJECTED`, `DISCONNECTED` all at the same 10 ms timestamp, command reply `ERR|HFP|MSBC_UNAVAILABLE`.
- Side effect, existing behaviour: the audio control layer treats the closed link as a dropped call, so health goes `DEGRADED|OPERATION_FAILED` and stayed that way through the next good call. Not changed.
- Not seen on hardware: `PEER_NO_MSBC` and `MSBC_SETUP_FAILED`. Preference still not stored across reboots.
- Host tests 1302/1302; 17 sanitizer scripts pass. Device build clean, sdkconfig unchanged. Board runs the final build; kawa's conf and Echo connection restored.

## 2026-12-25T20:14:45Z - Claude Fable 5.2 - HFP codec preference stored in NVS (uncommitted)

- `nvs_storage_get/set_hfp_codec_pref` (i32 key `hfp_codec`). `bt_hfp_codec_pref.c` takes load/save hooks (`bt_hfp_codec_pref_set_storage`, `_load`, `_save_result`) so it stays free of NVS in host tests; `bt_manager_init_profiles()` attaches NVS and loads before HFP init.
- `HFP CODEC <pref>` now replies `PREF=...,STORED=YES|NO`. A failed write is not an error: the preference applies for this boot. An unchanged value is not written again. Nothing stored or an out-of-range value leaves AUTO (boot log warns `Stored HFP codec preference not used` on first boot with nothing stored).
- Hardware: set CVSD, reset, `PREF=CVSD` and the call came up `CVSD|FORCED`; same for MSBC and AUTO. Board left on AUTO (stored).
- Test rig note: restarting `serd.py` does NOT reset the WROOM32 (session GEN carries over). Pulse RTS with pyserial for a real reset; GEN goes back to 1.
- Host tests pass (8 new module cases, 1 command, 2 NVS); 17 sanitizer scripts pass. Device build clean, sdkconfig unchanged. Kawa restored.

## 2026-12-25T20:27:29Z - Claude Fable 5.2 - Quiet boot warning for a never-stored HFP codec preference (uncommitted)

- Cause: `nvs_storage_get_hfp_codec_pref` passed up `ESP_ERR_NVS_NOT_FOUND`, but `bt_hfp_codec_pref_load()` only treats `ESP_ERR_NOT_FOUND` as "nothing stored", so a fresh board logged `Stored HFP codec preference not used`.
- Fix: the getter maps the storage layer's not-found code (missing key or missing namespace) to `ESP_ERR_NOT_FOUND`, as its header already promised. Real read errors and out-of-range values still warn.
- One new host case in `test_nvs_storage_errors`. Device build clean, sdkconfig unchanged; flashed, boot shows no warning with a stored value. The never-stored case is host-tested only (the test board now has a stored value; clearing it means erasing NVS and its pairings).

## 2026-12-25T20:40:18Z - Claude Fable 5.2 - Rejected CVSD call no longer degrades health (uncommitted)

- Cause: closing a CVSD call under `HFP CODEC MSBC` reached the audio control layer as a disconnect after a confirmed start, which it reports as "Remote HFP audio disconnected outside explicit stop" (`DEGRADED`). Health is only reset at the next session begin, so it stuck.
- Fix: `bt_hfp_audio_control_expect_local_disconnect()`; the AG callback calls it just before `esp_hf_ag_audio_disconnect`. The next DISCONNECTED event is cleaned up as before but skips the health report. The note covers one disconnect and lapses at the next connected event. A call the peer drops still degrades health.
- Hardware (temporary build with the start pre-check off, kawa CVSD-only, both since reverted): two rejected calls then an AUTO call, `HEALTH=OK` throughout, no HEALTH events. Final build re-flashed; mSBC call OK.
- Host tests 1318/1318 (4 new audio-control cases); 17 sanitizer scripts pass. Device build clean, sdkconfig unchanged.
- Not changed: a genuinely dropped call still leaves `DEGRADED` until the next session begins.

## 2026-12-25T20:47:57Z - Claude Fable 5.2 - Dropped-call DEGRADED flag clears on the next successful call (uncommitted)

- `bt_hfp_audio_control_events.c`: when a started call is confirmed connected and its route is applied, a health state that is `DEGRADED` with the text "Remote HFP audio disconnected outside explicit stop" is set back to OK (`EVENT|HFP|HEALTH|OK|RECOVERED`). Any other DEGRADED reason is left alone, as is anything FAULTED or worse. A start that fails clears nothing.
- Hardware (second WROOM32, kawa as HF): mSBC call up, `pactl set-card-profile bluez_card.A0_B7_65_2B_E6_5E off` on kawa closes only the audio link (SLC stays) and gives `HEALTH|DEGRADED|OPERATION_FAILED`; profile back to `audio-gateway`, `HFP AUDIO START` gives `CONNECTED_MSBC` then `HEALTH|OK|RECOVERED`. That pactl switch is a handy way to simulate a peer-dropped call.
- Host tests 1321/1321 (3 new audio-control cases); 17 sanitizer scripts pass. Device build clean, sdkconfig unchanged. Board runs this build; kawa restored.

## 2026-12-25T21:12:30Z - Claude Fable 5.2 - Over-budget HFP audio callbacks traced to the audio engine task; pinned to core 1 (uncommitted)

- Temporary per-stage timing in `production_incoming_callback` (removed again). mSBC call, kawa as HF, 40 s windows:
  - no beep: 2 of 5533 callbacks over 2 ms (2.1/2.3 ms), both concealed frames (zero-frame decode ~0.7 ms + PLC ~1.3 ms).
  - `BEEP` every 5 s: 224 of 5534 callbacks took 10-20 ms, every ~90-150 ms, all of it in the decode stage with normal PLC/push times, i.e. the BTU task was preempted, not slow.
- Cause: `audio_engine` runs at `configMAX_PRIORITIES - 2` (23), above the Bluedroid host tasks (BTU is `configMAX_PRIORITIES - 5`), and was unpinned, so it ran on core 0 with the BT stack. During a beep it fills the ring in bursts of up to 8 chunks of per-sample float/double maths (~14 ms). The old comment "High priority, below BT" was wrong.
- Fix: `xTaskCreatePinnedToCore(..., AUDIO_ENGINE_TASK_CORE)` with `AUDIO_ENGINE_TASK_CORE 1` (`audio_processor.c`, `audio_processor_internal.h`). Two files.
- After: beeps every 5 s for 40 s: 0 of 5535 over budget, worst stage sum under 2 ms. 80 s without beeps, 183 lost frames (179 concealed): `OVER_BUDGET=0`, max 1878 us. Final build, 4 beeps in a call: `OVER_BUDGET=0`, max 1759 us, S3 reads 1000 Hz at 100% tone share.
- Music (A2DP, `SYNTH ON`, 20 s) unchanged: 0 ring underruns and ~3.88 MB produced on both the old and new build; a 10 s `BEEP` adds 5-16 underruns on the old build and 7-9 on the new one. The large `UNDERRUNS` count in `AUDIO_STATUS` after boot comes from the default I2S source having no input, on both builds.
- Not done: the beep loop still uses double maths per sample (`beep_manager.c`); it no longer hurts the call but is still slow. kawa's `bluez_input.A0_B7_65_2B_E6_5E.2` capture gave silence, so the music check is counters only.
- Host tests 1321 total cases, 1321 passed. Device build clean, sdkconfig unchanged. Board runs this build; kawa restored.

## 2026-12-25T21:26:25Z - Claude Fable 5.2 - Beep generator maths moved to single precision, 5x faster (uncommitted)

- `beep_manager.c` `beep_overlay_fill`: the per-frame `sinf` plus software-double envelope/amplitude maths is replaced by a float unit vector rotated one phase step per frame (4 multiplies), restarted from the stored double phase on every call so rounding cannot build up; the fade envelope is float and only evaluated inside the two fades; the stored phase is advanced once per call with `fmod`. The 32-bit path clamps before the int cast (amplitude << 16 can exceed INT32_MAX; it wrapped before).
- Measured on the WROOM32 with temporary timing (removed): 5.16 us -> 1.02 us per stereo frame at 44.1 kHz (mean per 256-frame call 1321 -> 261 us, worst call 6.4 -> 0.8-1.1 ms).
- Sound: A2DP capture on kawa (`pw-record --target bluez_input.A0_B7_65_2B_E6_5E.2`) reads 261.5 Hz at 100.0% tone share. In an mSBC call (`...5E.0`) 260.2 Hz at 99.9%, `OVER_BUDGET=0`, max 1657 us. The in-call reading is ~1.4 Hz under the A2DP one; not compared against the old generator in a call.
- Ring underruns per 10 s beep over A2DP: 6-9 (old generator 2-9), so the generator speed is not what causes those.
- 4 new host tests in `test_beep_manager_edge_cases.c`: waveform against a double reference across uneven calls (16-bit within 1 LSB, 32-bit within 3228 of 2^29), high frequency at full scale, 32-bit clamp. Host tests 1325/1325; 17 sanitizer scripts pass. Device build clean, sdkconfig unchanged. Board runs this build; kawa restored.

## 2026-12-25T21:57:54Z - Claude Fable 5.2 - Beep-start underruns over A2DP traced to the ring drain; beep now held and restarted around it (uncommitted)

- Cause (temporary probe, removed): every A2DP ring underrun during a `BEEP` fell 1-7 ms after the deliberate ring drain at beep start (`s_drop_ring_audio`, consumed by the first `audio_processor_read` 5-22 ms after the request): 9-10 reads of 512 bytes found the ring empty because the engine only refills on its 10 ms tick. Captures on kawa (`pw-record --target bluez_input.A0_B7_65_2B_E6_5E.2`) showed what that sounded like: the drain also discarded the first ~20 ms the engine had already generated, so the 10 ms fade-in was lost and the beep started at full level (3 of 3), with a 4-8 ms dropout about 20 ms in (2 of 3).
- Fix: `beep_overlay_hold()` before the drain (fills mix nothing; a fill in flight returns silence via an epoch check), `beep_overlay_restart()` after it (beep begins again at frame 0), then `xTaskNotifyGive` to the engine so the ring refills at once. Files: `beep_manager.c/.h`, `audio_processor_read.c`. A first version without the hold still let one stale 6 ms chunk through in 1 of 3 captures.
- After: 10 of 10 captured beeps start with the fade-in, no blip, no dropout, length 9.99-10.00 s; 5 beeps over `SYNTH ON` music add 0 underruns (was 5-16 each).
- In a call the drain path is not used. An in-call beep capture shows ~21 quiet 2 ms blocks mid-beep; the capture from the previous commit shows 20, so that is older and separate (not investigated).
- Rig note: after an HFP call kawa leaves A2DP `REMOTE_SUSPENDED` and its `bluez_input...2` node is gone, so a music beep after a call could not be tested without resetting the board.
- 5 new host cases (hold, restart, new request clears a hold, restart without a beep, drain holds then restarts). Host tests 1329/1329; 17 sanitizer scripts pass. Device build clean, sdkconfig unchanged. Board runs this build; kawa restored.

## 2026-12-25T22:25:05Z - Claude Fable 5.2 - In-call beep dropouts are on the kawa receive side, not in the firmware (no code change)

- Symptom: a 10 s `BEEP` in an mSBC call, captured on kawa (`pw-record --target bluez_input.A0_B7_65_2B_E6_5E.0`), has 0-2 gaps of 41-42 ms (sometimes 84 ms) at random points, in about half the captures.
- Board side is clean (temporary probes in `bt_hfp_downlink.c` / `bt_hfp_audio.c`, removed): across 14 beeps every outgoing mSBC frame carried the tone (no quiet frame), no gap over 12 ms between sends, and `STATS_DL` shows `SILENT=0, PARTIAL=0, UNDERRUN_FRAMES=0, SKIPPED_FRAMES=0, SEND_FAIL=0`.
- 42 ms is kawa's PipeWire block: `clock.force-quantum` is 2048 at 48 kHz (42.7 ms). With it set to 512 for a test the gaps became 31/32/42/74 ms, multiples of 10.7 ms. Restored to 2048.
- kawa's own log (`wpctl set-log-level 4`, `spa.bluez5.source.sco`: "missing mSBC/LC3 packet") shows single downlink frames lost at about the same rate as the uplink (~0.7%), and each gap follows a cluster of 3-6 such losses within about a second. Sparse single losses give no gap. So the gap is kawa's receive buffer running dry after clustered packet loss; log level restored to 2.
- Uplink for comparison (board receives): 0.75% bad frames, nearly all singles, concealed by the board; runs of 2+ are rare (one 10-frame run seen once).
- kawa WiFi is on 5 GHz, so not its own 2.4 GHz traffic.
- Correction to the previous entry: in-call beeps do go through `audio_processor_read` (the downlink pumps it), so the drain/hold/restart path is used in a call too; the in-call capture shows the fade-in.
- Not done: reading the negotiated eSCO parameters (packet type, retransmission window) to see whether the ~0.7% frame loss itself can be reduced; a real headset was not tested.
- Board reflashed with the committed build (14abcc7b); kawa restored.

## 2026-12-25T22:38:57Z - Claude Fable 5.2 - Negotiated eSCO settings read from the stack: one retransmission per frame, not changeable by asking for more latency (no code change)

- Read with a temporary probe calling Bluedroid's internal `BTM_ReadEScoLinkParms()` (removed). WROOM32 as AG, kawa (Intel AX200) as HF:
  - mSBC call: link type eSCO, `tx_interval` 12 slots (7.5 ms), `retrans_window` 2 slots (1.25 ms), 60 bytes each way, air mode 3 (transparent).
  - Forced CVSD call: the same except air mode 2 (CVSD).
- What the AG asks for (`bta_ag_sco.c`, `bta_ag_esco_params`): mSBC T2 = 2-EV3 only, max latency 13 ms, retransmission effort "quality" (falls back to T1 = EV3, 8 ms, then CVSD); CVSD S4 = 2-EV3, 12 ms, "quality".
- A 2-slot window is room for one retransmission of a 2-EV3 frame. My arithmetic (7.5 ms interval + window + one 1.25 ms packet) says 13 ms would allow a 4-slot window (two retransmissions); that is my reading, not checked against the HFP spec text.
- Experiment: `BTM_ChangeEScoLinkParms()` mid-call with max latency 16 ms, then 20 ms. Both accepted as commands (status BTM_CMD_STARTED); the link stayed at interval 12 / window 2. So asking for more latency does not widen the window with this pair of controllers; which side decides is not known.
- Loss in 60 s windows stayed where it was: uplink 0.76% / 0.9% / ~1%, kawa's "missing mSBC" log 55 / 77 / 39 per minute (~0.5-1%).
- Next step if wanted: same read against a peer with a different Bluetooth chip (arisu) to see whether the window is the ESP32's choice.
- Board reflashed with the committed build (14abcc7b tree), preference AUTO; kawa restored.

## 2026-12-25T22:59:55Z - Claude Fable 5.2 - eSCO settings repeated with arisu (Realtek) as the headset: same 2-slot window (no code change)

- arisu (Ubuntu 22.04, PulseAudio 15.99, Realtek adapter E8:FB:1C:25:E4:C2) offers no Hands-Free role (only Handsfree AG and Headset), so a throwaway Python HF endpoint was run on it: registers UUID 111e with BlueZ `ProfileManager1`, does BRSF/BAC/CIND/CMER, answers `+BCS`, accepts the SCO socket (`BT_DEFER_SETUP`, `BT_VOICE` 0x0003 for mSBC). No root. Removed from arisu afterwards; a copy is in the session scratchpad only.
- Readings (temporary `BTM_ReadEScoLinkParms` probe, removed): mSBC call and forced-CVSD call to arisu both gave eSCO, interval 12 slots, retransmission window 2 slots, 60 bytes each way (air mode 3 / 2). Identical to kawa (Intel AX200).
- So the 2-slot window does not come from kawa's Intel adapter. Both peers are Linux hosts, so it is either the ESP32 controller's choice or what the Linux kernel's accept path offers; not separated.
- Rig lessons: (1) the board needs the A2DP session with a peer before `HFP CONNECT` works, and `CONNECT <other MAC>` while a session with another peer exists fails with "A2DP connection policy update failed: ESP_ERR_INVALID_STATE" until a reset; connecting from the peer's side after a reset worked. (2) The board auto-reconnects to its last device at boot and that blocks other connections; `LAST_MAC clear` + reset fixes it. (3) `bluetoothctl block <board>` on kawa left kawa unable to connect to the board in either direction even after unblock (accept timeout 0x10 / br-connection-unknown) until kawa's adapter was power-cycled (`bluetoothctl power off/on`). Block the Echo, not the board.
- Board reflashed with the committed build, preference AUTO, reconnected to kawa; Echo reconnected.

## 2026-12-25T23:16:39Z - Claude Fable 5.2 - Fix: a second headset was rejected until reboot (duplex session never ended); one controller crash seen

- Cause of "A2DP connection policy update failed: ESP_ERR_INVALID_STATE" / `HFP CONNECT` INVALID_STATE after moving the board to another headset: a duplex session belongs to one peer and nothing ever cleared `peer_valid`, so the first headset owned the session until reboot. Every A2DP/HFP event from another peer was a wrong peer (`bt_manager_hfp_handle_a2dp_profile_event` -> `valid_peer`, `bt_duplex_session_begin`, `ensure_command_duplex_session`, `sync_or_create_duplex_session`).
- Fix: `bt_duplex_session_release_idle(generation, peer)` (bt_duplex_state_core.c) drops the claim only when A2DP profile is DISCONNECTED, HFP profile DISCONNECTED/UNINITIALIZED, HFP audio disconnected and I2S stopped; counters, health and generation counter are kept. `bt_manager_hfp_release_idle_session_for(connecting_peer)` (bt_hfp_manager_fd16.c) calls it when a different peer's A2DP CONNECTING/CONNECTED event arrives (`apply_connection_policy` in bt_events_a2dp.c). A session with anything still up keeps its claim and the new peer is rejected as before.
- Host tests: 1336/1336 (7 new: 3 state, 1 policy facade, 3 A2DP event level). 17 sanitizer scripts pass. Device build clean, sdkconfig unchanged.
- Hardware (second WROOM32, no reset in between): mSBC call with kawa -> kawa's Bluetooth off -> arisu connects: PEER=arisu, A2DP CONNECTED, log "Ended the idle session of the previous peer", `HFP CONNECT` accepted, SLC up, call audio connected (CVSD). Then arisu's Bluetooth off -> kawa: new session (gen 3), mSBC call connected, 1953 of 1961 frames good.
- Still logged during a switch, benign: "A2DP stale-operation telemetry failed ... PROFILE_WRONG_PEER" and one "A2DP connection identity policy update failed" for the board's own aborted reconnect attempt to the old peer.
- Limit: if the board's auto-reconnect to the old peer is mid-attempt (A2DP CONNECTING) when the new peer connects, the session is not idle and the new peer is still rejected. Not seen in two switches.
- CRASH, seen once, not reproduced, not investigated: 0.25 s after a CVSD call connected to arisu's stock PulseAudio endpoint (mini_hf.py not running), "Guru Meditation ... Interrupt wdt timeout on CPU0", preceded by the controller text "vhci.c 174". Backtrace is inside the closed controller: `vhci_recv` <- `r_vhci_isr` <- `r_eif_isr`, interrupting `esp_vhci_host_send_packet` <- `hci_host_send_packet` <- `transmit_data` (hci_hal_h4.c:231) on the HCI host task. The board rebooted and reconnected by itself. No such crash in any kawa call this session.
- Rig: to take a headset away without the board's auto-reconnect winning it back, power its adapter off (`bluetoothctl power off`); a plain disconnect is undone within seconds. Do not `block` the board (see previous entry). arisu and kawa adapters are back on, Echo connected, mini_hf.py removed from arisu. Board runs this uncommitted build.

## 2026-12-26T01:48:57Z - Claude Fable 5.2 - Controller crash with arisu: Bluedroid CVSD send loop on a plain SCO link; firmware now refuses to send there

- Reproduced 3 of 3: board (HFP_FULL) calls arisu's stock PulseAudio endpoint -> "vhci.c 174" + "Interrupt wdt timeout on CPU0" about 0.1-0.3 s after the downlink starts. A mic-only call (`HFP MODE A2DP_MIC`) to the same endpoint does not crash, so the trigger is our first outgoing audio frame.
- arisu has no HF role; the board's `HFP CONNECT` lands on PulseAudio's HSP headset role (Bluedroid "conn_srvc id:5") and the audio link is plain SCO, not eSCO: `BTM_ReadEScoLinkParms` gives link_type=0, tx_len=0, rx_len=0, air_mode=2. Incoming frames are 60 bytes (30 samples per 3.75 ms, HV3).
- Root cause is in ESP-IDF v6.1 Bluedroid, bta_ag_sco.c: `out_pkt_len = tx_pkt_len * 2` is 0 on such a link (so `preferred_frame_size` in ESP_HF_AUDIO_STATE_EVT is 0), and `bta_ag_sco_data_send_cvsd()` then runs `while (1)` cutting the buffer into 0-byte chunks: `p_buf->len` never shrinks, it writes empty SCO packets to the controller forever. Any frame length triggers it (120 and 60 bytes both crashed). Not reported upstream.
- Our part: bt_hfp_downlink.c used a 120-byte default when the stack gave size 0. Fix: no default. With size 0 (or invalid) the CVSD sender sends nothing, counts the tick in FRAME_FAIL, logs once per call "no downlink for this call ... mic audio only" and sets health DEGRADED / ESP_ERR_NOT_SUPPORTED / "HFP downlink unavailable: no SCO transmit frame size". The call stays up one-way.
- Hardware after the fix: 5 calls to arisu's stock endpoint, 0 crashes, mic frames arrive (e.g. 4262 of 4286 good), SENT_FRAMES=0, `EVENT|HFP|HEALTH|DEGRADED|NOT_SUPPORTED`. One of the five was dropped by arisu after 5 s (not investigated). Back on kawa without a reset: mSBC call, 1844 frames sent, HEALTH=OK.
- bt_hfp_downlink.c is device-only (not in the host test build), so no host test covers the guard. Device build clean, sdkconfig unchanged.
- Open: plain SCO links get no downlink at all. Giving them one needs either a fix in Bluedroid or bypassing its CVSD packetiser; not attempted. A real headset that only does plain SCO would hit this.
- Rig restored: board on kawa with this uncommitted build, arisu and kawa adapters on, Echo connected, probes removed.

## 2026-12-26T02:23:04Z - Claude Fable 5.2 - Plain SCO downlink via a raw send past Bluedroid's packetiser (runs stably; audio content NOT verified)

- New device-only `bt_hfp_sco_raw.c/.h`: `bt_hfp_sco_raw_send(handle, buffer)` rewrites the audio buffer's leading BT_HDR (as `BTA_AgAudioDataSend` does) and posts it to the BTU task with `osi_thread_post(btu_get_current_thread(), ...)`; there it finds the SCO slot whose `BTM_ReadScoHandle()` equals the sync handle and calls `BTM_WriteScoData()`. These are private Bluedroid symbols declared by hand, so the file is compiled in only for ESP-IDF 6.1 (`bt_hfp_sco_raw_available()` false otherwise -> previous no-downlink behaviour).
- `bt_hfp_downlink.c`: when the stack gives no CVSD frame size, the frame size is the length of the last incoming frame (new third argument of `bt_hfp_downlink_note_incoming`; 60 bytes = 30 samples per 3.75 ms on HV3) and the frame goes out through the raw send. The "no downlink" DEGRADED report now needs 64 sender wakes without any size. BTU-side refusals are added to SEND_FAIL.
- Hardware, arisu's stock PulseAudio HSP endpoint: log "plain SCO link (gen 2): sending 60-byte frames directly"; BTM accepted 62001 of 62001 frames (temporary probe), frame rate about 263/s, SEND_FAIL=0, FRAME_FAIL=0, heap flat over 2 min (DRAM 13972 -> 13860), no crash, HEALTH=OK.
- NOT verified: that the audio is heard. A beep reached the raw send with PCM peak 3744, but arisu recorded digital silence (rms about 9). The reverse direction is silent too: a 1 kHz tone played by arisu into the call came out of the board at -56 dBFS with 0% tone on the S3. So arisu's adapter/driver passes no SCO audio either way (mini_hf.py also read 0 packets from its SCO socket earlier), and this rig cannot tell whether the controller puts our frames on air. Needs a headset or adapter that does plain SCO with working audio.
- kawa unaffected: mSBC call, 260.3 Hz beep at 100% tone share, SEND_FAIL=0.
- Also seen: after moving the board kawa -> arisu without a reset, `HFP AUDIO START` to arisu failed 4 of 4 ("BTA_AG_SCO_LISTEN_ST: Ignoring event 5", ESP_FAIL); after a board reset it connected first time. Not investigated.
- Host tests: 1336/1336 (the new code is device-only, so none of them cover it); device build clean, sdkconfig unchanged. Rig restored (board on kawa with this uncommitted build, adapters on, Echo connected, arisu test folder removed, probes removed).

## 2026-12-26T02:38:29Z - Claude Fable 5.2 - Call start failure after switching to arisu: not reproduced (no code change); arisu audio disturbed by the rig

- The failure (`HFP AUDIO START` to arisu -> audio DISCONNECTED within 50 ms, "BTA_AG_SCO_LISTEN_ST: Ignoring event 5", ESP_FAIL, 4 of 4, cleared by a board reset) did not come back in three attempts: a clean kawa -> arisu switch after a kawa call; the same with an early attempt at arisu while the board was still retrying kawa; and from a board reset. All three calls connected (CVSD, plain SCO, raw send).
- What the one occurrence shows: event 5 is BTA_AG_SCO_CLOSE_E, i.e. our own rollback arriving while the stack was back in its listen state, so the stack gave up the SCO setup locally at once (too fast for a remote reject). The log of that run was overwritten before it was read in full, so the cause is open. Unverified guesses: a SCO slot or AG control block left over from an `HFP CONNECT` sent to arisu while the session still belonged to kawa, or from arisu's own connect attempts made while the board was busy.
- If it recurs: save the serial log first, and note the order of `HFP CONNECT` and the A2DP connection.
- Rig side effect: the user asked whether audio on arisu had been killed. During this work arisu's adapter was powered off/on repeatedly (`bluetoothctl power off`), `pkill paplay` was run there (stops every paplay of the user, not only the test one), a test tone was played into the board's bluez sink and the board's card profile was changed. Do not power arisu's adapter down or use pkill there; to move the board away from arisu use the board (`LAST_MAC clear` + reset) and kawa only, and stop test players by pid.
- Rig restored: board on kawa (committed build b24188c3), both adapters on, Echo connected.

## 2026-12-26T02:45:26Z - Claude Fable 5.2 - Quieted the two error lines logged during a headset switch

- Both came from events of the board's own abandoned reconnect attempt to the previous headset, which the A2DP binding correctly rejects as a wrong peer:
  - "A2DP stale-operation telemetry failed ... PROFILE_WRONG_PEER error=ESP_ERR_INVALID_STATE" (`record_rejected_bound_event`, bt_events_a2dp_binding.c): ESP_ERR_INVALID_STATE from `bt_duplex_record_stale_operation_event` means the event is not the session's; the duplex state has already counted it as wrong-peer/stale. Now ESP_LOGD. Other errors (lock failures) stay ESP_LOGE. Return value unchanged.
  - "A2DP connection identity policy update failed: ESP_ERR_INVALID_STATE" (`bt_events_handle_a2dp_connection`, bt_events_a2dp.c): now ESP_LOGI "A2DP connection event ignored (not the bound link): peer=... state=... handle=...". Other identity errors still go through `report_policy_result`. Counters untouched.
- Host tests 103/103 ctest targets pass; device build clean, sdkconfig unchanged. Hardware: kawa -> arisu switch logged no `BT_EVT_A2DP` error line; the new info line appeared once for kawa's event.
- arisu was touched with one `bluetoothctl connect` only; a board reset did not move it back (arisu's BlueZ reconnects after a link loss); the board's own `DISCONNECT`, then `LAST_MAC clear` and `CONNECT <kawa>` did, with no reset and nothing run on arisu.

## 2026-12-26T03:52:29Z - Claude Fable 5.2 - Headset switch during auto-reconnect (uncommitted)

- Cause 1: `bt_connection_manager.c` reset `s_reconnect_attempts` on every DISCONNECTED, including the one ending its own failed attempt, so the log read "Attempting reconnection (1/5)" for ever and the board paged the old headset without end. Now only the loss of a connection that was up starts a fresh round; the round ends after 5 ("Max reconnection attempts reached", seen on hardware).
- Cause 2: the 2 s wait between attempts was a sleep in the Bluetooth callback task. On device it is now an esp_timer (`BT_RECONNECT_DEFERRED`); host builds keep the inline path. Pause raised to 4 s and retry page timeout set to 2.56 s (restored to 5.12 s when the round ends or something connects), so another headset's page finds a listening gap.
- New `bt_connection_manager_note_acl_connected/_disconnected` fed from GAP ACL events (`bt_events_gap.c`): a different device linking up mid-round abandons the round, cancels the attempt in flight and, once that attempt has ended, the board connects to the newcomer itself. A device that links up while the headset still counts as connected is connected first when the loss is reported; if that fails the normal round follows. Bluedroid reports no CONNECTING state for an outgoing open, hence the `s_outgoing_attempt` flag.
- `test_bt_connection_manager_reconnect_resets_between_disconnects` had asserted the old counter reset; rewritten, plus 5 new cases (17 in the file). Host ctest 103/103, sanitizer scripts pass, device build clean, sdkconfig unchanged.
- Hardware (kawa powered off, one `bluetoothctl connect` on arisu at 8-14 s): arisu got the session and A2DP in 4 of 6 runs; before the fix 0. The 2 misses were both the "linked before the loss was reported" case: the board's connect over arisu's existing link got no answer until arisu dropped that link ~20 s later (HCI reason 0x22), after which the board went back to retrying kawa. In an earlier run of that case arisu then reconnected by itself after 27 s. Looks like BlueZ leaving a dead link after its own refused connect; not confirmed.
- Rig restored: board on kawa running this uncommitted build, Echo connected, arisu adapter on and not connected to the board. Arisu was touched only with `bluetoothctl connect/disconnect` for the board.

## 2026-12-26T05:24:45Z - Claude Fable 5.2 - Missed headset takeovers: three causes found (uncommitted)

- Cause A (the 30 s stall, HCI reason 0x22): Bluedroid's `l2c_link_hci_conn_req` accepts an incoming ACL as peripheral only when no other link block is in use; with a headset connected or a page in flight it accepts with a switch to central. After that switch the newcomer's link is dead (arisu showed "PERIPHERAL AUTH ENCRYPT" in `hcitool con`, then dropped it exactly 30 s after link-up). New `bt_acl_accept_role.c` wraps `btsnd_hcic_accept_conn` (linker `--wrap` in `bt_manager/CMakeLists.txt`) and always accepts as peripheral, on ESP-IDF 6.1 only. Without the switch the same knock is refused cleanly in ~2 s.
- Cause B: a second device that links up and leaves makes Bluedroid send a sniff request for the streaming headset link ~7 s later; it comes back "command disallowed" after 8 s and the healthy headset is dropped (reason 0x22/0x24). `bt_link_set_sniff_allowed` now takes a reason (`BT_LINK_ACTIVE_FOR_HFP_AUDIO` / `_A2DP_AUDIO`) and sniff is blocked while A2DP audio is STARTED as well as during HFP audio.
- Cause C (arisu only, not firmware): any connection the board opens to arisu fails with `BTA_AV_OPEN_EVT` status 3. Trace: arisu (BlueZ 5.64 + PulseAudio 15.99) answers AVDTP Discover with one SEP of type source and no sink. kawa (BlueZ 5.82 + PipeWire) accepts board-opened connections. So the board can never page arisu successfully; arisu must connect itself.
- Takeover logic reworked in `bt_connection_manager.c`: a turned-away device stays a candidate while its ACL is up and for 30 s after; the board pages it when the headset is lost, tries twice (1.5 s apart; the first try can collide with the peer clearing the refused connection), then resumes the headset round where it stopped. `note_acl_disconnected` now records when the candidate's link went.
- Hardware, final build: arisu connecting 8-14 s into the kawa round got the session 4/4 (earlier builds of this change 7/7 and 1/2, the miss being a page that never reached the board); arisu knocking twice while kawa was streaming: kawa kept, 0 sniff commands (before: kawa dropped); roles swapped (arisu headset, kawa turned away, arisu leaves): board connected to kawa 0.2 s after the loss, session moved, once. The path "kawa headset, arisu turned away, kawa lost" still ends on kawa's retry round because of cause C unless arisu retries itself.
- Host ctest 103/103 (17 cases in test_bt_connection_manager; `test_platform_shim` failed once under -j and passed 3/3 alone, untouched timing test), sanitizer scripts pass, device build clean, sdkconfig unchanged. Temporary trace builds (sdkconfig log levels, `esp_log_level_set` in bt_manager.c) were reverted from saved copies.
- Rig lesson: after many refused connects kawa's BlueZ answered `br-connection-unknown` without paging; a kawa adapter power cycle cleared it.
- Rig restored: board on kawa with this uncommitted build, Echo connected, arisu adapter on and not connected to the board (only `bluetoothctl connect/disconnect`, `hcitool con`, `journalctl`, `pactl` reads were run there).

## 2026-12-26T06:05:56Z - Claude Fable 5.2 - "Page that never reached the board": there was none

- Correction to the previous entry: the one miss I put down to a lost page was misread (I inferred it from "abandoned=0" after the serial log had been truncated). A sweep of 8 one-shot arisu connects at 7-10.5 s after `bluetoothctl power off` on kawa, with each trial's log saved, gave 3 misses, and in all 3 arisu's ACL did reach the board (`hcif conn complete ... st 0x0`).
- What happens in a miss: kawa's adapter sometimes goes without a detach (board sees reason 0x8, supervision timeout, 18-19 s after the power-off; other trials show a clean 0x13/0x15 at once). Until then the board still counts kawa as connected and turns arisu away ("av scb not available", arisu reports br-connection-unknown). When the loss is reported the board connects to arisu itself, both tries fail with status 3 (arisu offers no sink endpoint to a connection the board opens, see previous entry), and it falls back to the kawa round. Arisu's one-shot connect is long over.
- The 5 hits were either a clean kawa disconnect (arisu then lands in the round and abandons it) or arisu arriving after the loss.
- No code change. Possible lever, not done: the 20 s link supervision timeout is Bluedroid's default (`HCI_DEFAULT_INACT_TOUT`, `BTM_SetLinkSuperTout` exists, only the ACL central can set it); a shorter one would shrink the window in which a vanished headset still counts as connected, at the price of dropping a headset that is briefly out of range sooner.
- Rig restored: board on kawa (build b251691a), Echo connected, arisu not connected to the board.

## 2026-12-26T06:42:15Z - GPT-6 - PR #5 duplex audio review

- Reviewed PR #5 against its merge base. Bluetooth host tests passed 103/103 and strict S3 host tests passed 28/28. No flashing or hardware tests.
- ESP-IDF 6.1 test/test_bluetooth build failed on the missing private SBC header. In a temporary copy, selecting the codec and downlink stand-ins, excluding raw SCO and mocking both new ACL callbacks resolved compile and link failures.
- Temporary host checks reproduced lost A2DP resume after delayed suspend, a takeover retry after target clear, an uncancelled fifth page, early retry termination on synchronous failure, and 20 empty-ring frames counted as full. Also flagged stale sniff state after link loss and the S3 mic read timeout units. No source changes applied.

## 2026-12-26T06:48:42Z - GPT-6 - PR #5 review fix specification and checklist

- Added docs/PR5_DUPLEX_REVIEW_FIXES_SPEC.md and docs/PR5_DUPLEX_REVIEW_FIXES_TODO.md covering all seven findings across the Bluetooth source and S3 receiver. The checklist separates software and physical headset verification.
- Verified R1–R7 correspondence, local links and anchors, whitespace and Bash syntax in the three command blocks. Documentation only. No firmware changes, test runs or hardware access.

## 2026-12-26T07:00:38Z - Claude Fable 5.2 - PR #5 review fixes: R1 (Bluetooth Unity image builds again)

- Working through `docs/PR5_DUPLEX_REVIEW_FIXES_TODO.md` (Codex review of PR #5 at b251691a, spec in `docs/PR5_DUPLEX_REVIEW_FIXES_SPEC.md`).
- R1: `test/test_bluetooth` is a chip build with the mock stack (`CONFIG_APP_NO_BLOBS=y`), so `#ifdef ESP_PLATFORM` wrongly selected real-Bluedroid code. New `components/bt_manager/include/bt_real_stack.h` (`BT_MANAGER_REAL_STACK`) now gates the mSBC codec, downlink sender, raw SCO send, link-role calls and the accept-role wrapper. Mocks for the two ACL notification functions added to `bt_manager_api_mock.c`.
- `ci-device-build.yml` builds the Unity image (compile only) and checks four real-stack symbols in the production map.
- Verified locally: Unity image builds, production build clean with sdkconfig unchanged, host ctest 103/103. Building the Unity image rewrites its tracked `test/test_bluetooth/sdkconfig` (stale); restored each time.

## 2026-12-26T07:14:10Z - Claude Fable 5.2 - PR #5 review fixes: R2 (A2DP restarts after a short call)

- Bug: `bt_hfp_manager_fd16.c` dropped the pending A2DP restart when SCO closed while A2DP still reported streaming; the suspend that landed afterwards left playback paused for good.
- Fix: the handoff is now explicit state (idle / suspend sent / suspended by us / start sent), kept until settled or until the A2DP binding or session ends, and stepped on every policy evaluation. `ESP_A2D_MEDIA_CTRL_ACK_EVT` is handled in `bt_events_a2dp.c` and routed to `bt_manager_hfp_handle_a2dp_media_ack()`; failed/busy answers release the request. At most 3 requests per obligation; failures counted in the policy snapshot (`a2dp_handoff_failures_lifetime`, not printed by any command yet).
- A stream paused by the user or peer before the call is never started by us. The HFP reader does not run while a start is pending.
- Tests: 14 handoff cases + 1 routing case; the short-call case fails on the old logic. Host 103/103, sanitizer scripts pass, production + Unity images build, sdkconfig unchanged. Not yet tried on hardware (needs a real headset).

## 2026-12-26T07:32:52Z - Claude Fable 5.2 - PR #5 review fixes: R3 + R6 (reconnect logic rewritten around one owner)

- `bt_connection_manager.c`: the reconnect/takeover logic is now one state machine used by device and host builds (the host-only inline path with `platform_delay_ms` is gone). Phases: idle, waiting, held, submitting, open. State is owned by one mutex, never held across a stack call.
- Each wait/open is an operation with fixed id, round, kind, target. Timer callback only posts to the bt_app work task (new `bt_app_work_post_token()`, nonblocking); the work checks id, round, phase, due time and target before calling `esp_a2d_source_connect`. Opens are therefore now made from the work task, not the esp_timer task.
- Explicit DISCONNECT (`bt_connection_manager_clear_reconnect_target`) and new `bt_connection_manager_stop()` invalidate all pending work; an open in flight is closed. `bt_connection_manager_start()` is called from `bt_manager_init` (nothing called `bt_connection_manager_init` in production, so the lock is created there).
- Attempts are counted at submission (R6), not at scheduling; a pending 5th page can be cancelled by another device's ACL; synchronous open failures schedule the next attempt on the timer.
- Seams: `include/bt_reconnect_ops.h`; fake in `test/host_test/mocks/fake_reconnect_sched.c`. New suites `test_bt_reconnect_deferred` (22) and `test_bt_reconnect_routing` (3). Learned: the production A2DP handler forwards only CONNECTED/DISCONNECTED to the manager, and a DISCONNECTED with no binding is dropped; Bluedroid emits CONNECTING first for outgoing opens, which is what lets the failed open's DISCONNECTED through.
- Unity image needed mocks for the new start/stop functions. Host 105/105, sanitizer scripts pass, both images build, sdkconfig unchanged. Not yet run on hardware.
- Process note: a build-error grep of " error " missed "fatal error:" lines for a while; use "error:".

## 2026-12-26T07:38:55Z - Claude Fable 5.2 - PR #5 review fixes: R4 (HFP downlink sees playback starvation)

- Cause: `audio_processor_read()` zero-pads and reports the full size, so the HFP pump queued padding as audio; an empty playback ring showed as full frames with no underrun.
- Fix: new `audio_processor_read_available()` (same read, plus the count of bytes the ring really supplied, whole stereo frames only). The HFP sender uses it; the pump queues only real audio and stops when the source is dry. A2DP read contract unchanged.
- Moved, behaviour unchanged, to make them host-testable: alert-to-health mapping -> `bt_hfp_downlink_alert.c`; STATS_DL5 text -> `hfp_downlink_format_underrun_stats()`.
- New `test_hfp_downlink_starvation` (17 cases, real read path + rings + converter + duplex state). Old behaviour reproduced: 10/17 fail with the pump on the padded read. Host 106/106, ASan/UBSan clean on the new test, both images build, sdkconfig unchanged. Not yet run on hardware.
- Side effect to watch on hardware: with playback starved, the peer now gets explicit silent frames flagged as underruns (same audio as before, different counters), and HFP health goes DEGRADED after 150 ms of it.

## 2026-12-26T07:44:59Z - Claude Fable 5.2 - PR #5 review fixes: R5 (sniff policy reasons scoped to one ACL)

- Sniff-block reasons were cached by MAC in device-only `bt_link_role.c`; a streaming link lost without SUSPEND left the cache set, so the same headset's next STARTED skipped the policy call on its new ACL.
- New `bt_link_sniff.c` (all builds) owns the reasons; `bt_link_role.c` keeps only `bt_link_policy_set_sniff()` (the Bluedroid call). `bt_link_note_acl_changed()` is called from `bt_events_gap.c` on ACL up/down. A2DP DISCONNECTED and HFP SLC DISCONNECTED give their reason back.
- Also fixed on the way: an "allowed" for a different address used to replace the tracked peer, leaving the streaming link's policy blocked for good.
- `bt_events_gap.c` ACL routing is now host-compiled (host GAP mock gained the two ACL events; weak ACL mocks in `mock_audio_and_btstate.c`). `test_bt_link_sniff` (14) and one more routing case. `test/host_test/a2dp_binding_lifecycle/CMakeLists.txt` has its own source list and needed the new file.
- Host 107/107, sanitizer scripts pass, both images build, sdkconfig unchanged. Not yet run on hardware. New on-device behaviour to confirm: a sniff-enable policy call when A2DP closes while the ACL stays up.

## 2026-12-26T07:48:50Z - Claude Fable 5.2 - PR #5 review fixes: R7 (S3 mic read timeout in ms)

- `esp_i2s_source/components/mic_in/mic_in.c` passed `pdMS_TO_TICKS(200)` to `i2s_channel_read()`, which takes milliseconds: 20 ms at the 100 Hz tick. Now passes 200.
- New `test_mic_in.c`, built at 100 Hz and 1 kHz ticks, reader as a real pthread against a ms-taking driver mock (mock time 10x fast). Old argument: 100 Hz build fails ("Expected 200 Was 20"), 1 kHz passes.
- Host stub `mocks/stubs/driver/i2s_std.h` gained the mono RX bits mic_in needs and `i2s_channel_read`.
- Strict S3 suite 30/30 (also ASan, UBSan), S3 image builds. Not flashed. On hardware expect idle `read_timeouts` to grow about 5/s instead of 50/s.

## 2026-12-26T07:54:22Z - Claude Fable 5.2 - PR #5 review fixes: software verification at 263541e6

- All seven review items (R1-R7) are fixed and committed locally: 791e8da1 (R1), 12a4061f (R2), e5482add (R3+R6), 0ed19d69 (R4), a8531c8b (R5), 263541e6 (R7). Nothing pushed yet.
- Checklist software block run on a fresh local clone at 263541e6: BT host 107/107, strict S3 30/30, 17/17 sanitizer scripts, Unity + production BT + S3 images build, production sdkconfig unchanged.
- Still open in `docs/PR5_DUPLEX_REVIEW_FIXES_TODO.md`: CI confirmation (needs a push) and all five hardware checks (need flashing; R2 needs a physical headset).
- The Unity image build rewrites tracked `test/test_bluetooth/sdkconfig` (stale, from an older IDF); always `git checkout` it after building in-tree.

## 2026-12-26T08:18:32Z - Claude Fable 5.2 - PR #5 review fixes pushed; hardware checks on b78dd751

- Pushed 791e8da1..b78dd751. CI: device build green (new Unity image step ran), S3 job green, BT host tests green on the push run; the pull_request run of the host job is red at the strict flake8 gate for 4 Python tool files changed on this branch vs master (37 findings, red since the PR was opened at b251691a); BBGW job red in setup (Python 3.9 not on the runner).
- Flashed both boards with b78dd751 (user approved). Hardware results are in `docs/PR5_DUPLEX_REVIEW_FIXES_TODO.md` ("Hardware results, 2026-12-26"): R3/R6, R4 (CVSD and mSBC), R5 and R7 pass with kawa + arisu as peers; R2 not run (needs a real headset; kawa never resumes A2DP after a call).
- Findings, not fixed: (1) since R4 a call with no playback source is DEGRADED after 150 ms, because the idle audio engine writes nothing to the ring; (2) HFP profile state sticks at CONNECTING when the ACL drops during HFP CONNECT, blocking HFP CONNECT until reboot; (3) heap margin: malloc of 4112 failed with 6 KB free when a streaming link dropped, and auto-start after takeover was refused at 32,604 free vs the 32,768 threshold.
- Rig lessons: with the Echo connected to kawa, kawa refuses the board's A2DP start ("A2DP start was not accepted (status 1)", now visible thanks to R2's ack handling) and the idle link drops on a sniff request; `bluetoothctl block` the Echo for tests and unblock after. `rfkill block bluetooth` on kawa works without sudo but still sends a clean detach (reason 0x15), so an unannounced link loss cannot be made from kawa. `LAST_MAC` cannot be set, only read or cleared. Opening /dev/ttyACM1 resets the S3: keep one session open (`r7mon.py` pattern). `pw-record` to `bluez_input...0` records silence if --rate/--channels are forced.
- Rig left: board on kawa streaming (b78dd751, codec pref AUTO, HFP mode DISABLED), S3 on b78dd751 with MIC stopped, Echo unblocked, arisu not connected.

## 2026-12-26T08:42:53Z - Claude Fable 5.2 - Idle engine supplies silence; flake8 gate cleared

- Root cause of "call with no source is DEGRADED" (and of constant A2DP underruns with no I2S source): `i2s_source_fill` returned 0 when the frame phase was never detected (no energy on DIN), and `audio_engine_hold_for_live_i2s` treats 0 bytes from a running I2S as "wait", so the engine never wrote (ENGINE_WRITES=0). The engine's own silence fallback is unreachable while I2S is running.
- Fix: new `i2s_frame_extract_or_silence()` returns zero samples for the frames the clock delivered; `i2s_manager.c` uses it. 5 new host tests (28 in that file). Hardware (kawa as peer): engine writes 176.5 kB/s, UNDERRUNS=0; mSBC call with no source: 5,221 full frames, no underrun, HEALTH=OK; in-call beep 261.4 Hz, alert stays clear.
- flake8: fixed the 33 findings in `esp_bt_audio_source/tools/run_unity.py` and `flash_and_verify_spiffs.py` (line wraps, E231, E702, E741 rename l -> line). Verified by comparing ast dumps before/after (identical apart from the rename and the docstring wrap); `--help` runs; neither script was run against a device. `tools/rat/host.py` differs from master only because master changed it, so it is not in the PR gate.
- Checks: host ctest 107/107, production build clean, sdkconfig unchanged, Unity image builds.
- Rig lesson: `$!` inside a `( ... & )` subshell is not the logger's pid; a stale `serd.py` kept /dev/ttyUSB0 and the flash failed. `$SP/btflash` now finds it with pgrep on the script path. The Echo must be blocked on kawa for call tests (unblocked again after).
- Board left on this build (working tree at commit below), HFP mode DISABLED, codec pref AUTO.

## 2026-12-26T08:55:25Z - Claude Fable 5.2 - PR #5 CI green except BBGW

- The lint gate also covered `tools/rat/host.py` (46 findings; missed at first because a log grep did not match its path). Fixed in c96a8d56, same-syntax-tree check as the other two.
- At c96a8d56 the pull_request runs pass: BT host tests (lint gate, Python tests, full ctest, sanitizers), device build with the Unity image step, S3 job. "BBGW I2S Source CI" still fails in setup (Python 3.9 not on the runner image); untouched.
- TODO: CI item ticked. Only R2 (physical headset) remains open.

## 2026-12-26T09:07:36Z - Claude Fable 5.2 - HFP profile no longer stuck after an SLC timeout

- Cause (from serial_hw1 capture): HFP CONNECT, SLC watchdog fired at 10 s (state TIMED_OUT), ACL dropped 0.75 s later. `bt_hfp_connection_handle_event` treated every event after TIMED_OUT as stale and `begin_operation` refuses while TIMED_OUT, so the profile stayed CONNECTING and HFP CONNECT / HFP AUDIO START answered ESP_ERR_INVALID_STATE until reboot.
- Fix in `bt_hfp_connection.c`: only a generation mismatch is stale. After a timeout the stack's report for the same peer and session is applied; DISCONNECTED or SLC_CONNECTED closes the operation (REJECTED/CONFIRMED). A progress report (CONNECTING) leaves it TIMED_OUT and still refusing.
- Tests: 4 new cases in test_bt_hfp_connection.c (14 total; 3 fail on old code). ctest 107/107, run_bt_hfp_connection_test.sh passes, device + Unity builds clean, sdkconfig unchanged.
- Hardware: flashed; 4 HFP disconnect/connect cycles with kawa fine. The >10 s SLC connect could not be reproduced (7 tries, Echo connected to kawa), so the timed-out path is not hardware-verified, and it is unproven that Bluedroid emits an HFP event in that case. No ACL-down hook was added for that.
- Kawa opens the SLC itself about 3 s after A2DP connects when it has one stored.

## 2026-12-26T09:31:56Z - Claude Fable 5.2 - Heap exhaustion traced to the A2DP source packet queue; feed held back on low heap

- The "malloc failed size=4112" caller resolves to `btc_media_aa_prep_sbc_2_send` (btc_a2dp_source.c:1383): one `BTC_MEDIA_AA_BUF_SIZE` (4096+16) buffer per media packet, queue limit `MAX_OUTPUT_A2DP_SRC_FRAME_QUEUE_SZ` = 27 (111 KB). Both are plain #defines in ESP-IDF 6.1, not overridable. Free DRAM while streaming is ~27 KB, so any send stall exhausts the heap.
- Measured (MEM polled every 0.35 s): ordinary connect to kawa went 35 KB -> 5.4 KB free, min-since-boot 1,040 bytes, malloc failed just after HFP SLC came up; again 8.9 KB and a failure as kawa's link dropped. Not specific to takeover.
- Mitigation in `bt_events_a2dp_data.c`: the data callback still reads (and so discards) the audio but returns 0 while `heap_caps_get_free_size(MALLOC_CAP_DEFAULT)` < 12 KiB; Bluedroid then frees the empty packet buffer and queues nothing. Logs once per hold start/end. 4 new host tests (8 in the file); ctest 107/107; binding-lifecycle and duplex-policy sanitizer scripts pass; device + Unity builds clean; sdkconfig unchanged.
- After, 3 runs: min-since-boot 9,356 / 16,660 / 19,240, no malloc failure; hold engaged once. Dip depth varies run to run; only one instrumented "before" run exists.
- Not changed: `bt_start_audio` low-memory gate (32 KiB free required; idle-connected free is ~38 KB) and START reporting success while the stream stays stopped after a refused auto-start.
- Other numbers: static DRAM 83.5 KB (.bss 59.6, .data 23.9; libbt 33.4 KB, audio_processor 13.7 KB, bt_manager 10 KB); MEM's INTERNAL minus DRAM (~30 KB) is IRAM-only heap that byte-addressed allocations cannot use.
- Tools: `$SP/mempoll.py` (poll MEM / report lows between events), `$SP/heaprun`. Resolving an address from an older flashed build: build that commit in a `git worktree` and run addr2line on its ELF (text addresses matched).

## 2026-12-26T10:12:10Z - Claude Fable 5.2 - A2DP start gate lowered from 32 KiB to 24 KiB

- `bt_start_audio` (bt_manager_ops.c) now requires > 24 KiB free DRAM (was 32 KiB); the 16 KiB largest-block and 8 KiB internal checks are unchanged. User decision. Comment updated with current figures: ~41 KiB free after boot, ~38 KiB connected, ~27 KiB streaming.
- Device-only code, no host test. Device + Unity builds clean, sdkconfig unchanged. On hardware: auto-start after connect works; no "low memory" refusal in two boots.
- Not shown: the original failure (start refused after a takeover at 32,604 free). In the one takeover run on this build arisu did not accept the board's connection, so no start was attempted there.
- This boot's MIN_FREE was 7,972 with the feed hold engaged twice: the 12 KiB reserve is checked after the packet's own buffer is taken and other stack allocations still land on top, so the floor is lower than 12 KiB.

## 2026-12-26T10:40:50Z - Claude Fable 5.2 - Stuck A2DP CONNECTING: unanswered central-role request

- Cause: the board asks for the ACL central role at A2DP connect and at the HFP SLC. kawa, while also central to the Echo, never answers the request. The link carries nothing while the request is open, so A2DP stays in CONNECTING (kawa connecting in) or the start is refused (board connecting out), and the controller drops the link 30.6-30.7 s after it came up (rsn 0x22/0x24). Reconnects repeated this.
- Fix: new `bt_link_central.c`. A peer that leaves the request open for 20 s or more when the link is lost is not asked again until reboot (4 peers remembered); quick refusals and accepted requests change nothing. `bt_link_role.c` now passes a completion callback to `BTM_SwitchRole`; `bt_events_gap.c` reports ACL loss. `bt_events_a2dp.c` logs the A2DP connecting/disconnecting states.
- Host: new `test_bt_link_central` (11 cases), ctest 108/108, binding-lifecycle sanitizer script passes. Device and Unity builds clean, sdkconfig unchanged.
- Hardware (kawa with Echo connected): first link lost once at 30.6 s and the peer marked; reconnect 6 s later streamed and held over 90 s. Board DISCONNECT then kawa connecting in: A2DP CONNECTED and streaming within 8 s, still up after 48 s (was stuck in CONNECTING).
- Limits: the first link to such a peer is still lost once per boot. Links to that peer stay ACL peripheral, where call audio was poor in earlier measurements; a call in that state was not tested. Not tested with arisu or with the Echo disconnected.
- Seen, not looked into: after a board DISCONNECT the status showed A2DP_PROFILE=DISCONNECTED with A2DP_AUDIO=STARTED.
- Pending: R2 hardware check (headset not charged).

## 2026-12-26T11:21:17Z - Claude Fable 5.2 - CI at eeb2e36b, TODO note for the central-role fix

- PR runs at eeb2e36b: BT host tests, device build and S3 job pass. "BBGW I2S Source CI" still fails in setup, as before.
- `docs/PR5_DUPLEX_REVIEW_FIXES_TODO.md`: added finding 4 (A2DP stuck in CONNECTING) with fix, hardware result and limits.

## 2026-12-26T11:42:29Z - Claude Fable 5.2 - A2DP_AUDIO stayed STARTED after DISCONNECT

- Cause: a board `DISCONNECT` sends a suspend and closes the profile at once; the stack then reports the profile DISCONNECTED with no audio stop event. The duplex session record outlives the A2DP profile, so `a2dp_audio_state` stayed STARTED (reproduced every time, with HFP connected or not). That value also feeds the call policy's "A2DP is streaming" input.
- Fix: `bt_duplex_set_a2dp_profile_state` sets A2DP audio to STOPPED when the profile reaches DISCONNECTED (`bt_duplex_state_transitions.c`). Two new cases in `test_bt_duplex_state` (23 total); one failed before the fix.
- ctest 108/108; duplex state, duplex policy and binding-lifecycle sanitizer scripts pass; device and Unity builds clean, sdkconfig unchanged.
- Hardware: after DISCONNECT the status reads A2DP_PROFILE=DISCONNECTED, A2DP_AUDIO=STOPPED; CONNECT afterwards streamed again. HFP was not connected in that run (kawa did not open it); the case with HFP connected is covered by the host test only on the new build.
- Rig: board on this build, streaming to kawa; Echo connected to kawa.

## 2026-12-26T12:22:39Z - Claude Fable 5.2 - Call test with kawa as ACL central (board peripheral)

- Setup: build eb44acf2, kawa marked as not answering the role request, so the board stayed ACL peripheral (confirmed on kawa: `hcitool con` shows kawa CENTRAL on the ACL). Echo connected to kawa. mSBC calls, about 12 minutes in total.
- Uplink (kawa to board), 20 s windows from HFP STATS: 26 windows, 0.2% to 4.3% of packets bad; most between 0.5% and 1.4%, four windows at 4.0-4.3% (about one packet every 174 ms). Lifetime over the calls: 1,352 of 105,513 (1.3%), 1,341 concealed. HEALTH stayed OK, no over-budget callbacks, no link loss. Blocking the Echo during a call made no clear difference (0.8-1.4% without it, 0.6-2.4% with it).
- Downlink (board to kawa): all frames sent full, no underrun alert. A 7 s recording of the beep on kawa: 260.3 Hz, two gaps (40 ms and 30 ms), 1.0% of 10 ms frames quiet.
- The earlier "under 10% arrived as peripheral" result did not recur. The cause of the 4% periods was not found.
- Found, not role related: one call takes MEM LARGEST from 21,504 to 12,800 bytes and it stays there after the call and after a disconnect (free DRAM recovers to about 27 KB). `bt_start_audio` needs a 16 KiB largest block, so music does not restart after a call: auto-start returns ESP_ERR_NO_MEM, and A2DP stayed REMOTE_SUSPENDED/STOPPED until a RESET. A manual `START` once answered "skipping start due to low memory" and once `OK|START|STARTED` with nothing started (the known open item). What keeps the block split was not looked into.
- Rig: board reset, mode DISABLED, streaming to kawa; Echo connected to kawa.

## 2026-12-26T12:39:18Z - Claude Fable 5.2 - Music restarts after a call

- Cause 1: `bt_start_audio` required a 16 KiB largest free block; one call leaves it at 12.8-13.8 KiB until reboot. Now requires 2 x 4112 bytes (two media packet buffers). DRAM 24 KiB and internal 8 KiB limits unchanged.
- Cause 2: a refused or failed start left `bt_ctx.audio_playing` set, so the next START reported started and did nothing. Cleared now (`start_not_made` in `bt_manager_ops.c`, device-only code, checked on hardware).
- Cause 3: kawa suspends A2DP itself when call audio starts connecting, sometimes before the board's suspend; the handoff then owed no restart. `handoff_step_locked` (`bt_hfp_manager_fd16.c`) now treats a peer stop during HFP_FULL call setup (HFP audio CONNECTING) as the call's suspend, and holds the restart while SCO is connecting. A peer stop during an established call with no suspend outstanding stays a pause (existing test kept). Four new cases in `test_bt_duplex_policy` (32 total), two failed before.
- ctest 108/108; duplex policy and duplex state sanitizer scripts pass; device and Unity builds clean, sdkconfig unchanged.
- Hardware (kawa, Echo connected): four HFP_FULL calls in a row, music resumed by itself after each; both suspend orders seen. Manual START after a call worked with LARGEST=13,312. Lowest free heap since boot 5,136 during a call start over a running stream; no allocation failure.
- What keeps the largest block split after the first call was not identified.
- Rig: board on this build, mode DISABLED, streaming to kawa; Echo connected.

## 2026-12-26T12:52:57Z - Claude Fable 5.2 - What splits the heap after the first call

- Method: temporary heap-map output in the MEM command (`heap_caps_walk`, removed again, not committed); maps taken with the stream stopped before, during and after one call.
- Result: two allocations made at the first call are never freed. A 4,096-byte block that is the stack of the HFP downlink sender task `hfp_dl_tx` (address matched with `pxTaskGetStackStart`: 0x3fffbe3c), and an 84-byte block that fits the downlink mutex from `hfp_downlink_init` (not address-checked). `ensure_task()` in `bt_hfp_downlink.c` creates the task on first use and nothing deletes it. Its TCB (about 350 bytes) stays too.
- Effect: the stack lands in the middle of the big free block (25.7 KiB before a call with the stream stopped), leaving 12.3 to 14.8 KiB as the largest piece. Free DRAM with the stream stopped is 36.6 KiB before the first call and 31.8 KiB after it.
- Not changed. Options: create the task and mutex at boot, before the heap is carved up (same permanent cost, no split), or delete the task when the call ends (gives the 4.4 KiB back to music).
- Seen once at boot and not looked into (log kept only in the session scratch area): 3.6 s after connecting to kawa, right after an accepted role switch, the stack reported a failed connection (status 0x04, handle 0xfff) for the address it was already linked to and closed A2DP and HFP. kawa kept its side of the link, so all five reconnect pages failed until kawa was told to disconnect.
- Rig: board back on f97ceecb, mode DISABLED, streaming to kawa; Echo connected.

## 2026-12-26T13:00:01Z - Claude Fable 5.2 - HFP downlink task created at boot

- `bt_hfp_downlink_prepare()` (new, `bt_hfp_downlink.c`) creates the sender task and its lock; `bt_manager_init` calls it right after the duplex state init, before the controller and Bluedroid are initialised. Failure is logged and not fatal: the first call still tries. Stub returns ESP_OK in builds without the real stack.
- ctest 108/108, device and Unity builds clean, sdkconfig unchanged. No host test: device-only code.
- Hardware, three HFP_FULL calls with kawa: largest free block while streaming 16,384 bytes before the first call and after each call (was 12.3-14.8 KiB after a call). Stream stopped after the calls: DRAM 33,080, LARGEST 16,384 (before this change 31,840 / 14,336). Downlink sent full frames in every call, no underrun alert, task min free stack 2,692. Music resumed after each call.
- MIN_FREE read 3,748 on the first boot before any call: the known dip when the role switch lands on a running stream (feed held at 8,152 0.8 s after the request). Two further boots: 14,576 and 11,904.
- Rig: board on this build, mode DISABLED, streaming to kawa; Echo connected.

## 2026-12-26T16:55:06Z - Claude Fable 5.2 - Stray connection-failed teardown at boot: cause found, recovery added

- Cause: boot auto-connect page to the last device overlaps that device connecting in. The stack accepts the incoming link, the ESP32 controller keeps paging, and 5.12 s later the page timeout (conn complete st 0x04, hdl 0xfff) is applied by Bluedroid to the live link (`l2c_link_hci_conn_comp` bad-state path): profiles close, the stack forgets the link, no ACL disconnect event, controller and peer keep the link, reconnects get "Conn Exists".
- `btsnd_hcic_create_conn_cancel` at incoming link-up does not stop the page (controller answers 0x0b, still times out). Not used.
- Fix: `bt_link_acl.c` notes ACL handles from GAP events; `bt_link_drop_forgotten_acl` (bt_link_role.c), called on A2DP DISCONNECTED, sends HCI disconnect for the noted handle when the stack has no ACL and none was reported down. New `test_bt_link_acl` (6 cases). ctest 109/109, binding-lifecycle sanitizer script rc 0, device + Unity builds clean, sdkconfig unchanged.
- Hardware: verified with a temporary injection hook (calling `l2c_link_hci_conn_comp(4, 0xfff, kawa)` while streaming; removed, not committed): disc complete 50 ms after the disconnect, reconnection 1/5 connected 6 s later, stream restarted. No false trigger on kawa-side A2DP disconnect, board DISCONNECT, supervision-timeout loss, failed page. The real collision reproduced in several trials but only with the link still authenticating (disconnect then waits ~30 s on an LMP timeout); the streaming case was not reproduced again with the fix.
- Rig lessons: kawa-side `bluetoothctl connect` racing a board RESET can leave kawa refusing or not accepting connections (br-connection-unknown, board sees st 0x10/0x22) until `bluetoothctl power off/on`. The trials also broke the board<->kawa bond (auth fail rsn 0x5); a board-initiated PAIR is not stored by kawa (Bonded: no). Re-bond from kawa: UNPAIR on board, `remove` + scan on kawa, then `pair` and `trust` from kawa inside `bluetoothctl --agent NoInputNoOutput` (send default-agent after the agent registers). Never grep `$SP/*`: cmd.fifo blocks.
- Side effects left on kawa: the board's device entry was removed and re-created (paired, bonded, trusted again). arisu's audio-sink role is off, so CONNECT to arisu fails at SDP (status 3); arisu was only sent two connect attempts.
- Open: boot-time connect that fails outright in a collision is not retried. Board is on the final build, streaming to kawa, Echo unblocked, LAST_MAC set again by the successful connect (check after next boot).

## 2026-12-26T18:28:18Z - Claude Fable 5.2 - Boot auto-connect retried through the reconnect round

- `main.c` no longer calls `bt_connect()` once at boot; it calls the new `bt_connection_manager_connect_with_retries(mac)`, which starts an ordinary reconnect round: up to 5 opens, the first at once with the full 5.12 s page, the rest with the 4 s pause and 2.56 s page. `DISCONNECT` cancels it; if a connection is already coming in the first open is held until that ends.
- First version used the short page for the first open as well: on three plain boots in a row all five opens failed (st 0x04) against kawa, which answered a manual CONNECT only after 3.1 s. Hence `next_page_full` for the first open.
- Host: 6 new cases in `test_bt_reconnect_deferred` (28 total), ctest 109/109, all `run_bt_*_test.sh` rc 0, layering check passes. Device and Unity builds clean, sdkconfig unchanged.
- Hardware: 5 plain boots connected on the first open. With kawa's adapter off at boot, open 1 failed after 5.1 s and attempt 2/5 connected after the adapter came back. Three `collide1` trials: the board's first page won every time, so a real both-fail collision was not reproduced with this build.
- Seen again, older than this change (same pattern in `serial_a2dp_stuck.log`): after a board-initiated connect kawa takes the central role, the role request stays unanswered, "A2DP start was not accepted (status 1)" at +15 s, link lost at +30 s (rsn 0x24), and then all five 2.56 s reconnect pages to kawa fail, leaving the board disconnected. A manual `CONNECT` then works and streams. Not fixed.
- Rig: kawa's adapter was power-cycled four times (Echo dropped and came back). Board ends on this build, streaming to kawa after a manual CONNECT + START.

## 2026-12-26T19:04:57Z - Claude Fable 5.2 - Board is ACL central from link start; 30 s first-link drop to kawa gone

- Cause of the once-per-boot drop: kawa took the central role, the board's `BTM_SwitchRole` request went unanswered, controller dropped the link at the 30 s LMP timeout (rsn 0x24).
- Fix: `bt_link_keep_central_role()` (`bt_link_role.c`), called in `bt_manager.c` right after `esp_bluedroid_enable()`: `L2CA_SetDesireRole(DISALLOW_SWITCH)`, `L2CA_SetDesireRole(MASTER)`, `bta_sys_clear_default_policy(BTA_ID_AG, role switch)`. All stack-internal symbols.
- Hardware: 8 of 9 boot connects central on the first open and streaming at +48 s; kawa-opened connects central and streaming (fresh link once, hdl 0x80, role 0; twice over an ACL that was still up). No rsn 0x24 loss.
- Boot 3 of 9 failed: own link up, dropped 0.4 s later with rsn 0x05, kawa connected in and left (0x13), remaining opens st 0x04. Manual CONNECT worked. Boot 8 showed an extra kawa-opened link dropped with rsn 0x05 while the board's link stayed. Not explained.
- Side effect: with role switch off in the default policy the controller answers the board's own switch command with "command disallowed" (seen once, opcode 0x080b), so `bt_link_request_central_role` is now inert. One "Cmd Disallowed" for opcode 0x0c37 right after an accepted-as-central link came up.
- Not tested: a call (HFP) with this build, any real headset. ctest 109/109, device + Unity builds clean, sdkconfig unchanged.
- The user asked whether their "LG 1117" headset is visible: a 12 s scan from kawa showed no LG/HBS/Tone device; not in kawa's or the board's paired list.
- Rig: board on this build streaming to kawa, HFP mode DISABLED, LAST_MAC was cleared once for a test and is set again by the later connects (boot auto-connect works).

## 2026-12-26T19:17:24Z - Claude Fable 5.2 - First try with the LG HBS750 headset: paired, A2DP open refused

- Headset: LG HBS750, `00:18:6B:76:D7:1C` (the user first called it "LG 1117"; it may also be paired to their Samsung A54). Found by kawa and by the board's `SCAN` once it was in pairing mode.
- Board paired with it (`EVENT|PAIR|SUCCESS`), but every `CONNECT` ended the same way, 4 times: ACL up (hdl 0x81), `BTA_AV_OPEN_EVT::FAILED status: 3` (stream connection failed) 250 to 300 ms later, headset drops the link 2 s after that (rsn 0x13). Same result on the previous build (532911c3 files flashed temporarily, then restored), so the central-role change is not the cause. Cause not found. Afterwards the headset was no longer discoverable.
- Seen before the headset attempts, with only the kawa link up (board central, link in sniff): `Conn Limit Exceeded` (0x09) for remote name requests during `SCAN` and for Create_Connection to the headset, until the kawa ACL went 70 s after `DISCONNECT`. `DISCONNECT` closes A2DP but kawa keeps the ACL. Controller limit is 2 ACLs. Not checked whether this also happened before the central-role change.
- Rig: board on d1d32862 build, not connected, `LAST_MAC` cleared (no auto-connect at boot until the next successful connect), board no longer connected to kawa. Log copy: scratchpad `serial_lg_hbs750.log`.

## 2026-12-26T19:35:25Z - Claude Fable 5.2 - LG HBS750: why A2DP fails (only an aptX endpoint is offered)

- The user found the headset does not accept connections while charging over USB; unplugged, it connects to the board by itself (incoming ACL, HFP SLC comes up, board central).
- A2DP still fails with `BTA_AV_OPEN_EVT::FAILED status: 3`. Temporary debug build (BT_APPL/BT_AVDT at debug, `CONFIG_LOG_MAXIMUM_LEVEL_DEBUG`, reverted afterwards): AVDTP discovery returns one endpoint only, `seid 5, in use 0, sink`, and its capabilities are `codec_type:255` (vendor codec, aptX on this model). No SBC endpoint is listed, so `bta_av_co_audio_getconfig` ends with "last sink reached" and the open fails. The board supports SBC only.
- Not known why the SBC endpoint is missing. Guess (mine, unverified): the headset is multipoint and its SBC endpoint is taken by the user's Samsung A54, which may still be connected.
- Board back on the d1d32862 build, sdkconfig unchanged. Debug log copy: scratchpad `serial_lg_hbs750_debug.log`.

## 2026-12-27T02:05:58Z - Claude Fable 5.2 - BBGW CI fixed; ACL disconnect while sniffing jammed kawa, fixed

- BBGW I2S Source CI (c22fecc0): setup-python has no 3.9 for the current ubuntu-latest, fail-fast cancelled 3.10/3.11. Matrix is now 3.10 and 3.11, fail-fast off. Run green.
- "Conn Limit Exceeded" (0x09) for Create_Connection reproduces 5 of 5 whenever one ACL is up, board central or peripheral, so it is not from the central-role change (also in a log from before it). Bluedroid pages again after the old link is gone. Why the controller refuses with 1 of 2 ACLs in use: not found.
- New bug found on the way, caused by the board now being central: Bluedroid sniffs the link when A2DP closes and disconnects the ACL 4 s later; that disconnect took 31 s (HCI 0x22) and left kawa with `br-connection-unknown` and deaf to pages until `bluetoothctl power off/on`. 2 of 2. Likely cause of the "boot 3" failure and of several kawa jams earlier today.
- Fix: `bt_link_note_profile()` in `bt_link_sniff.c`: when the last profile (A2DP/HFP) closes, sniff is removed from the link policy (wakes the link) until the ACL ends; a profile reopening gives it back. The policy call must be made even if a reason was already held, because the stack re-enables sniff by itself at close. 8 new host cases (22 in `test_bt_link_sniff`).
- Checks: ctest 109/109, sanitizer scripts all rc 0, prod build 0, sdkconfig unchanged, Unity build 0. Hardware: 7 of 7 disconnects done 0.1 s after the HCI disconnect, kawa healthy afterwards each time.
- Open: manual `CONNECT` after a disconnect gave the board the peripheral role twice (boot connects central), unexplained. `SCAN` during music starves the stream (heap 10.6 KB, 281 held reads in 12 s). `docs/PR5_DUPLEX_REVIEW_FIXES_TODO.md` finding 8 has the details.
- Rig: kawa's adapter power-cycled 4 more times. A probe with `bluetoothctl connect` from kawa makes kawa hold the ACL after the board closes A2DP; use probe-free trials (scratchpad `disctest2`). Board on this build, connected to kawa and streaming.

## 2026-12-27T02:12:15Z - Claude Fable 5.2 - LG HBS750 retried on 0d935b74: same A2DP failure

- `CONNECT 00:18:6B:76:D7:1C`: ACL up after 0.4 s, `BTA_AV_OPEN_EVT::FAILED status: 3` twice, headset dropped the link after 7 s. Same as before. Not known whether the user's A54 had Bluetooth off.
- Ruled out a truncated endpoint list in the stack: `BTA_AV_NUM_SEPS` is 32, and the earlier debug log shows `num_seps:1` (seid 5, codec 255), so the headset itself lists one endpoint.
- Seen again on a plain `DISCONNECT` from kawa: "left the central-role request unanswered for 589 s and the link was lost: not asking this device again until reboot". Wrong for an ordinary disconnect (rsn 0x13); the request is refused locally since d1d32862, so nothing was pending. Not fixed.
- Rig: board disconnected (last peer tried: the headset).

## 2026-12-27T02:33:47Z - Claude Fable 5.2 - LG HBS750 refuses A2DP from kawa too

- Another board `CONNECT` with the headset already linked for HFP (it connected in by itself): `BTA_AV_OPEN_EVT::FAILED status: 3` twice, as before.
- With the user's OK, paired kawa with the headset (pairing mode: hold Call while switching on). HFP works from kawa (card profiles `headset-head-unit` mSBC and CVSD only). No A2DP profile and no remote endpoint objects; `ConnectProfile` for Audio Sink fails with `br-connection-create-socket`. Kawa plays A2DP to the Echo with the same configuration.
- So the headset turns A2DP away from two different sources: not a board fault. Why (another device holding its A2DP, or the headset itself) is not known; whether the user's A54 was off is not confirmed.
- Rig: kawa disconnected from the headset, pairing on kawa kept for now (remove with `bluetoothctl remove 00:18:6B:76:D7:1C`).

## 2026-12-27T02:48:21Z - Claude Fable 5.2 - LG HBS750 A2DP fixed: stack kept only the first peer endpoint

- arisu (Bluetooth switched on over ssh with the user's OK; it already had the headset paired) played A2DP to the headset with aptX and, after `switch-codec`, with SBC. So the headset does offer SBC.
- Cause on the board: ESP-IDF 6.1 `AVDT_NUM_SEPS` = `UC_BT_A2DP_SEP_NUM_MAX` = 1 without the external-codec option, and `avdt_msg_prs_discover_rsp` caps the peer's endpoint list at `AVDT_NUM_SEPS`. HBS750 lists aptX (seid 5) first, so SBC was dropped. `BTA_AV_NUM_SEPS` (32) is not the limit that counts.
- Fix: build-wide `AVDT_NUM_SEPS=6`, `BTA_AV_MAX_SEPS=1` in `esp_bt_audio_source/CMakeLists.txt`. Prod build 0, sdkconfig unchanged, Unity build 0. Hardware: connected to the headset in 3.6 s, central, streaming, beeps sent. Free DRAM while streaming 22.0 KB.
- Debug notes: AVDT traces need `AVDT_SetTraceLevel(5)` after `esp_a2d_source_init()` (`avdt_cb.trace_level` is never set from Kconfig), plus `CONFIG_LOG_MAXIMUM_LEVEL_DEBUG` and `esp_log_level_set("BT_AVDT", DEBUG)`.
- New, not fixed: `CONNECT` to device B while device A still holds a profile-less ACL fails at once ("Conn Limit Exceeded" -> SDP error 0x9 -> A2DP status 2), no retry. kawa holds such an ACL after a board `DISCONNECT` when kawa opened or probed the link.
- Rig: board on this build, streaming to the headset. kawa has the headset paired (remove with `bluetoothctl remove 00:18:6B:76:D7:1C`). arisu's Bluetooth is ON now (was soft-blocked before); headset not connected to arisu.

## 2026-12-27T02:52:25Z - Claude Fable 5.2 - R2 passed with the LG HBS750 (call end during/after A2DP handoff)

- Board 1536736e, central, mSBC calls. 8 calls: one ended after 12 s, six ended 0.02 to 0.60 s after `HFP AUDIO START`, one over a stream paused with `STOP`. Every streaming case: 1 suspend request, 1 stopped, 1 resume request, 1 started, A2DP streaming afterwards. Paused case: no suspend, no resume, stream stayed suspended until `START`.
- No errors or allocation failures. MIN_FREE heap 4,996 bytes after the calls.
- Not done: listening check by the user; a hang-up landing exactly inside the ~50 ms suspend window.
- `docs/PR5_DUPLEX_REVIEW_FIXES_TODO.md`: R2 ticked, results table added. All hardware items in that file are now ticked.
- Rig: board streaming to the headset with HFP SLC up, mode HFP_FULL. Logs in scratchpad: `r2_a.log`, `r2_b_*.log`, `r2_c.log`.

## 2026-12-27T03:06:34Z - Claude Fable 5.2 - Headset audible; AVDT_NUM_SEPS cut to 4; stream starvation found

- User heard "tapping" on the 1536736e build after the R2 calls: the A2DP feed was held back almost all the time (free heap 15.1 KB at rest, 10.7 KB with one 4.1 KB packet out, reserve 12 KB), so one packet went out about every 0.5 s. The R2 event counts stand, but music after those calls was not playing properly.
- `AVDT_NUM_SEPS`: 448 bytes each (`sizeof(tAVDT_SCB)` via gdb on the ELF). 2 -> headset A2DP refused again (status 3). 4 -> works. Committed 4.
- On the 4 build the user confirmed a steady 10 s tone. Three calls in a row left streaming heap at 24.8 KB and a beep with 0 held reads. MIN_FREE fell to 2,328 bytes during a call start.
- Starvation reproduced without a call: `STOP`/`START` cycles alternate between 24.9 KB and 16.1 KB free while streaming; at 16.1 KB a beep has held reads (12 in 11 s). The headset acknowledged one suspend only 6.7 s after `STOP`; a `START` before that gets "un-acked a2dp cmd: 3" and "start was not accepted (status 2)". What the missing 8.7 KB is (two media buffers?) is not found. `MEM` readings move by 4.1 KB per packet in flight, so compare several.
- Rig: board on the AVDT_NUM_SEPS=4 build, connected to the headset (A2DP + HFP SLC, mode HFP_FULL). LAST_MAC is the headset.

## 2026-12-27T03:18:27Z - Claude Fable 5.2 - A2DP starvation: standing 2-packet queue, fixed by draining during a hold

- Heap maps (temporary `heap_caps_walk` output in `MEM`, removed) showed the "missing" 8.7 KB is two queued media packets of 4,352 bytes each, not a leak. The queue forms at `START` (0.4 s unsniff while audio is produced) and never shrinks. Rest level 15.3 KB instead of 24.0 KB; a third packet gives 10.9 KB, under the 12 KB reserve, so one read in two or three was dropped for as long as the stream ran.
- Fix in `bt_events_a2dp_data.c`: once held, stay held until free heap reaches reserve + 2 packets (20,992), at most 12 reads; if the wait runs out, use the plain reserve rule until the heap has been seen above that level. 3 new host cases (11 in `test_a2dp_data_callback_diagnostics`).
- Checks: ctest 109/109, sanitizer scripts rc 0, prod build 0, sdkconfig unchanged, Unity build 0. Hardware (LG HBS750): 6 `STOP`/`START` cycles, 0 held reads during a 10 s tone in each. A 1.4 s run of holds appeared once while the headset opened HFP during the stream.
- The 17-read holds seen on the first headset build (tapping every 0.5 s) were not reproduced on this build; cause of that exact pattern not confirmed.
- `MEM` and the heap walk are not atomic: free size moves by 4,352 per packet between them.
- Rig: board on this build, streaming to the headset; headset opened HFP SLC by itself; HFP mode DISABLED after the reflash.

## 2026-12-27T03:21:27Z - Claude Fable 5.2 - User confirmed steady tones on the LG HBS750 (b94629f1)

- Two 10 s tones, each after `STOP`/`START`, 0 held reads in the log; the user listened and reported both steady.
- Still not listened to: music resuming after a call (R2 was ticked on event counts; the starvation fix came after it).

## 2026-12-27T03:26:03Z - Claude Fable 5.2 - Listening test on the LG HBS750: music after a call is steady, call audio buzzes

- Build b94629f1, mSBC, board central. Sequence: 4 s of `BEEP` as music, 8 s call (rest of the beep routed into the call), then a fresh 10 s `BEEP`. The user heard: a beep, then a buzzing sound, then the tone. So music returns after a call and is steady (log: 0 held reads in that tone); this is the first by-ear confirmation of R2's resume.
- Open: the tone inside the call sounds like buzzing on the headset, not like a tone. Board-side downlink counters are clean over 3 calls (SENT_FRAMES=4252, SEND_FAIL=0, ALLOC_FAIL=0, UNDERRUN_FRAMES=0, SILENT=0). Call audio had only been measured on kawa (993 Hz, 99% clean), never by ear on a headset. Cause unknown; not yet tried with CVSD.
- Uplink from the headset in the same calls: BAD_FRAMES=428 of 4257 callbacks (10%), CONCEALED_FRAMES=370, I2S UNDERFLOW_EVENTS=29.
- `SYNTH ON` produced no sound on the headset (SYNTH_BYTES counts up, SOURCE stays I2S); an earlier "tone" test with it was silent for the user. Not investigated.
- About 0.6 s of held reads right after a call ends (free heap 11.7 KB while call memory is released), then steady. MIN_FREE 5,656 bytes.

## 2026-12-27T03:28:30Z - Claude Fable 5.2 - Call audio on the LG HBS750 is bad with CVSD too; uplink loses 10% on both codecs

- Forced CVSD (`HFP CODEC CVSD`, restored to AUTO afterwards, both stored): tone as music, 12 s CVSD call carrying the tone, tone as music. The user: the narrowband call tone was "really scratchy". With mSBC it was "buzzing". Music before and after was fine (0 held reads in the last tone).
- So the fault is not in the mSBC path. Board-side downlink counters stay clean (SEND_FAIL=0, UNDERRUN_FRAMES=0, SOURCE_ERRORS=0).
- Uplink bad frames in the same calls: mSBC 428 of 4257 callbacks (10.1%), CVSD 199 of 1996 (10.0%). Same rate on both codecs points at the eSCO link to this headset (slots lost), and the downlink probably loses about as much. Not yet investigated; the uplink bad-frame rate can serve as a measure without a listener.

## 2026-12-27T03:39:40Z - Claude Fable 5.2 - Sniff block repeated when a stream stops under a call; headset call loss is random, not periodic

- Found: a call that starts while music plays lost its sniff block. `bta_av` sets the sniff policy again when the stream is suspended, and `bt_link_set_sniff_allowed()` made no policy call because the HFP reason was still held. The link sniffed at 160 slots (100 ms) about 1 s into the call. Fix in `bt_link_sniff.c`: when one reason ends and another remains, the block is applied again (only for a reason that was held). 4 host cases updated. On hardware: no mode change to sniff during an mSBC and a CVSD call started under music.
- That did not change the loss with the LG HBS750: still 10-11% bad uplink frames (219 of 1995 mSBC, 199 of 1978 CVSD). The user heard both calls as scratchy, the CVSD one lower in pitch (pitch not explained).
- eSCO settings with the headset (temporary `BTM_ReadEScoLinkParms` probe, removed): eSCO, interval 12 slots, retransmission window 2, 60 bytes each way, air mode 3 (mSBC) / 2 (CVSD). Same as kawa and arisu.
- Bad-frame positions in a 14 s mSBC call (temporary recorder, removed): the first 19 frames, then 94 of about 1790 (5%) at irregular gaps (2 to 94 frames, no period). So after call start the loss looks like random radio errors, not a scheduling fault. Distance and obstacles between board and headset not known; TX power is the IDF default.
- Checks: ctest 109/109, sanitizer scripts rc 0, prod build 0, sdkconfig unchanged, Unity build 0. Board on the clean build.

## 2026-12-27T03:50:44Z - Claude Fable 5.2 - Headset call loss: S3 Wi-Fi and channel range ruled out, distance matters (no code change)

- Uplink bad-frame rate in 22 s mSBC calls to the LG HBS750, headset 1-2 feet from the board: 5.3%, 2.6% with the S3 running; 3.4%, 4.1% with the S3 held in its bootloader (`esptool --after no_reset`, reset afterwards). The S3's Wi-Fi is not the cause. The user moved the headset closer during these runs; the earlier 12 s calls gave 10-11%.
- Nearby 2.4 GHz Wi-Fi seen from kawa: channels 1, 6, 9 (strongest) and 11.
- Channel map experiment inside one call (temporary `esp_bt_gap_set_afh_channels` switch, removed): all 79 channels 2.7%, BT 0-22 only 2.3%. No clear gain. Setting BT 59-78 (20 channels) mid-call hung the controller (task watchdog on CPU 0, btController spinning, every 5 s); the board had to be reflashed/reset. Do not set a minimal map during an eSCO call.
- Not tried: BR/EDR TX power (IDF default 0 to +3 dBm, max +9 dBm; nothing in the firmware sets it), basic-rate EV3 packets instead of 2-EV3. The direction the user hears cannot be measured from the board.

## 2026-12-27T04:03:17Z - Claude Fable 5.2 - Headset call loss: TX power and EV3 packets do not help (no code change)

- LG HBS750 back at 1-2 feet. All temporary code removed afterwards; board on the clean e5d10d8b build.
- TX power: default (0 to +3 dBm) 11.4% bad uplink frames, forced +9 dBm (`esp_bredr_tx_power_set(P9, P9)` after controller enable) 10.2%. The user heard both calls as scratchy.
- `BTM_ChangeEScoLinkParms` to EV3 mid-call (latency 8, packets 0x03C8): returned BTM_CMD_STARTED, link parameters unchanged, and no audio frame arrived from the headset for the rest of the call. Recovered when the call ended. Not usable.
- EV3 from call setup (temporary `--wrap=btsnd_hcic_setup_esco_conn`, mSBC request changed from lat 13 / pkt 0x380 to lat 8 / pkt 0x3C8): link came up as eSCO, interval 6 slots, window 4, 30 bytes each way. The controller still delivers 60-byte frames. Bad frames 558 of 2792 (20%), i.e. about 10% per 30-byte packet, the same per-packet rate as with 2-EV3. So basic-rate modulation and a wider retransmission window do not reduce it.
- Reading (mine): about one eSCO packet in ten is missed whatever the power, modulation or window, at irregular positions. That fits slots not being served better than it fits radio noise. Open ideas: the board being ACL central for this headset (kawa is always central and gave under 1%), the headset itself (multipoint scanning), or this particular board. The 2.5-4% seen with the headset moved closer is unexplained by that reading.

## 2026-12-27T04:10:36Z - Claude Fable 5.2 - kawa control not obtained: the headset's HFP link cannot be dropped by command (no code change)

- Tried to re-measure call loss against kawa on e5d10d8b. `DISCONNECT` closes only A2DP to the LG HBS750; its HFP service link stays up through `HFP DISCONNECT`, `HFP MODE DISABLED` and a `RESET` (the headset or the boot auto-connect brings it back), and `CONNECT` to kawa then fails with "Conn Limit Exceeded" / A2DP status 2. `LAST_MAC <mac>` is not a set command (UNKNOWN_SUBCMD).
- Two readings labelled kawa in that attempt were still the headset with A2DP closed: 8.0%, 7.5%, 7.4%, 8.9% bad uplink frames. So the loss does not depend on the A2DP profile being open.
- kawa's last call measurements (under 1% loss, 993 Hz tone 99% clean) are from earlier builds, by instrument only. Not repeated on the current build.
- Rig: board HFP mode DISABLED, A2DP to the headset closed, HFP SLC to the headset up. kawa reconnected to the Echo by itself.

## 2026-12-27T04:19:00Z - Claude Fable 5.2 - kawa control on the current build: 0.4-0.9% call loss with the board as central (no code change)

- Headset switched off by the user. Board (e5d10d8b) connected to kawa, kawa in the PERIPHERAL role (`hcitool con`), so the board is ACL central as it is with the headset. mSBC call, three 20 s windows: 26, 11, 24 bad of 2868 frames (0.9%, 0.4%, 0.8%).
- So the 8-11% loss with the LG HBS750 is not a regression in the firmware and not caused by the board being central. It is specific to that headset (or to the radio path to it).
- Found on the way, not fixed: (1) the first `HFP AUDIO START` to kawa timed out (`ERR|HFP|ESP_ERR_TIMEOUT`, AUDIO FAULTED, HEALTH FAULTED TIMEOUT); the link had just gone into sniff (interval 804) with A2DP remote-suspended. (2) After that fault, `HFP AUDIO STOP` and `START` both return ESP_ERR_INVALID_STATE; only a `RESET` cleared it. Log copy: scratchpad `serial_kawa_fault.log`.
- Rig: board connected to kawa (A2DP + HFP SLC, HFP_FULL), headset off, kawa's Echo link disconnected by me (it reconnects by itself).

## 2026-12-27T05:18:26Z - Claude Fable 5.2 - Fix: HFP AUDIO STOP now recovers from a faulted call start or stop

- Before: a call start or stop whose event never arrived left audio state FAULTED, health FAULTED and the audio operation TIMED_OUT. Nothing cleared them (`bt_duplex_recover()` existed but had no caller and refused an audio state of FAULTED), so every later `HFP AUDIO START`/`STOP` returned ESP_ERR_INVALID_STATE until a reboot.
- Now: `bt_hfp_audio_stop()` with health FAULTED, I2S STOPPED and audio FAULTED or DISCONNECTED runs a recovery: asks the stack once more to drop the audio link (result ignored), calls `bt_duplex_recover()` (new session generation, health OK, audio DISCONNECTED with an event), sets the operation back to IDLE. `bt_duplex_recover()` accepts audio FAULTED when I2S is STOPPED. A quarantined or faulted I2S writer is not recovered this way; health QUARANTINED is not either.
- 5 new host cases in `test_bt_hfp_audio_control_cases.c` (36 in that runner). ctest 109/109, sanitizer scripts rc 0, prod build 0, sdkconfig unchanged, Unity build 0.
- Hardware (kawa, temporary hook that swallowed one audio connect, removed): start -> ESP_ERR_TIMEOUT after 10 s, start again -> INVALID_STATE, stop -> OK with EVENT AUDIO DISCONNECTED and HEALTH OK RECOVERED, next start -> CONNECTED_MSBC, 0.6% loss over 15 s, stop OK, music resumed.
- Not explained: why the original start to kawa got no audio event for 10 s (kawa had just been connected; could not be provoked again by setting kawa's card profile to off, the kernel accepts the SCO link anyway). A link that comes up after the recovery was only covered by the host test (its event is stale).

## 2026-12-27T06:23:39Z - Claude Fable 5.2 - Headset on again: call loss still 12%, music starved once after switching from kawa (no code change)

- Board (9586b885) moved from kawa back to the LG HBS750 by command (`HFP DISCONNECT`, `DISCONNECT`, `bluetoothctl disconnect` on kawa, `CONNECT`), no reboot.
- 10 s tone as music before any call: 355 held reads. Free heap rested at about 20.8 KB with the queue empty (16.4 KB with one packet out), so two packets in flight dipped under the 12 KB reserve; 20.8 KB is also just under the drain target (20,992), so the bounded wait ran out and the plain rule applied. About 3 KB less free than a fresh boot on the headset; what holds it after the kawa session is not known.
- mSBC call with the tone: 231 bad of 1871 uplink frames (12.3%).
- Tone after the call: 8 held reads; free heap then rested at 23.2 KB and 8 s idle gave 0 holds.

## 2026-12-27T07:25:00Z - Claude Fable 5.2 - Fix: A2DP media packet buffers shrunk to their content; music crackle on the headset gone

- Cause of the crackling music on the LG HBS750 (user: "really crackly" tone before a call): packets waiting for the headset pile up during playback (free heap stepped from 23.2 KB down to 10.1 KB within about 90 s, 4,352 bytes per waiting packet), and with three waiting the 12 KB feed reserve dropped audio continuously. The b94629f1 drain logic did not help: this boot's empty-queue level (20,948) was 44 bytes under its fixed target, and 12 reads (about 35 ms) are too short to empty a queue the headset takes in real time. A trial with 120 reads and a retry cooldown still gave 95 hold episodes in 4 minutes (not kept).
- Each media packet buffer is 4,112 bytes (`BTC_MEDIA_AA_BUF_SIZE`, not configurable) for at most 1,008 bytes of payload (`BTA_AV_MAX_A2DP_MTU`). New device-only `bt_a2dp_tx_shrink.c` wraps `btc_a2dp_source_audio_readbuf()` (`--wrap`, IDF 6.1 only) and `realloc()`s each buffer down to header + offset + length + 16 as the stack takes it from the encoder. No host test covers it (device-only, as `bt_acl_accept_role.c`).
- Hardware, headset: free heap while streaming 25.3-27.1 KB; 4 minutes of playback 0 holds, no crash; 10 s tone before a call 0 holds, tone after 0 holds. The user heard both music tones as solid.
- Unchanged: the call itself. 8.1% bad uplink frames in that run; the user heard the call tone as scratchy and staticky.
- Checks: ctest 109/109, sanitizer scripts rc 0, prod build 0, sdkconfig unchanged, Unity build 0.
- Left as is: the drain-until-empty logic from b94629f1 and its fixed 20,992 target. With small packets it should rarely engage; not re-examined.

## 2026-12-27T07:42:22Z - Claude Fable 5.2 - Headset call loss: channel selection is a real lever (kawa uses 20 channels here; board uses all 79)

- kawa as audio gateway to the LG HBS750 (mSBC, kawa central, board not involved), 10 s 262 Hz tone with `paplay`: the user heard it "weak and a little scratchy but not as scratchy as with the ESP32". So the headset's call audio is not clean from kawa either, but the board is worse.
- `hcitool afh` on kawa for that link: 0x0000204010400cd0e63f, i.e. only 20 channels in use (21, 30, 36, 46, 50, 51, 60, 62, 63, 65, 66, 69-77 by my reading of the byte order), mostly above Wi-Fi channel 11. `hcitool rssi` 0 (in the golden range), link quality 255.
- Board as central with a temporary `esp_bt_gap_set_afh_channels` switch (removed), map = kawa's channels plus 58-78 (27 channels), set between calls, mSBC calls of about 14 s to the headset, bad uplink frames: all channels 14.6%, 12.6%; kawa-like map 6.2%, 2.2%, then 8.3%, 7.0%. No controller hang this time (map set outside a call, 27 channels). Music tone afterwards 0 holds.
- Reading (mine): the ESP32 as central does not avoid the busy Wi-Fi channels by itself for this headset, and a static map copied from kawa roughly halves the loss but does not cure it; the band here is crowded and changes. The earlier test with BT 0-22 picked a busy part of the band. With kawa as the peer the board got under 1%; whether kawa's channel reports are what protect that link is not checked.
- Idea, not started: the S3 has Wi-Fi and could scan for busy channels and send the WROOM-32 a channel map over the command link.

## 2026-12-27T07:55:34Z - Claude Fable 5.2 - AFH command on the WROOM-32: Wi-Fi-derived channel map takes headset call loss from 6-7% to about 1%

- User chose live channel avoidance (S3 scans Wi-Fi, WROOM-32 avoids those Bluetooth channels). This entry is the WROOM-32 half.
- New `bt_manager/bt_afh.c/.h`: map helpers, `bt_afh_map_from_wifi()` (closes the Bluetooth channels within 11 MHz of each Wi-Fi network at -80 dBm or stronger, half weight beyond 9 MHz; if fewer than 24 are left, reopens the least disturbed, lowest channel first), and state: a map is handed to `esp_bt_gap_set_afh_channels()` at once, or kept until the call ends if HFP audio is up (a 20-channel map set mid-call hung the controller earlier). The same map again is not re-sent. Minimum 24 channels.
- New command `AFH [STATUS] | WIFI <26 hex> | SET <20 hex> | DEFAULT` (`cmd_handlers_afh.c`). `WIFI` takes one strength byte per Wi-Fi channel 1..13 (0 = none, else RSSI + 100).
- Hardware, LG HBS750, mSBC calls of about 14 s, bad uplink frames: default 6.4%, 7.4%; after `AFH WIFI 4D000000005F00006400430000` (channels 1/6/9/11 at the levels kawa saw; map 0100F003000000F0CF7F, 24 channels) 0.7%, 1.5%, 0.5%. No controller hang.
- Checks: 15 new host cases (`test_bt_afh`), ctest 110/110, sanitizer scripts rc 0, prod build 0, sdkconfig unchanged, Unity build 0, main layering check passes.
- Blocker for the end-to-end test: the S3 to WROOM-32 command link is dead. The S3's boot probe times out (`DIAG|BTLINK|PROBE|cmd=STATUS,transport=ESP_ERR_TIMEOUT`) and the WROOM-32 logs no UART2 command. Wiring should be S3 GPIO17 (TX) to WROOM GPIO16 (RX) and S3 GPIO18 (RX) to WROOM GPIO17 (TX). The user has been told.
- Pending: the S3 half (Wi-Fi scan, `AFH WIFI` over `bt_link`), and the user's ears on the improved calls.

## 2026-12-27T08:00:52Z - Claude Fable 5.2 - S3 half of channel avoidance: Wi-Fi scan reported as AFH WIFI; board-to-board command wire is dead

- New `esp_i2s_source/components/afh_feed`: `afh_report.c` (pure: strongest RSSI per Wi-Fi channel 1..13 over the last 3 scans, text of the `AFH WIFI` command) and `afh_feed.c` (task: active scan 8 s after boot then every 120 s, own SoftAP channel counted at full strength, sends over `bt_link`). Started from `main.c` after wifi_mgr when Wi-Fi and bt_link are up. S3 console: `AFH [STATUS] | SCAN`.
- Checks: 10 new host cases (`test_afh_report`), S3 host suite 31/31 strict, ASan and UBSan; `idf.py build` clean; flashed to the S3 on /dev/ttyACM1.
- On hardware the S3 scan works: report `64002500003900004C002D0000` (own AP on ch 1, others on 3, 6, 9, 11).
- NOT working end to end: the S3 gets no answer from the WROOM-32 on the command wire (`SEND_FAILS=1`, ESP_ERR_TIMEOUT), and it did not before this change either (boot probe `DIAG|BTLINK|PROBE_DONE|ok=0/2` on the old firmware). The WROOM-32 reports its UART2 ready (tx=17 rx=16). Expected wiring: S3 GPIO17 (TX) to WROOM GPIO16 (RX), S3 GPIO18 (RX) to WROOM GPIO17 (TX), common ground. Not diagnosed further; needs the user to look at the jumpers.
- The S3's report typed into the WROOM-32 by hand over USB gave map 0100C003000000F0FF7F (24 channels) and headset mSBC calls with 0.7% and 0.3% bad frames (default map earlier the same session: 6.4%, 7.4%).
- State left: the WROOM-32 holds that map until its next reboot, then goes back to all channels until a report arrives. The user has not yet listened to a call with the map.

## 2026-12-27T08:30:09Z - Claude Fable 5.2 - Board-to-board command wire still dead after ground reattached; map on/off call comparison

- User found the GND jumper between the boards had come off and reattached it. The S3's AFH report still times out. With the WROOM-32 set to AFH DEFAULT, an S3 report left it at DEFAULT, so S3 TX (GPIO17) to WROOM RX (GPIO16) is not arriving; the answer direction is untested. User says the two signal jumpers still need attaching.
- Headset mSBC calls, bad uplink frames. All channels: 4.1%, 4.6%, 6.4% (user: all scratchy). Map from the S3's scan typed in over USB (`AFH WIFI 64000000003D00005100290000`, map 0100C003000000F0FF7F): 0.3%, 1.0%, 4.5%. The third call shows the map does not hold on every call; cause unknown. User's ear verdict on the map-on calls still pending.
- The WROOM-32 holds the typed-in map until its next reboot.

## 2026-12-27T09:04:09Z - Claude Fable 5.2 - Command wire: answer direction connected, S3 GPIO17 to WROOM GPIO16 open

- After the user reattached jumpers (and the WROOM-32 lost USB power once and came back as /dev/ttyUSB1), the S3's AFH report still timed out. Swapping the S3's TX/RX pins in a test build did not help.
- Temporary pin test (not committed): each board read its own UART RX pin with a pull-down, then a pull-up. S3 GPIO18 read 1 both ways, so the WROOM-32's TX (GPIO17) is connected and driving it. WROOM-32 GPIO16 read 0 with pull-down and 1 with pull-up, so nothing drives it: the wire from S3 GPIO17 is open or on the wrong pin.
- Both boards reflashed with the committed firmware afterwards. WROOM-32 is on all channels, HFP mode back to its post-flash default.

## 2026-12-27T10:59:28Z - Claude Fable 5.2 - Channel avoidance works end to end; call loss higher overall after rewiring

- After the user redid the jumpers the S3's AFH report reaches the WROOM-32 by itself: with the WROOM-32 set to AFH DEFAULT and the S3 restarted, the WROOM-32 logged `BT_AFH: channel map 0100C003000000F0FF7F (24 channels): result 0x0` and reported SOURCE=WIFI. Full pin table given to the user (GND; S3 15/16/7 to WROOM 18/19/22 music I2S; S3 17 to WROOM 16 and S3 18 from WROOM 17 commands; S3 9/10/11 from WROOM 32/33/27 call mic I2S).
- The S3 is now on its UART-bridge USB port (1a86 USB_Single_Serial on /dev/ttyACM1), so its console (USB-Serial-JTAG) is not visible; opening the port still resets it. The WROOM-32 is on /dev/ttyUSB0 again.
- Seen twice: one `line buffer overflow on uart 2` on the WROOM-32 when the S3 restarts. Not investigated.
- Headset mSBC calls, bad uplink frames, after the rewiring: with the S3-delivered map 7.3%, 7.4%, 8.8%. Alternating within the S3's report interval: all channels 9.3%, 9.8%, 10.6%, 17.3%; map 7.2%, 6.0%. So loss is higher across the board than an hour earlier (all channels 4-6%, map 0.3-1.5%, one 4.5%), and the map now takes off roughly a third rather than most. What changed is not known; boards and headset were handled during rewiring and loss was position-sensitive before.

## 2026-12-27T11:04:08Z - Claude Fable 5.2 - User heard less static on the headset calls

- After the calls run with the S3-delivered channel map and the alternating off/on rounds, the user reported "There was less static." They did not say which calls they compared; my reading is the recent calls against the earlier all-scratchy ones. First by-ear sign that channel avoidance helps, in a session where the measured loss was 6-9% with the map and 9-17% without.

## 2026-12-27T11:09:34Z - Claude Fable 5.2 - Headset call loss stays at 5-7% with the map; S3 ruled out again

- After the user said "try it now" (asked to restore the earlier headset/board position; they did not say what they moved): S3-delivered map, mSBC calls 6.4%, 5.9%, 7.2% bad uplink frames.
- S3 held in reset over its UART bridge (RTS asserted, 0 bytes seen from it) while the WROOM-32 kept the map: 6.2%, 4.7%; S3 running again: 4.9%. So the S3 (its access point, scans, command traffic) is not what raised the loss.
- Still unexplained why the same map gave 0.3-1.5% earlier in the session. Not tested: Wi-Fi traffic load at the time (the map is built from signal strength, not from how busy a network is).

## 2026-12-27T11:23:26Z - Claude Fable 5.2 - Headset call loss is now the same on every third of the band

- User moved the headset; loss did not come down. With the S3 held in reset, calls confined by `AFH SET` to one third of the band each, two rounds, bad uplink frames: channels 0-25 6.6%, 3.7%; 26-52 7.6%, 7.4%; 53-78 6.7%, 4.6%. No controller trouble with 26/27-channel maps set between calls.
- Reading: at this time the loss does not depend on which channels are used, so what is left (about 4-7%) is not Wi-Fi on particular channels and no channel map will remove it. Earlier in the session there was a channel-dependent part that the map did remove (6-7% down to about 1%). Candidates for the channel-independent part, none tested: headset battery after hours of use, link margin, something on the WROOM-32 side. A kawa-as-headset control call would tell whether the board side is still at its earlier 0.4-0.9%.

## 2026-12-27T11:35:02Z - Claude Fable 5.2 - kawa control: board side still at 0.4-0.6% loss; two call starts timed out right after dropping kawa's Echo link

- With the headset switched off by the user, board to kawa mSBC calls (board ACL peripheral, kawa central), S3 held in reset: all channels 0.4%, 0.6%, 0.5%; Wi-Fi map 0.6% (about 2200 frames each). So the board side is as good as earlier today, and the channel-independent 4-7% seen with the LG HBS750 belongs to the headset end of that link (battery, its radio, or its position), not to the WROOM-32.
- Before those, two `HFP AUDIO START` to kawa timed out (no audio event for 10 s, `BTA_AG_SCO_OPEN_CL_ST: Ignoring event 5` at the following stop). Both came 2-10 s after I disconnected kawa's Echo link with bluetoothctl; the four starts a few minutes later all connected. Untested guess (mine): kawa's audio stack is busy re-routing after losing the Echo and does not answer the SCO request. Not the channel map and not the ACL role: both were the same in the starts that worked. `HFP AUDIO STOP` recovered the board each time (HEALTH OK RECOVERED).
- State left: board connected to kawa, no call up, S3 running and delivering its map, headset off.

## 2026-12-27T11:38:38Z - Claude Fable 5.2 - Rig cleanup: kawa's headset pairing removed, arisu Bluetooth off

- At the user's go-ahead: removed the LG HBS750 pairing from kawa; powered arisu's Bluetooth adapter off (it was off before the headset codec check). arisu still lists the LG HBS750 as a paired device; not removed. Headset call quality parked until the headset is recharged.

## 2026-12-27T11:56:20Z - GPT-6 - PR 5 duplex fixes checklist audit

- Audited all 41 checked items at 76d25d70 (commit time 2026-12-27T03:38:38-08:00). 30 verified, 5 partial and 6 incorrect. Code and checklist unchanged. Temporary report in /home/phil/pr5-audit.oGV0VB/report.md.
- Bluetooth 110/110, strict S3 31/31, all 17 sanitizer scripts and all three ESP-IDF 6.1 images passed. Extra host probes exposed reconnect, handoff, health and AFH ordering problems. Web npm ci failed under npm 11.19.1. No live hardware checks.

## 2026-12-27T12:01:38Z - GPT-6 - PR 5 duplex audit follow-up documents

- Added docs/PR5_DUPLEX_AUDIT_FIXES_SPEC.md and docs/PR5_DUPLEX_AUDIT_FIXES_TODO.md for F1–F12, with 51 open tasks and separate hardware follow-ups. The peer-only pause policy remains a proposal.
- Checked issue coverage, relative links, anchors, whitespace and shell syntax. Original review files and firmware unchanged. No hardware work.

## 2026-12-27T12:40:16Z - Claude Fable 5.2 - Audit F1-F3, F8, F11 fixed (e460dcc2)

- Working through `docs/PR5_DUPLEX_AUDIT_FIXES_TODO.md`. Done: F1, F2, F3, F8, F11 in `e460dcc2`. Open: F4-F7, F9, F10, F12, software-verification block, hardware H1-H5.
- F1: reconnect open is handed to the stack under `s_submit_lock` (also taken by `clear_reconnect_target` and `stop`) after a last check; attempt counted only then. Page timeout: one task at a time (`page_busy`), "applied" changes only on success, refusal recorded and retried at the next occasion (no timer).
- F2: cancelled open remembered until its DISCONNECTED (30 s cap); `bt_connection_manager_late_connected()` is asked first in `bt_events_handle_a2dp_connection`; CONNECT to the same peer refused meanwhile. `stopped` flag: nothing acted on between stop and start. Deinit now stops the reconnect logic before `bt_disconnect`.
- F3: CONNECTING that passes the binding check is forwarded to the manager. F8: expiry checks operation + due time stored at arm; work queue has a producer count, shutdown waits for it. F11: rejected CONNECT rolls back its own flag/address.
- Old code reproduction of F1 (new test on old sources): stack calls `dsOC`, short page timeout left on.
- Checks: host 110/110 targets, 36 new cases; changed tests clean under ASan/UBSan/TSan; sanitizer scripts 17/17; production + Unity device builds 0, sdkconfig unchanged. Nothing flashed; none of this is checked on hardware yet.
- Unity image: new manager functions must be added to `test/test_bluetooth/main/bt_manager_api_mock.c` or the link pulls in the production manager (duplicate symbols).

## 2026-12-27T15:55:25Z - Claude Opus 5.6 - Audit F6, F9, F10 fixed

- F9 `0a84e6ff`: one task at a time hands channel maps to the controller until it has the wanted one. F6 `39f59784`: `bt_duplex_change_health_if()` decides and changes health under the state lock. F10 `ded17bc3`: S3 web lockfile regenerated, Node 24 pinned (`web/.nvmrc`), CI job `web` added.
- Web tests fail on Node 26 (17 of 22); `verify_host.sh` picks the pinned Node through nvm.
- Checks: BT host 110/110, sanitizer scripts all passed, production + Unity builds 0, sdkconfig unchanged; S3 `verify_host.sh` rc 0 (31/31 x3, web 22/22). Nothing flashed.
- `test_platform_shim` failed once in a loaded parallel ctest run, then passed 3/3 alone and in the next full run; cause not looked into.
- Open: F4, F5, F7 (next, together), F12, software-verification block, hardware H1-H5.

## 2026-12-27T16:05:45Z - Claude Opus 5.6 - Audit F4, F5, F7 fixed; F12 traced

- `66b28703`: playback handoff has a 6 s deadline per request, follows the A2DP binding instead of the call's generation, and respects STOP. New `HANDOFF_FAILURES` in `HFP STATUS`. F7 uses the policy proposed in the spec: a peer's stop during HFP_FULL call setup is still undone after the call.
- Checks: host 110/110, sanitizer scripts 17/17, production and Unity builds 0, sdkconfig unchanged. CI for `6a20ade9` (F6, F9, F10) passed, web job included. Nothing flashed.
- F12: in the production ELF both accept calls go through the wrapper that forces peripheral, against finding 7 in the review checklist ("accepted as central"). Needs a hardware baseline before any change.
- Open: F12 decision, software-verification block, hardware H1-H5.

## 2026-12-27T16:58:00Z - Claude Opus 5.6 - PR #5 audit: software part finished, first hardware round with kawa

- User approved flashing the WROOM32. It runs 024c317c; the S3 was not reflashed.
- H5 (98a11d8e): after an HFP connection timeout with no report, a new request is allowed again after 10 s.
- F4 gap found on hardware (14145d9b): a call that timed out left the music paused; the command wrappers now tell the playback handoff.
- F12 (4022ac50, 024c317c): the after-the-fact central-role request is gone. The controller refused it (0x080b), Bluedroid never closed it and held every call on the first peer-opened link after a boot. A lone incoming link is now accepted as central; with another link up or a page running it stays peripheral. Bluedroid resets L2CA_SetDesireRole on every profile connect or disconnect, so that setting is useless at start-up.
- Loss with kawa: central 0-0.1%; as peripheral 0-1.2%, 23% once, and 100% in a bad state that ended when kawa's adapter was restarted. "Peripheral is fine" (0.4-0.6% earlier today) is therefore not dependable.
- Six calls with kawa: normal, short, back to back, STOP during and before a call all behave. SCAN during music no longer starves the stream.
- Verification of 024c317c in a clean clone and CI: all green (numbers in docs/PR5_DUPLEX_AUDIT_FIXES_TODO.md).
- Open: H1-H4 rest (headset, second peer), H5 downlink. Music may be refused after a reconnect: idle connected DRAM is 22-24.7 KB, the start limit 24 KB (user's earlier decision, not changed).
- Rig: closing a link from the board and with bluetoothctl at the same time can jam kawa for 31 s and longer; use one side only. kawa's adapter was restarted twice, the Echo was disconnected repeatedly (it reconnects by itself).

## 2026-12-27T17:32:02Z - Claude Opus 5.6 - Start limit for music lowered to 18 KB; SCAN still starves the stream

- User decision: bt_start_audio needs more than 18 KiB free DRAM (was 24). Kawa: music started after 6 of 6 reconnects, none refused; resumed after 4 of 4 calls. Lowest free heap 5.3 KB.
- Correction to the previous entry: SCAN during music does still starve the stream. 4 of 5 scans gave 266-423 feed holds, also straight after a boot, so the limit is not the cause. H4 stays open.
- Host 110/110, device build clean, sdkconfig unchanged. The WROOM32 runs this build.

## 2026-12-27T17:40:16Z - Claude Opus 5.6 - SCAN is refused while music or a call is running

- User decision (H4). Answer: ERR|SCAN|BUSY|AUDIO_ACTIVE. Also covers a call being set up and music still owed its restart after a call (bt_manager_hfp_audio_busy_locked). STOP first, then SCAN.
- The S3's scan button is not affected: ctrl.c disconnects the headset before it sends SCAN (read in the code, not run).
- Kawa: refused during music, call and right after a call; ran normally with the music stopped. Not covered: music starting while a scan is already running.
- Host 110/110, sanitizers 17/17, production and Unity builds clean, sdkconfig unchanged. The WROOM32 runs this build.
- The last scan found the LG HBS750 (00:18:6B:76:D7:1C), so it was switched on and discoverable then.

## 2026-12-27T17:47:32Z - Claude Opus 5.6 - HFP DISCONNECT works after the music is closed

- To move the board to another device while hands-free is up: DISCONNECT, then HFP DISCONNECT, then CONNECT. HFP DISCONNECT used to answer ESP_ERR_INVALID_STATE once A2DP was closed; it now uses the session's peer. Checked with kawa: link gone within 0.3 s.
- Lowest free heap seen today: 2,576 bytes (once, moment unknown). Watch MIN_FREE in later runs.
- Headset checks (H1, H2, H4) not started: the LG headset did not answer pages (0x04) after the switch.
- Host 110/110, 13 HFP sanitizer scripts, device build clean, sdkconfig unchanged. The WROOM32 runs this build.

## 2026-12-27T17:59:04Z - Claude Opus 5.6 - Headset checks H1 and H4 on 206edbd3

- LG HBS750, mSBC: 20 calls, music paused and came back once per call; STOP respected; no handoff failure. One call with a tone lost 0.4% uplink packets (earlier headset calls 9-17%).
- SCAN during music refused, stream undisturbed. H4 ticked.
- MIN_FREE dipped to 2,000 bytes once and could not be reproduced (5.3 KB floor over 14 calls after a restart, no leak).
- Waiting for the user: how the tones and the call sounded; H2 (loss of the headset during music).

## 2026-12-27T18:20:45Z - Claude Opus 5.6 - Choppy music on the headset: packet queue handling rewritten

- User heard: tone before the call choppy, call tone a little static, tone after the call solid.
- Never answer 0 from the A2DP data callback to slow the stack: Bluedroid adds the frames to pcm.counter and catches up in a burst, which kept the stream crackling until STOP/START. Low heap is now handled in __wrap_fixed_queue_enqueue (bt_a2dp_tx_shrink.c): move the packet to a right-sized buffer, then drop it if the heap is low. This replaces the wrap of btc_a2dp_source_audio_readbuf.
- Log lines changed: "A2DP packets dropped: free heap ..." / "A2DP sending again after N dropped packets" (were "feed held back" / "resumed after").
- Headset: 8 tones clean after 10 calls. Recovery after a real radio disturbance not yet seen on the board.
- MIN_FREE falls to 1.6-2.6 KB with calls in quick succession. Not explained.
- Host 111/111, sanitizers 17/17, production and Unity builds clean, sdkconfig unchanged. The WROOM32 runs this build.

## 2026-12-27T19:18:29Z - Claude Opus 5.6 - H2 on the headset not done yet; long clean run

- Three tries (3, 2 and 15 minutes of repeated tones on the LG HBS750, 9ae00497): the headset never disconnected, so nothing was learned about losing it. Music ran without congestion, failed allocation or dropped packet each time.
- For tests that need the user to act: run the tone in the background and end the turn, otherwise the instructions are only read afterwards.

## 2026-12-27T19:40:04Z - Claude Opus 5.6 - Loss of the peer tested with kawa; board now always central on links it opens

- kawa's Bluetooth cut with rfkill during music: 10 s cut recovers by itself on the 2nd try (2 of 2), 32 s cut uses up the 5 tries (about 33 s) and the board stops; a later CONNECT works. rfkill gives reason 0x15, not a supervision timeout.
- Bluedroid re-enables the role switch offer when a stream closes, so only the first link after a boot was sure to be central. Fixed with a wrapper around btsnd_hcic_create_conn: 5 of 5 central (before: 3 of 3 peripheral). Call after a reconnect: 0.8% loss.
- Host 111/111, sanitizers 17/17, production and Unity builds clean, sdkconfig unchanged. The WROOM32 runs this build and is connected to kawa.
- Open: H2 silent loss and headset, H3 second peer, H5 downlink.

## 2026-12-27T22:02:48Z - Claude Opus 5.6 - H5 downlink starvation done on hardware with kawa

- Temporary probe build paused the playback producer for 1.5 s in a call: one alert, counted silence, one recovery per starvation on mSBC and CVSD; the tone returned in kawa's recording. An unrelated DEGRADED state survived.
- Findings, not changed: a live source returning with nothing queued leaves short gaps for 4-5 s; one crossed connection at boot used up all five tries, a later CONNECT worked.
- Probe removed; the WROOM32 runs the normal build of d98bf99a again, connected to kawa with music.
- Open: H1 rare ordering, H2 silent loss and headset, H3 second peer.

## 2026-12-27T22:33:14Z - Claude Opus 5.6 - H3 with a second device: three faults fixed

- CONNECT to another device during reconnect tries was accepted and lost; it now replaces the tries (3 of 3 on the board).
- A device taking over could lose its hands-free link in the board's session; the link is now remembered and handed over.
- F12 regression: arisu (Realtek) could not connect to an idle board, its link is dead when the board takes the central role. The board learns this after one dead link, until restart.
- The logged ACL role was Bluedroid's wish, not the fact; corrected for accepted links.
- Second device joining and leaving does not disturb kawa's music or call.
- Host 111/111, sanitizers 17/17, production and Unity builds clean, sdkconfig unchanged. The WROOM32 runs this build, connected to kawa. arisu's Bluetooth is off again.
- Open: missed pages during takeover (2 of 5), connect while an old link is still closing, H1 rare ordering, H2 silent loss and headset.

## 2026-12-27T22:43:03Z - Claude Opus 5.6 - Connects wait for another device's closing link, or answer busy

- An open waits up to 35 s for another device's link to go, without using up a try. CONNECT answers ERR|CONNECT|BUSY|OTHER_DEVICE while another device's hands-free link is up or another device is connecting (HFP DISCONNECT closes it).
- Checked with kawa: busy answer, and a 0.5 s wait instead of "Conn Limit Exceeded". The 31 s close was only tested on the host.
- Host 111/111, sanitizers 17/17, production and Unity builds clean, sdkconfig unchanged. The WROOM32 runs this build, connected to kawa with music.
- Open: missed pages during takeover, H1 rare ordering, H2 silent loss and headset.

## 2026-12-27T23:07:04Z - Claude Opus 5.6 - Missed takeovers explained, one cause fixed

- A retry that fell due while another device's incoming link was being set up (0.25 s) broke that link. Attempts now wait for it, at most 10 s. The wait is shown by host tests only; no board run hit that moment.
- 24 takeovers with the fix: 22 in, with music and hands-free. One page went unheard (the board pages itself for 2.6 s and else listens 11 ms every 1.28 s), one hit the known dead link after closing from both ends.
- Host 111/111, sanitizers 17/17, production and Unity builds clean, sdkconfig unchanged. The WROOM32 runs this build, connected to kawa. arisu's Bluetooth is off again.
- Open: H1 rare ordering, H2 silent loss and headset.

## 2026-12-28T04:43:15Z - Claude Opus 5.6 - Headset out of range: two faults found and fixed

- First silent loss captured (0x08) with the LG headset. The automatic tries never reached it: it answers after 2.8-3.7 s, they paged 2.56 s. Tries 2, 4 and 5 now page 5.12 s.
- A link lost to range was mistaken for a peer that cannot stand the central role; 0x08 no longer counts.
- Host 111/111, sanitizers 17/17, production and Unity builds clean, sdkconfig unchanged. The WROOM32 runs this build, connected to the headset.
- Open: a second range loss to confirm the automatic reconnect, then a call (H2). H1 rare ordering.

## 2026-12-28T04:55:46Z - Claude Opus 5.6 - Board stuck in "connecting" after a range loss, fixed

- Second range loss with the LG headset: board and headset paged each other, the failure of the board's page was applied by Bluedroid to the headset's good link, and the board hung in "connecting" for over six minutes. The failure is now dropped when the peer's link is up.
- Provoked with kawa: 4 of 4 links kept, 3 with music at once, one dead link ended by itself after 30 s.
- User: the tone was clean until the link dropped.
- Host 111/111, production and Unity builds clean, sdkconfig unchanged. The WROOM32 runs this build.
- Open: a third range loss to confirm the automatic reconnect, then a call (H2). H1 rare ordering.

## 2026-12-28T04:58:42Z - Claude Opus 5.6 - H2 done: headset recovers from a range loss, call after it clean

- Third range loss (0x08) with the LG headset, build 0ac88185: music back by itself after 9.7 s, no dropped packets in the tone after it, mSBC call with 0.5% bad packets, music resumed after the call. H2 ticked.
- Not exercised: a long try reaching the headset, and both sides calling at once with the headset (kawa only).
- Open: H1 rare ordering, the H3 items.

## 2026-12-28T05:10:42Z - Claude Opus 5.6 - H3 Reconnect done: boot races and the five tries

- Seven restarts with kawa and/or arisu connecting in during boot: no hang; once kawa and the board called each other and the link was kept with music. If arisu calls in first and gives up, the board goes back to trying kawa.
- Five tries now take 40.7 s (pages 2.56/5.12/2.56/5.12/5.12 s, 4 s apart), no sixth, manual CONNECT works afterwards.
- H3 Reconnect ticked. arisu's Bluetooth is off again; the board is connected to kawa.
- Open: H1 rare ordering, H3 roles (0x05 never seen), H3 profileless ACL (31 s close on the board).

## 2026-12-28T05:14:59Z - Claude Opus 5.6 - User: headset sounded fine after the range loss

- Asked about the tone after the return, the call tone and the last tone of the third walk (build 0ac88185), the user answered "It sounded fine".
