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
