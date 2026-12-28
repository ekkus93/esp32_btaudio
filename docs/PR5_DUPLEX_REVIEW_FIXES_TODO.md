# PR #5 — Duplex audio review fixes TODO

[Fix specification](PR5_DUPLEX_REVIEW_FIXES_SPEC.md) · [PR #5](https://github.com/ekkus93/esp32_btaudio/pull/5) · Reviewed head `b251691a`

**Status** — Open. The review used temporary probes. Check off each item only after implementing or verifying it in the repository.

Start with R1 to restore the device-test build. Address R2 and R3 next. Implement R6 alongside R3 so both use the same scheduler and state owner. R4, R5 and R7 can proceed independently. Record hardware results separately from host and compile-only results.

## R1 — Restore the Bluetooth device-test build · High

[Build requirements](PR5_DUPLEX_REVIEW_FIXES_SPEC.md#r1)

- [x] Reproduce the missing `oi_codec_sbc.h` error in a clean `esp_bt_audio_source/test/test_bluetooth` build with `CONFIG_APP_NO_BLOBS=y`.
- [x] Align the guards in `bt_manager/CMakeLists.txt`, `bt_hfp_msbc.c` and `include/bt_hfp_downlink.h`. Ensure the configuration is visible before evaluating the guards. Select the codec stand-in and downlink stubs for the mock image.
- [x] Exclude the real `bt_hfp_downlink.c` sender and `bt_hfp_sco_raw.c` implementation from that image. Check for unresolved HFP buffer, BTM, BTU and OSI symbols at link time.
- [x] Add `bt_connection_manager_note_acl_connected()` and `bt_connection_manager_note_acl_disconnected()` to `test/test_bluetooth/main/bt_manager_api_mock.c`. Confirm the linker no longer brings in duplicate production connection-manager definitions.
- [x] Add a clean, compile-only Unity image build to [ci-device-build.yml](../.github/workflows/ci-device-build.yml). Check that both the test and production binaries exist. Preserve production configuration checks.

Evidence (local, ESP-IDF 6.1): before the change a clean `idf.py -B <scratch> build` in `test/test_bluetooth` stopped at `bt_hfp_msbc.c:39: fatal error: oi_codec_sbc.h`. A new `bt_real_stack.h` defines `BT_MANAGER_REAL_STACK` (chip build with `CONFIG_BT_ENABLED` and without `CONFIG_APP_NO_BLOBS`), the condition `CMakeLists.txt` already used for the private include directories and the `--wrap` link option. `bt_hfp_msbc.c`, `bt_hfp_downlink.c/.h`, `bt_hfp_sco_raw.c/.h`, `bt_link_role.c/.h` and `bt_acl_accept_role.c` now use it; the selection is made in the sources, the file list is unchanged. After the guards the link failed with the duplicate connection-manager definitions; with the two mocks it produces `esp_bt_audio_source_test_bluetooth.bin`. The production build is clean, `sdkconfig` is unchanged by `idf.py reconfigure`, and its map still contains `OI_CODEC_SBC_DecodeFrame`, `bt_hfp_sco_raw_send`, `bt_hfp_downlink_set_enabled` and `__wrap_btsnd_hcic_accept_conn`; CI now checks those four symbols and builds the Unity image. The CI run itself is still to be confirmed (see Software verification). Note: building the Unity image rewrites its tracked, stale `test/test_bluetooth/sdkconfig`; that file was restored and left as it was.

## R2 — Restore A2DP after a short call · High

[Handoff rules](PR5_DUPLEX_REVIEW_FIXES_SPEC.md#r2)

- [x] Extend `test_bt_duplex_policy.c` with a media-control spy that records START and SUSPEND requests and can inject immediate errors and delayed acknowledgements.
- [x] Reproduce STARTED → HFP_FULL → suspend requested → SCO disconnected → SUSPEND received. Assert exactly one restart, issued after SUSPEND.
- [x] In `bt_hfp_manager_fd16.c`, track outstanding requests and the obligation to restart the locally suspended stream. Keep it until completion, cancellation or loss of the relevant binding.
- [x] Route media-control acknowledgements through `bt_events_a2dp.c`. Handle rejected requests, failed acknowledgements and missing completion without wedging the cached policy or repeatedly submitting commands.
- [x] Cover suspend before SCO disconnect, mode change while pending, duplicate events, independent pause, peer replacement and failed START. Assert single-reader ownership and no restart for the wrong stream.

Evidence (host only; hardware check still open below): the handoff in `bt_hfp_manager_fd16.c` is now a four-state record of what is owed to the stream (idle, suspend sent, suspended by us, start sent) that survives SCO teardown and is dropped when the A2DP binding or the session ends. It runs on every policy evaluation, before the unchanged-input shortcut. `ESP_A2D_MEDIA_CTRL_ACK_EVT` is routed from `bt_events_a2dp.c`; a failed or busy answer releases the one outstanding request. Each obligation gets at most 3 requests, failures are counted in `a2dp_handoff_failures_lifetime` and logged, and the HFP reader stays off while A2DP streams or a start is on its way. 14 new cases in `test_bt_duplex_policy.c` (28 total) and one routing case in `test_bt_manager_connection_pairing_events.c`. Run against the old logic, `test_handoff_short_call_restarts_after_the_late_suspend` fails with requests `P` instead of `PS` (suspend, no restart). Host suite 103/103, sanitizer scripts pass, production and Unity images build, `sdkconfig` unchanged. Limit: a retry is triggered by the next event or answer, there is no timer; an accepted start that never produces a STARTED event waits until the binding ends.

## R3 — Cancel deferred work on disconnect · High

[Cancellation and ownership rules](PR5_DUPLEX_REVIEW_FIXES_SPEC.md#r3)

- [x] Make the deferred logic in `bt_connection_manager.c` testable with a fake clock, one-shot timer, work queue and stack. Keep expiry and work execution separately controllable. Register the test in the Bluetooth host CMake suite.
- [x] Reproduce a failed first takeover attempt followed by `DISCONNECT` during the 1.5 s wait. Advance time and assert the candidate received exactly one page in total.
- [x] Serialize timer, GAP, A2DP and command-side transitions. Capture the round, operation kind and target at scheduling time. Keep the timer callback nonblocking and define a visible recovery path for queue failure.
- [x] Invalidate both retry types on target clear and teardown. Clear saved takeover state, restore the page timeout and reject stale work immediately before opening a connection.
- [x] Test cancellation before expiry, after expiry while queued, during an open and across deinit/reinit. Inject an old expiration after a new target is selected. Verify zero stale pages and a successful subsequent explicit connection.

Evidence (host only; hardware check still open below): the reconnect logic in `bt_connection_manager.c` is one state machine for device and host builds; the old host-only inline path is gone. Its state belongs to one lock, taken by the A2DP and GAP callbacks, the deferred work and the command path, and never held across a stack call. Every wait and open is an operation whose id, round, kind and target are fixed when it is scheduled. The timer callback only queues work on the Bluetooth work task (`bt_app_work_post_token`, no wait, no allocation); the work acts only if its operation is still current, in the current round, waiting and due. A full queue is logged, counted and the expiry delivered again after 250 ms. `bt_connection_manager_clear_reconnect_target()` and the new `bt_connection_manager_stop()` (called from `bt_manager_deinit()`) invalidate everything, clear the takeover candidate, restore the page timeout, and close an open that is in flight or being submitted. Tests: `test_bt_reconnect_deferred.c` (12 R3 cases) on `mocks/fake_reconnect_sched.c`, where expiry and work execution are separate steps. The old logic cannot run on this fake (it had no deferred path on the host), so the reproduction is by mutation: with the invalidation removed from the explicit disconnect, 6 of the R3 cases fail, the reviewed one among them; with the identity and due-time checks removed, the old-expiry case fails. Not covered on the host: the GAP ACL events reach the manager through code that only exists in device builds.

## R4 — Detect playback starvation in HFP · Medium

[Frame accounting and thresholds](PR5_DUPLEX_REVIEW_FIXES_SPEC.md#r4)

- [x] Add a host integration test linking the real `audio_processor_read.c`, playback ring, converter and `hfp_downlink.c`. Start with both rings empty. A synthetic reader returning an error misses the original failure.
- [x] Expose actual PCM availability to the HFP pump while retaining the full-size A2DP read contract. Preserve pacing, frame alignment and bounded source pulls.
- [x] Track source padding through partial reads and conversion. Prevent double-counting skipped slots and distinguish valid silent PCM from starvation.
- [x] Assert 20 empty CVSD frames yield 2,400 padding bytes and 20 empty mSBC frames yield 4,800 PCM padding bytes. Check partial and full frame counts and the `STATS_DL5` output.
- [x] Verify no alert at 19 underruns, one alert at 20, no recovery at 132 clean frames and one recovery at 133. Test session stop, restart, stale generations, mute and unrelated health faults.

Evidence (host only; hardware check still open below): new `audio_processor_read_available()` is the same read as `audio_processor_read()` (same ring, reader gate and volume) but also reports how many leading bytes the ring supplied, in whole stereo frames; `audio_processor_read()` and the A2DP callback are unchanged. The HFP sender passes it to `hfp_downlink_pump()`, which queues only the supplied audio and stops pulling when the source is dry; the shortfall is padded and counted where the SCO frame is assembled, so each missing byte is counted once. Nothing looks at sample values. `test_hfp_downlink_starvation.c` (17 cases) links the real read path, playback ring, converter, downlink and duplex state: 20 empty CVSD frames give 20 silent frames, 2,400 padding bytes, no full frames, one alert (none at 19); mSBC gives 4,800; the `STATS_DL5` text is checked. Also covered: partial reads and frame alignment, zero-valued and muted playback counted as audio, recovery at 133 clean frames and not at 132, skipped slots, stop and restart, stale generations, unrelated degraded and faulted health. With the pump put back on the padded read, 10 of the 17 fail, the two empty-ring cases with "Expected 19 Was 0". Host suite 106/106, the new test passes under ASan and UBSan, production and Unity images build, `sdkconfig` unchanged. Two limits: the test's per-frame step repeats what the device's sender task does, because that task needs the Bluetooth stack; and to make the health mapping and the `STATS_DL5` text testable they moved into `bt_hfp_downlink_alert.c` and `hfp_downlink_format_underrun_stats()`, unchanged in behaviour. One deliberate choice: the silence returned while the ring is drained ahead of a beep counts as audio, not starvation.

## R5 — Reset sniff policy on link loss · Medium

[ACL lifecycle rules](PR5_DUPLEX_REVIEW_FIXES_SPEC.md#r5)

- [x] Introduce a host spy for Bluedroid policy calls that exercises the real reason tracking in `bt_link_role.c`.
- [x] Drive STARTED → abrupt ACL loss → same-MAC reconnect → STARTED without a SUSPEND. Assert two sniff-disable calls across the two ACLs.
- [x] Route matching ACL teardown from `bt_events_gap.c` to the policy cache. Clear the relevant reason when only A2DP or HFP disconnects and the ACL remains live.
- [x] Test duplicate STARTED, both orders of overlapping A2DP/HFP stops, unrelated ACL loss and a stale terminal event. Verify sniff is enabled only after the final active reason clears on a live link.

Evidence (host only; hardware check still open below): the reason tracking moved out of `bt_link_role.c`, which only builds with the real stack, into `bt_link_sniff.c`, which every build compiles; `bt_link_role.c` keeps the one Bluedroid policy call. The remembered reasons now belong to one ACL: `bt_events_gap.c` voids them on ACL up and ACL down for the matching address (its ACL routing is now compiled for the host too). A2DP and HFP profile disconnects give their reason back, so a profile that closes on a live ACL no longer leaves sniff blocked. A stop for a link that is not the tracked one is ignored; before, it replaced the tracked link and left its policy blocked. `test_bt_link_sniff.c` (14 cases) puts a spy where the policy call is and drives the production A2DP and GAP callbacks: STARTED, ACL loss with no SUSPEND, same-MAC reconnect, STARTED gives two sniff-disable calls; duplicate STARTED gives one; both orders of overlapping stops enable sniff only after the last reason; unrelated ACL events, another device's stop, a failed ACL attempt and late stops change nothing. With the ACL reset removed, 3 cases fail, the reviewed one among them. Host suite 107/107, sanitizer scripts pass, production and Unity images build, `sdkconfig` unchanged. Limit: the HFP event callback exists only in device builds, so the HFP reason enters the test through the same tracker call that callback makes, not through the callback. The R3 gap noted above is closed by this change: `test_bt_reconnect_routing.c` now also sends an ACL event through the GAP callback into the real connection manager.

## R6 — Bound retries without losing takeover opportunities · Medium

[Retry decisions](PR5_DUPLEX_REVIEW_FIXES_SPEC.md#r6) · Uses the R3 scheduler

- [x] Separate scheduled work, submitted opens and completion in `bt_connection_manager.c`. Count submissions once and preserve the original budget across takeover.
- [x] Inject an immediate open failure with no subsequent disconnect callback. Verify another timer is armed. Mix immediate and asynchronous failures and assert exactly five ordinary submissions and no sixth.
- [x] After four failures, schedule the fifth page and deliver another peer's ACL before expiry. Assert four old-peer submissions in total. Repeat with the original peer's ACL as a control.
- [x] Exercise an ACL arriving during an active open, two failed candidate attempts, and resumption of the original round. Include immediate failure on the second candidate attempt and candidate expiry after link loss.
- [x] Exercise the production A2DP event handler as well as direct state-machine calls. Verify a successful connection resets the round, terminal events cannot consume the budget twice and cancellation restores the page timeout.

Evidence (host only; hardware check still open below): implemented with R3 in the same state machine. A submission is counted when the open is actually submitted, once, whatever the stack answers; scheduling or cancelling a wait counts nothing, so the headset's remaining attempts survive a takeover without being saved and restored. A synchronous open failure goes through the same decision as an asynchronous one and arms the next wait on the timer. Tests: 10 R6 cases in `test_bt_reconnect_deferred.c` covering every row of the spec table, and `test_bt_reconnect_routing.c` (3 cases), which sends events through `bt_events_a2dp_callback()` into the real manager. That test also records how the production handler feeds the manager: only CONNECTED and DISCONNECTED are passed on, and the DISCONNECTED of a failed open gets through because Bluedroid reports CONNECTING first (`btc_av.c`), which creates the binding. With the count moved back to scheduling time, 6 of the R6 cases fail. The two existing connection-manager suites (27 cases) now run on the same fake and pass. Host suite 105/105, sanitizer scripts pass, production and Unity images build, `sdkconfig` unchanged. Known limit, unchanged from before: a DISCONNECTED carries an address the stack does not always get right, so the end of an open is recognised by state, not by address.

## R7 — Correct the S3 microphone timeout · Medium

[Timeout contract](PR5_DUPLEX_REVIEW_FIXES_SPEC.md#r7)

- [x] In `esp_i2s_source/components/mic_in/mic_in.c`, pass `MIC_IN_READ_TIMEOUT_MS` directly to `i2s_channel_read()`. Keep FreeRTOS wait and delay conversions intact.
- [x] Capture the driver argument in a focused test at 100 Hz and 1,000 Hz. Expect 200 in each case without changing the tracked tick rate.
- [x] Simulate absent clocks, resumed samples and stop during a pending read. Verify timeout counting, state recovery and bounded shutdown.

Evidence (host only; hardware check still open below): `mic_in.c` passes `MIC_IN_READ_TIMEOUT_MS` to `i2s_channel_read()`; the semaphore wait in `mic_in_stop()` and the error back-off delay keep their tick conversions. `test_mic_in.c` is built twice, as `test_mic_in_100hz` and `test_mic_in_1000hz` (the tick rate is a compile definition of the test targets; the tracked `sdkconfig` is untouched). The reader runs as a real thread and blocks in a driver mock that takes milliseconds, as the driver does, with mock time running ten times fast. Six cases each: the driver gets 200 at both rates; no clock gives `WAITING_FOR_CLOCK`, one counted timeout per read and reads a timeout apart; samples restore `RUNNING` and a lost clock is seen again; a stop during a pending read returns well inside its 2 s and waits with the 2 s tick value; a read that never returns makes the stop give up after 2 s with everything left in place; a restart begins with fresh counters. With the old argument the 100 Hz build fails two cases ("Expected 200 Was 20") and the 1 kHz build passes, which is why the bug went unseen. Strict S3 suite 30/30, also under ASan and UBSan; 50 repeat runs of the new tests without a failure; `esp_i2s_source` builds.

## Software verification

Run each block from the repository root in a fresh shell. Use a clean checkout or disposable build directory for the device builds. Record the tested revision and any failures. The commands below do not flash hardware.

- [x] Run the full Bluetooth host suite, including the new regression targets, and the strict S3 suite.

```bash
set -e
. .venv/bin/activate
host=esp_bt_audio_source/test/host_test
cmake -S "$host" -B "$host/build_host_tests"
cmake --build "$host/build_host_tests" --parallel "$(nproc)"
ctest --test-dir "$host/build_host_tests" --output-on-failure
(cd esp_i2s_source && ./tools/run_host_tests.sh --strict)
```

- [x] Run the existing Bluetooth and HFP sanitizer scripts.

```bash
set -e
. .venv/bin/activate
cd esp_bt_audio_source
for script in tools/run_bt_*_test.sh tools/run_hfp_*_test.sh
do
    bash "$script"
done
```

- [x] Build the Bluetooth Unity image and both production images under ESP-IDF 6.1. Inspect any configuration changes and confirm the production Bluetooth configuration stays unchanged.

```bash
. "$HOME/.espressif/tools/activate_idf_v6.1.sh"
set -e
(cd esp_bt_audio_source/test/test_bluetooth && idf.py build)
test -s esp_bt_audio_source/test/test_bluetooth/build/esp_bt_audio_source_test_bluetooth.bin
(cd esp_bt_audio_source && idf.py reconfigure && idf.py build)
test -s esp_bt_audio_source/build/esp_bt_audio_source.bin
git diff --exit-code -- esp_bt_audio_source/sdkconfig
(cd esp_i2s_source && idf.py build)
test -s esp_i2s_source/build/esp_i2s_source.bin
```

- [x] Confirm the CI logs show the new mock image build and the existing production and host checks. Record results against the same revision.

Results for the three ticked blocks, all at revision `263541e6`, run as written above on a fresh local clone (no build directories carried over), nothing flashed:

- Host suites: Bluetooth 107 of 107 passed, strict S3 30 of 30 passed.
- Sanitizer scripts: all 17 exited 0.
- Builds: the Unity image, the production Bluetooth image and the S3 image all built; `git diff --exit-code -- esp_bt_audio_source/sdkconfig` was clean after `idf.py reconfigure`. The production map contains the stack-only symbols CI now checks, and the new ones from R3 to R5.
- Configuration change seen: building the Unity image rewrites its own tracked `esp_bt_audio_source/test/test_bluetooth/sdkconfig` (about 1,000 lines; the tracked copy was generated by an older ESP-IDF). No Bluetooth or `APP_NO_BLOBS` option changes in it. That was so before this work; the rewritten file is not committed.

CI at `b78dd751` (pushed 2026-12-26), item left open because one pull-request job is red:

- Device build: passed on the pull request, including the new step "Build the Bluetooth Unity image (mock stack, no flash)" and the boundary check.
- S3 job (host tests and device build): passed.
- Bluetooth host tests: the push run passed (full host graph and every sanitizer step). The pull-request run of the same revision failed in its first gate, the strict flake8 check on Python files that differ from `master`: `esp_bt_audio_source/tools/run_unity.py`, `flash_and_verify_spiffs.py`, `idf_env.py` and `tools/run_all_tests.py`, 37 style findings. None of these files was touched by the review fixes, and the same job was already red at `b251691a`, when the pull request was opened. The steps after the gate did not run in that job. Cleared afterwards in `run_unity.py`, `flash_and_verify_spiffs.py` and `tools/rat/host.py` with no behaviour change (syntax trees compared). At `c96a8d56` the pull-request runs of the Bluetooth host tests, the device build and the S3 job all pass; only the BBGW job is still red, in setup.
- "BBGW I2S Source CI": failed before and after, in setup (Python 3.9 is not available on the runner image). Unrelated to this work.

## Hardware verification

Obtain explicit confirmation before flashing either board or writing to the WROOM-32 serial port. Record the firmware revision, peer model, negotiated codec and observed results. Leave unrun checks open.

- [x] **R2** — With a physical headset, end an HFP_FULL call during the A2DP handoff and again after suspension. Verify playback resumes once. Repeat with an independently paused stream and verify it stays paused.
- [x] **R3 / R6** — Use two peers to exercise takeover, explicit disconnect during retry, five failed pages and a new successful connection. Capture target addresses and timestamps.
- [x] **R4** — Starve and restore the playback source during a call. Compare captured audio, downlink counters and health transitions. Record CVSD and mSBC results separately where supported.
- [x] **R5** — Drop the streaming ACL abruptly, reconnect the same headset and start streaming again. Observe the new policy call and verify a second peer connecting and leaving does not drop the stream.
- [x] **R7** — On the S3, use `MIC START`, `MIC STATUS` and `MIC STOP` with the clock absent and restored. Check for roughly 200 ms between idle read timeouts, valid samples after recovery and shutdown within 2 s.

### Hardware results, 2026-12-26

Firmware `v0.3.0-572-gb78dd751` on the WROOM-32 (`A0:B7:65:2B:E6:5E`) and the same revision on the S3. Peers were two laptops, not headsets: kawa (`98:5F:41:11:AB:74`, BlueZ/PipeWire, A2DP sink and hands-free) and arisu (`E8:FB:1C:25:E4:C2`, BlueZ). Times are seconds in the serial capture. No crash or panic in any capture.

- **R2: run later the same day with an LG HBS750, passed (see "R2 with a physical headset" below).** Earlier note: it asks for a physical headset. Kawa cannot stand in: after a call it leaves A2DP suspended and never resumes, so "playback resumes once" cannot be observed with it.
- **R3 / R6: pass, with laptops as the two peers.**
  - Five failed pages: kawa's radio off, pages to `98:5F:41:11:AB:74` failed at 485.81, 492.39, 499.03, 505.60 and 512.23 (4 s wait plus a 2.6 s page each). Attempts logged 1/5 to 5/5. No sixth in the 45 s that followed.
  - New successful connection after that: `CONNECT` at 571.64, connected 576.50, stream started 576.80. An earlier loss recovered on attempt 2.
  - Takeover: arisu turned away at 649.69 while kawa was streaming; kawa left at 651.35; "Connecting to the device that was turned away earlier" at 651.45; connected to `e8:fb:1c:25:e4:c2` at 652.35.
  - Explicit disconnect during the takeover retry: kawa left at 836.37, the takeover open to arisu was submitted at 836.47 and failed at 840.98, which starts the 1.5 s retry wait. `DISCONNECT` was sent at 840.98 and answered at 841.03. No further page or open followed; the leftover link to arisu was closed at 845.04. The reviewed fault was a second page about 1.5 s after the failure.
- **R4: pass on both codecs.** In a call with no playback source every frame was counted silent (mSBC 240 padding bytes a frame, CVSD 120) and the alert was active. A 10 s beep as the playback source: health went OK 1.06 s (mSBC) and 1.05 s (CVSD) after it began and DEGRADED again when it ended; 1,335 and 1,334 full frames were counted for the 10 s (133 a second); kawa recorded the tone at 261.5 Hz and 261.6 Hz. The CVSD recording has no gap; the mSBC one has one 84 ms gap, of the kind traced earlier to kawa's receive side. With the synth as source, which supplies zero-valued samples, frames counted as full and the alert cleared: silence that the source supplies is not starvation.
- **R5: pass, with two limits.** The stream to kawa was lost twice by taking kawa's radio down. Each new link got its own "sniff mode blocked" call (434.44, 576.80), and the late stop event of the old link caused no policy call. Arisu then connected and left twice (590.09 to 595.85) and the stream to kawa stayed up, with no sniff request on its link. Limits: both losses were announced by kawa (HCI reason 0x15), so the ACL-down event came before the A2DP stop; a loss found only by supervision timeout could not be produced from kawa. And the peer was a laptop.
- **R7: pass.** With no clock, `TIMEOUTS` grew by 5.0 a second over 100 s (200 ms apart; the old argument gave 50 a second). With the WROOM-32's call up the state went `RUNNING` at 16,000 samples a second and a 1 kHz tone from kawa read 993 to 995 Hz at 100% tone share. Clock removed: `WAITING_FOR_CLOCK`; restored: `RUNNING`. `MIC STOP` took 0.20 s with a read pending and 0.05 s while running.

Found on the way, none fixed here:

1. **A call with nothing to play was DEGRADED. Fixed afterwards.** Cause: with nothing driving the I2S data line the frame-phase detector never locks, the I2S source returned 0 bytes, and the engine takes 0 bytes from a running I2S to mean "data is on its way" and writes nothing. The ring stayed empty (`ENGINE_WRITES=0` since boot, 5,471 A2DP underruns in 17 s), so R4 rightly counted every call frame as starved. The source now returns zero samples for the frames the clock delivered (`i2s_frame_extract_or_silence`, 5 host tests). On the board: the engine writes 176.5 kB/s with no underruns; a call with no source sent 5,221 full frames with no underrun and health OK; a beep in that call kept the alert clear. Real starvation is still reported (the R4 host tests are unchanged and pass).
2. **HFP could stick in CONNECTING. Fixed afterwards, host-tested only.** The capture shows the order: `HFP CONNECT` at 129.22, the 10 s SLC watchdog at 139.25 ("HFP SLC operation timed out"), the ACL drop at 140.00. Once an operation had timed out, every later stack report for that peer was discarded as stale and every new request was refused, so the stack's own "disconnected" never landed. Now a report for the same peer and session is applied after a timeout, and a settled state (connected or disconnected) closes the operation so the next request is accepted. 4 new host tests; 3 of them fail on the old code. Not reproduced on the board: the slow connect did not recur in 7 tries, so it is not shown that the stack sent a report in the original case. If it sends none, the state still waits; dropping the link is the way out.
3. **Heap margin: not a takeover problem, and mitigated afterwards.** The failing 4,112-byte allocation is the A2DP source's media packet buffer (`btc_media_aa_prep_sbc_2_send`, resolved from the caller address). The stack takes one such buffer per outgoing packet and lets 27 queue (111 KB); this heap has about 27 KB free while streaming. Whenever the link cannot send for a moment the queue eats the heap. Measured with free memory sampled about three times a second:
   - Before: on an ordinary connect to kawa, free DRAM fell from 35 KB to 5.4 KB, the lowest since boot was 1,040 bytes, and an allocation failed 0.2 s after the HFP link came up. A second failure followed as kawa's link dropped (8.9 KB free).
   - The limits are fixed in ESP-IDF (`MAX_OUTPUT_A2DP_SRC_FRAME_QUEUE_SZ`, `BTC_MEDIA_AA_BUF_SIZE`, no override). The app's A2DP data callback now returns no audio while free heap is under 12 KB, which makes the stack queue nothing for that read; the audio for that moment is dropped. 4 host tests.
   - After, three runs of the same sequence: lowest free heap since boot 9,356, 16,660 and 19,240 bytes, no allocation failure. The hold engaged once (as kawa's link dropped, at 9,360 bytes free) and not at all in the other two, so how deep the dip goes varies from run to run and one "before" run is a thin baseline.
   - The automatic A2DP start refused below 32,768 bytes free, while free DRAM with a peer connected and not streaming is only about 38 KB, so a leftover of a few KB tripped it (seen once: 32,604). The limit is now 24 KiB. Starts work on the board; the refused start after a takeover was not reproduced, because arisu did not accept the board's connection in the run on this build.
   - A manual `START` after a refused automatic start reported started while the stream stayed stopped. Fixed afterwards, see finding 5.
4. **A2DP could stick in CONNECTING. Fixed afterwards (`eeb2e36b`).** The board asks for the ACL central role at A2DP connect and at the HFP service level connection. kawa, while also central to the Echo, never answers. The link carries nothing while the request is open, so A2DP stayed in CONNECTING when kawa connected in, the start was refused when the board connected out, and the controller dropped the link 30.6 to 30.7 s after it came up (reason 0x22 or 0x24). Each reconnect repeated it.
   - A peer that lets the request die with the link (open 20 s or more) is now not asked again until reboot (`bt_link_central.c`, `test_bt_link_central`, 11 cases). Peers that accept or refuse quickly are asked as before.
   - On hardware, Echo connected to kawa: the first link was lost once at 30.6 s and kawa was marked; the reconnect streamed and held over 90 s. Board `DISCONNECT` then kawa connecting in reached A2DP CONNECTED and streaming within 8 s (was stuck in CONNECTING).
   - Limits: the first link to such a peer is still lost once per boot. Its links stay ACL peripheral, where call audio was poor in earlier measurements; a call in that state was not tested. Not tested with arisu.
   - Seen during this work and fixed afterwards: after a board `DISCONNECT`, status showed `A2DP_PROFILE=DISCONNECTED` with `A2DP_AUDIO=STARTED`. The stack closes the profile without an audio stop event when the disconnect follows the suspend request directly, and the session record outlives the A2DP profile. The state model now stops A2DP audio when the profile reaches DISCONNECTED (two host cases; on hardware the status reads STOPPED and a reconnect streams again).
5. **Music did not restart after a call. Fixed afterwards.** Three separate causes, found with kawa as the peer:
   - `bt_start_audio` required a 16 KiB contiguous free block. The first call leaves the largest block at 12.8 to 13.8 KiB until reboot (21.5 KiB before it; total free DRAM returns to about 27 KiB), so every later start was refused for low memory. Nothing in the start needs 16 KiB in one piece; the requirement is now room for two media packet buffers (8,224 bytes).
   - A start that was refused left the "playing" mark set, so the next `START` answered `OK|START|STARTED` and did nothing (the item left open under finding 3). The mark is now cleared when the start is not made.
   - kawa suspends the stream itself as soon as the call audio starts connecting, sometimes before the board's own suspend. The handoff then owed nothing and did not restart the stream after the call. A peer stop that arrives while an HFP_FULL call's audio is connecting now counts as the call's suspend. A peer stop with no call audio on the way, during an established call, or outside HFP_FULL is still left alone (four new cases in `test_bt_duplex_policy`, 32 total).
   - On hardware: four calls in a row in HFP_FULL, music resumed by itself after each (first call: peer suspended first; the other three: board's suspend first). Manual `START` after a call with a 13.3 KiB largest block started the stream.
   - What split the block, found and fixed afterwards: the HFP downlink sender task `hfp_dl_tx` was created at the first call and never deleted, so its 4,096-byte stack sat in the middle of the heap's big free block. It is now created during `bt_manager_init`, before the controller and Bluedroid allocate. On hardware the largest free block while streaming was 16,384 bytes before the first call and after each of three calls (it fell to 12.3 to 14.8 KiB before). The relaxed start requirement above stays.
   - Noted: free heap dips to about 5 KiB while a call starts over a running stream (lowest since boot 5,136). No allocation failed. This is still not the R2 check with a physical headset.
6. **A live link could be torn down 5 s after boot and not come back. Recovery added afterwards.** Seen once at boot with kawa, then reproduced.
   - Cause: the board pages its last device at boot. If that device connects in at the same moment, the stack accepts the incoming link but the ESP32 controller goes on paging. 5.12 s later the page times out (connection complete, status 0x04, handle 0xfff) and Bluedroid applies that failure to the link in use (`l2c_link_hci_conn_comp`, "got conn_comp in bad state"): A2DP and HFP close and the stack forgets the link, with no ACL disconnect event and no HCI disconnect. Controller and peer keep the link, so every reconnect is refused with "connection exists". In the first capture that lasted until kawa was told to disconnect, over two minutes later.
   - Cancelling the leftover page when the incoming link comes up does not help: the controller answers "connection exists" and keeps paging (tried on hardware).
   - Fix: the ACL handle of each peer is noted from the GAP link events (`bt_link_acl.c`, `test_bt_link_acl`, 6 cases). When A2DP reports a peer disconnected, the stack has no link to it and no ACL disconnect was reported, the board sends an HCI disconnect for the noted handle (`bt_link_drop_forgotten_acl` in `bt_link_role.c`). The ordinary reconnect then finds the controller free.
   - On hardware, with a temporary hook that makes the stack forget a healthy streaming link through the same stack function: the controller reported the link gone 50 ms after the disconnect was sent, reconnect attempt 1 of 5 connected 6 s later and the stream restarted. Ordinary cases did not trigger it: A2DP closed by kawa with the ACL left up, board `DISCONNECT`, link lost to supervision timeout, failed page.
   - Limits: the music still stops for about 6 s when this happens. The real collision was reproduced several times but only with the link still in authentication, where the disconnect waited on a 30 s LMP timeout; the streaming case was verified through the hook only. A boot-time connect that fails outright (both sides paging, status 0x10 or 0x22) was not retried; see the next point.
   - Boot connect retried (later the same day): the auto-connect at boot is now a connection round in the connection manager (`bt_connection_manager_connect_with_retries`), up to five opens, the first at once and with the full 5.12 s page, the rest like any reconnect (4 s pause, 2.56 s page). An explicit `DISCONNECT` cancels it; a connection already coming in holds the first open. Six host cases in `test_bt_reconnect_deferred`. On hardware: with kawa's adapter off at boot the first open failed after 5.1 s and attempt 2 of 5 connected once kawa was back; five plain boots connected on the first open. Three collision trials all ended with the board's first page winning, so a real both-fail collision was not seen with this build. A first version that used the short page for the first open too failed all five opens on three plain boots in a row (kawa took up to 3.1 s to answer a page), which is why the first open keeps the full page.
7. **The first link to kawa after every boot was lost after 30 s. Fixed by never needing a role switch.**
   - Cause: kawa took the ACL central role on every link, the board asked for it back (`BTM_SwitchRole`), kawa left the LMP request unanswered and the controller dropped the link when the 30 s LMP timeout ran out (reason 0x24). "A2DP start was not accepted" at +15 s belonged to the same stalled link. The five 2.56 s reconnect pages that followed failed too, leaving the board disconnected.
   - Fix (`bt_link_keep_central_role` in `bt_link_role.c`, called once after the stack is enabled): links the board opens do not offer a role switch, links a peer opens are accepted as central, and role switch is off in the default link policy. The board is central from the start of every link, so nothing is asked for later.
   - On hardware (kawa, Echo connected to kawa throughout): 9 boot connects, 8 connected on the first open as central and were still streaming 48 s later; 3 kawa-opened connects (one on a fresh link, two over a link that was still up) were central and streaming after 42 to 65 s. No reason-0x24 loss in any of them.
   - The ninth boot failed differently: the board's link came up and was dropped 0.4 s later with reason 0x05 (authentication failure), kawa then connected in and left again, and the remaining opens timed out. A manual `CONNECT` worked. Seen once; not explained.
   - Limits: device-only code, no host test. With role switch off in the policy the controller refuses the board's own switch command, so `bt_link_request_central_role` no longer has an effect; a peer that refuses the switch while connecting in would leave the board peripheral (poor call audio) with no second try. No such peer was available. Not tested with a call or with a real headset.
8. **As ACL central, closing the connection jammed kawa for good. Fixed by waking the link before it is disconnected.**
   - Seen after finding 7 made the board central: Bluedroid asks for sniff mode the moment A2DP closes and disconnects the idle ACL 4 s later. Sent to a sniffing link, that disconnect took 31 s to complete (mode change with status 0x22, LMP response timeout), and kawa (BlueZ) was left refusing its own connects with `br-connection-unknown` and ignoring the board's pages until its adapter was power-cycled. 2 of 2 plain `DISCONNECT`s did this; it is the likely cause of the failed ninth boot in finding 7.
   - Fix (`bt_link_note_profile` in `bt_link_sniff.c`, called from the A2DP and HFP connection events): when the last profile on a link closes, sniff is taken out of that link's policy, which wakes it, and it stays awake until the ACL ends. A profile that opens on the same link gives sniff back. 8 new cases in `test_bt_link_sniff` (22 in the file).
   - On hardware (kawa, board central): 7 of 7 disconnects completed 0.1 s after the stack sent them (4.3 s after `DISCONNECT`), one of them from a link that was idle and sniffing; the next boot connected on its first open every time. Before: 31 s and a jammed kawa, 2 of 2.
   - Related, not changed: while any ACL is up, the ESP32 controller refuses an outgoing page with "connection limit exceeded" (5 of 5, in either role), and Bluedroid pages again once the old link is gone. With the old link now gone 4 s after its profiles close, that wait is short; with the hang it was 31 s or more.
   - Limits: tested with kawa only. A peer that keeps the ACL up after the profiles close keeps an awake link (more power on its side) until it lets go. A manual `CONNECT` after a disconnect twice gave a link with the board as peripheral (boot connects were central); not explained, link stayed up.
   - Also seen, not changed: `SCAN` while music plays starves the stream (281 "feed held back" lines in a 12 s scan, free heap 10.6 KB).
9. **A2DP to the LG HBS750 headset failed every time ("stream connection failed"). Fixed by keeping more of the peer's endpoints.**
   - Cause: ESP-IDF 6.1 sets `AVDT_NUM_SEPS` to the number of endpoints this device registers (one, without the external-codec option), and `avdt_msg_prs_discover_rsp` caps the peer's discovery answer at the same number. The headset lists an aptX endpoint first (seid 5) and SBC after it, so the board kept only the aptX one and found no codec in common. Not a headset fault: a laptop (PulseAudio) got both aptX and SBC from the same headset and played over SBC.
   - Fix: `AVDT_NUM_SEPS=6` and `BTA_AV_MAX_SEPS=1` as build-wide compile definitions in `esp_bt_audio_source/CMakeLists.txt`. Up to six peer endpoints are kept; the board still registers one. `sdkconfig` unchanged.
   - On hardware: `CONNECT` to the headset connected in 3.6 s, board central, stream started, two beeps sent. Before: status 3 on every one of about 15 attempts.
   - Limits: one connect on the fixed build so far. Whether the user heard the beeps is not confirmed. Not yet re-checked with kawa after this change. No host test (stack configuration).
   - Later the same day: reduced to `AVDT_NUM_SEPS=4`. Each kept endpoint costs 448 bytes of static RAM (`sizeof(tAVDT_SCB)`). With 2 the headset's music was refused again (SBC is its third or fourth endpoint); with 4 it connected at boot by itself and the user heard a steady 10 s tone, with and without the hands-free link.
   - Open: the stream can starve ("tapping" in the headset, one packet about every 0.5 s, `A2DP feed held back` in the log). Free heap while streaming is then about 16.1 KB instead of 24.8 KB, and each 4.1 KB media packet takes it under the 12 KB feed reserve. Reproduced with `STOP` then `START` on the headset (every second cycle in three); in one of them `START` arrived before the headset had acknowledged the suspend, 6.7 s after `STOP` ("A2DP start was not accepted (status 2)"). What holds the 8.7 KB is not found. Lowest free heap during a call start: 2,328 bytes.
   - Starvation explained and fixed (later again): not a leak. A start can leave two media packets queued in the stack for good (the link takes 0.4 s to leave sniff mode while audio is already produced), and nothing shortens that queue. Free heap then rests at about 15 KB instead of 24 KB (heap maps: the difference is two 4,352-byte blocks), and each further packet dips under the 12 KB feed reserve, so a read was dropped every 50 ms. The feed hold now lasts until the queue has emptied (free heap at reserve plus two packets), for at most 12 reads; after a wait that ran out the old rule applies until the heap is seen above that level (`bt_events_a2dp_data.c`, 3 new cases in `test_a2dp_data_callback_diagnostics`). On hardware: 6 `STOP`/`START` cycles with a 10 s tone each, 0 held reads during the tones; before, every second cycle starved. Holds still occur while a profile is being set up (1.4 s while the headset opened HFP during the stream), as intended.
   - Starvation, the larger cause (later the same day): the drain fix above only covered a queue left by a start. During longer playback to the LG HBS750 packets back up by themselves (0 to 3 waiting within about 90 s), and each waiting packet held a full 4,112-byte buffer although it carries at most one AVDTP MTU (1,008 bytes). The user heard crackling music; 95 hold episodes in 4 minutes, 355 held reads in a 10 s tone. `bt_a2dp_tx_shrink.c` (linker `--wrap=btc_a2dp_source_audio_readbuf`) now shrinks each packet buffer to what it holds as the stack takes it from the encoder. Free heap while streaming about 25-27 KB; 4 minutes of playback with 0 holds; tones before and after a call with 0 holds, confirmed steady by ear.
   - Found on the way: `CONNECT` to a second device while another peer still holds an ACL with no profile on it fails at once (SDP error 0x09 from "connection limit exceeded", A2DP status 2) and is not retried. Not fixed.

### R2 with a physical headset, 2026-12-26

Headset: LG HBS750, board on 1536736e, board is ACL central, call codec mSBC, `HFP MODE HFP_FULL`. Counted from the board's log per call: suspend requests, A2DP stopped events, resume requests, A2DP started events.

| Case | Runs | Suspend req. | Stopped | Resume req. | Started | State afterwards |
| --- | --- | --- | --- | --- | --- | --- |
| Call ended 12 s after it started (music long suspended) | 1 | 1 | 1 | 1 | 1 | A2DP streaming |
| `HFP AUDIO STOP` 0.15, 0.45 and 0.60 s after `START` | 3 | 1 each | 1 each | 1 each | 1 each | A2DP streaming |
| `HFP AUDIO STOP` 0.02, 0.06 and 0.10 s after `START` (stop sent before the call link or the suspend existed) | 3 | 1 each | 1 each | 1 each | 1 each | A2DP streaming |
| Stream paused with `STOP` before the call | 1 | 0 | 0 | 0 | 0 | A2DP still suspended; `START` restarted it |

- No error replies, no allocation failures, no resets. The call link came up about 0.1 s after `HFP AUDIO START` every time, so in the early hang-ups the stop command was queued behind the start; a hang-up that lands between the suspend request and the suspend itself was not hit exactly (the suspend takes about 50 ms).
- Not measured: what the headset played. This is the board's event record; nobody listened for double starts or silence.
- Lowest free heap since boot after these calls: 4,996 bytes (free 15.1 KB while streaming with the hands-free link up).
