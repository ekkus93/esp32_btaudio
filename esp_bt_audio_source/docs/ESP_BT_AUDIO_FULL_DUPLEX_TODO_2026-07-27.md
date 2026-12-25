# ESP32 Bluetooth Audio Full-Duplex TODO

**Companion specification:** `esp_bt_audio_source/docs/ESP_BT_AUDIO_FULL_DUPLEX_SPEC_2026-07-27.md`  
**Implementation branch:** `feature/esp-bt-audio-duplex`  
**Target:** ESP32-WROOM-32, ESP-IDF v5.5.1  
**Primary project:** `esp_bt_audio_source/`  
**Status reconciled:** 2026-07-28  
**Reviewed review-fix production/test head before final documentation commits:** `392894daa1b930817639da58c4ba2d590f4b8013`  
**Last verified compile-only implementation head:** `e48341ae665781dd6da6e40c4137bfbead4d1205`

## Status rules

- `[x] Software implemented` means the source change exists and was inspected on the feature branch.
- `[x] Focused coverage present` means a deterministic host test exists and is wired into a maintained runner.
- Older phase host/compile results validate only their recorded older SHAs.
- Production source changed after `e48341ae...`; fresh host CI and fresh ESP-IDF compile-only CI are required for the final documentation head.
- `[ ] Hardware pending` means no physical-board evidence is claimed.
- `[ ] Future` means the production capability is not implemented.
- Do not treat a compile as runtime proof.
- Do not create the final review-fix closeout until current-head host CI and compile-only CI pass.

## Authoritative maintained evidence

All referenced assistant-created files below exist at the exact repository paths:

- `esp_bt_audio_source/docs/ESP_BT_AUDIO_FULL_DUPLEX_PROGRESS_2026-07-27.md`
- `esp_bt_audio_source/docs/ESP_BT_AUDIO_FULL_DUPLEX_FD09_CLOSEOUT_2026-07-28.md`
- `esp_bt_audio_source/docs/ESP_BT_AUDIO_FULL_DUPLEX_FD10_CLOSEOUT_2026-07-28.md`
- `esp_bt_audio_source/docs/ESP_BT_AUDIO_FULL_DUPLEX_FD11_CLOSEOUT_2026-07-28.md`
- `esp_bt_audio_source/docs/ESP_BT_AUDIO_FULL_DUPLEX_FD12_CLOSEOUT_2026-07-28.md`
- `esp_bt_audio_source/docs/ESP_BT_AUDIO_FULL_DUPLEX_FD13_CLOSEOUT_2026-07-28.md`
- `esp_bt_audio_source/docs/ESP_BT_AUDIO_FULL_DUPLEX_FD16_CLOSEOUT_2026-07-28.md`
- `esp_bt_audio_source/docs/ESP_BT_AUDIO_FULL_DUPLEX_REVIEW_FIX_TODO_2026-07-28.md`
- `esp_bt_audio_source/docs/ESP_BT_AUDIO_HFP_CALLBACK_RESOURCE_BUDGET_2026-07-28.md`

Do not reference any generated review, response, template, or closeout file unless it is committed at the exact named path.

---

# Non-negotiable rules

- [x] Work directly on `feature/esp-bt-audio-duplex`.
- [x] Do not create a helper branch or PR without explicit instruction.
- [x] Keep `main/main.c` as a clean bootstrap.
- [x] Keep Bluetooth profile, HFP, SCO, state, and policy under `components/bt_manager`.
- [x] Keep I2S0 TX and voice conversion under `components/audio_processor`.
- [x] Route command behavior through public manager APIs.
- [x] Reject quiet fallback, silent data loss, fabricated status, fake success, and unbounded retry.
- [x] Keep the incoming HFP callback allocation-free, nonblocking, direct-I2S-free, and per-frame-log-free.
- [x] Make rejected data and failed diagnostics visible through exact errors, stable records, counters, or fault/quarantine state.
- [x] Do not claim HFP downlink playback before FD-18 and FD-19.
- [x] Do not flash hardware without explicit user approval.
- [x] No hardware was flashed during the software or review-fix work recorded here.

---

# Current phase matrix

| Phase | Current classification | Remaining gate |
|---|---|---|
| FD-00 through FD-07 | Software complete; older phase validation recorded | Real profile/SLC hardware behavior |
| FD-08 | Software and review accounting hardening complete | Fresh CI/compile and physical I2S0 validation |
| FD-09 | Software, overlap hardening, and registration publication complete | Fresh CI/compile and callback measurements |
| FD-10 | Software complete at prior phase baseline | Fresh CI and real SCO timing/start-stop behavior |
| FD-11 | Software plus status-unavailable transport hardening complete | Fresh command CI |
| FD-12 | Software complete at prior phase baseline | Physical UART validation |
| FD-13 | Software plus lock-independent health diagnostics complete | Fresh CI and target resource measurements |
| FD-14 | Hardware pending | I2S0 GPIO/wire-format acceptance |
| FD-15 | Hardware pending | Real HFP SLC/SCO with earbuds |
| FD-16 | Software plus `conn_hdl` identity and atomic base-state commit complete | Fresh CI/compile |
| FD-17 | Hardware pending | Simultaneous A2DP playback and HFP microphone |
| FD-18 | Implemented (`hfp_downlink.c`); host tests and one hardware run against a Linux HFP peer | A2DP-timing check, earbud validation |
| FD-19 | Implemented for CVSD (`bt_hfp_downlink.c`); hardware run against a Linux HFP peer | Codec-transition tests (with mSBC), earbud validation |
| FD-20 | Both directions carried at once on hardware against a Linux HFP peer | Earbuds, AUTO transitions, all playback sources |
| FD-21 | Future and hardware pending | WBS/mSBC support |
| FD-22 through FD-24 | Partial | Complete failure/recovery/race matrix |
| FD-25 | In progress | Current-head host and compile-only workflows |
| FD-26 | Hardware pending | Runtime resource matrix |
| FD-27 | Hardware pending | Functional matrix and soak |
| FD-28 | Partial | Final user/runtime documentation after hardware results |
| FD-29 | Software review complete; validation pending | CI, compile, then review-fix closeout |

---

# FD-00 through FD-07 — Foundation and HFP SLC

## Software implemented

- [x] Branch, layering, configuration, and single-sync-connection controls.
- [x] HFP AG/HCI profile lifecycle with bounded waits and rollback.
- [x] Authoritative peer/generation-bound duplex state.
- [x] Generation-aware bounded SPSC PCM ring.
- [x] CVSD conversion and stereo-to-mono helpers.
- [x] Generation-bound HFP SLC connect/disconnect operations.
- [x] Exact accepted-versus-completed command semantics.
- [x] Unsafe teardown refusal and quarantine behavior.

## Hardware pending

- [ ] Confirm HFP AG profile events on a real target.
- [ ] Confirm SLC connect/disconnect, reject, timeout, reconnect, and earbud power-cycle behavior.
- [ ] Capture baseline heap, largest block, and task stack measurements.

---

# FD-08 — I2S0 microphone output

## Software implemented

- [x] Validate port, pins, collisions, and unsupported configurations; never silently substitute defaults.
- [x] Configure GPIO32 BCLK, GPIO33 WS/LRCLK, and GPIO27 DOUT for 16 kHz signed 16-bit mono Philips I2S.
- [x] Allocate bounded ring/writer resources before runtime.
- [x] Use one cooperatively stopped writer task.
- [x] Roll back partial initialization in reverse order.
- [x] Quarantine incomplete stop/cleanup rather than deleting a live task.
- [x] Count ring overflow/underflow, inserted silence, short writes, lost bytes, timeout, and quarantine.
- [x] Keep ring consumption, zero-fill, bounded I2S write, and accounting in one writer critical section.
- [x] Do not consume PCM or manufacture uncounted silence when the accounting lock cannot be acquired.
- [x] Require a finite nonzero I2S write timeout; current default is 20 ms.

## Validation pending

- [ ] Pass final HFP I2S output host tests.
- [ ] Pass current-head ESP-IDF compile-only build.
- [ ] Verify clocks and PCM electrically on GPIO32/33/27.
- [ ] Verify receiver mono-slot interpretation and microphone intelligibility.
- [ ] Verify I2S0 does not disturb I2S1, UART2, or A2DP.
- [ ] Measure writer stack, heap, ring, underflow, timeout, and stop behavior.

---

# FD-09 — HFP incoming HCI callback and CVSD routing

## Software implemented

- [x] Register the ESP-IDF incoming HCI callback only after AG profile readiness.
- [x] Publish callback registration through an atomic `UNREGISTERED` → `REGISTERING` → `REGISTERED` state machine.
- [x] Eliminate the former lower-success/post-registration-mutex-reacquire bookkeeping failure.
- [x] Reject reentrant or concurrent registration while publication is pending; never call the lower API twice.
- [x] On lower registration failure, record the exact error, increment failure count, and return to retryable `UNREGISTERED` state.
- [x] Bind accepted PCM to peer, generation, synchronous handle, codec, SLC, and running I2S state.
- [x] Reject null, zero, odd, oversize, inactive, stale, bad-frame, capacity, ring, and unsupported-codec input visibly.
- [x] Use alignment-safe bounded copy and fixed-size conversion arrays.
- [x] Push one whole converted frame to the generation-bound ring.
- [x] Release each non-null ESP-IDF-owned buffer exactly once.
- [x] Reject mSBC visibly until FD-21. (FD-21 landed 2026-12-25: mSBC is now decoded; see FD-21.)
- [x] Use a nonblocking overlap gate and saturating overlap counter.
- [x] Keep ordinary callback counters single-writer.
- [x] Expose overlap through `HFP STATS`.
- [x] Enforce 720 bytes of fixed callback audio arrays under a 1024-byte compile-time ceiling.
- [x] Maintain process-lifetime callback maximum and over-budget diagnostics.

## Focused coverage present

- [x] Registration success, idempotence, lower failure, exact error, and failure count.
- [x] Reentrant registration is rejected until successful publication completes.
- [x] Callback overlap rejection and exact accounting.
- [x] Invalid/stale/bad/unsupported/ring-rejected frame paths.
- [x] Callback timing and lifetime metrics.

## Validation pending

- [ ] Pass incoming-audio sanitizer and allocation-symbol gates at the final head.
- [ ] Pass ESP-IDF v5.5.1 compile-only validation for atomics and callback API.
- [ ] Measure real callback cadence, p99/max duration, overlap, and stack margin.

---

# FD-10 — HFP audio start/stop

## Software implemented

- [x] Require enabled mode, same-peer SLC, and clean transient state.
- [x] Rotate the audio generation.
- [x] Start I2S before requesting SCO/eSCO.
- [x] Require the matching completion event before claiming startup complete.
- [x] Close callback acceptance before stopping the old generation.
- [x] Use bounded disconnect/cleanup waits.
- [x] Fault or quarantine incomplete cleanup rather than returning fake success.
- [x] Preserve the primary failure while making secondary health-report failures visible.

## Validation pending

- [ ] Pass final audio-control sanitizer tests.
- [ ] Validate real SCO request/event timing and repeated start/stop behavior.

---

# FD-11 — HFP commands

## Software implemented

- [x] `STATUS`, `CONNECT`, `DISCONNECT`, `AUDIO START`, `AUDIO STOP`, `MODE`, `CODEC`, `STATS`, and `RESETSTATS`.
- [x] Exact mode parsing for `DISABLED`, `A2DP_MIC`, `HFP_FULL`, and `AUTO`.
- [x] Consistent status snapshots and baseline-relative statistics reset.
- [x] Exact backend errors and explicit accepted-versus-completed semantics.
- [x] When lower audio start/stop succeeds but status retrieval fails, emit `AUDIO_STATUS_UNAVAILABLE`, `LOWER_OPERATION=SUCCEEDED`, and the exact status error.
- [x] Do not fabricate status fields.
- [x] Propagate command/UART transport failure from the status-unavailable response.

## Validation pending

- [ ] Pass the final HFP command suite, including forced UART write failure.

---

# FD-12 — Event contract

## Software implemented

- [x] Stable PROFILE, AUDIO, MODE, I2S, and HEALTH records.
- [x] Transition/threshold emission instead of per-frame flooding.
- [x] Sanitized fields, stable reasons, generation identity, and duplicate suppression.
- [x] Attempt all configured command UARTs and expose partial delivery failure.
- [x] Avoid recursive health-event failure loops.

## Hardware pending

- [ ] Validate physical UART0/UART2 delivery and concurrent ordering.

---

# FD-13 — Diagnostics and failure visibility

## Software implemented

- [x] Current free internal heap, lifetime minimum heap, and largest internal block.
- [x] HFP app-task and I2S writer minimum-free-stack observations.
- [x] Callback budget, last duration, lifetime maximum, over-budget count, and overlap rejection.
- [x] Explicit `AVAILABLE`, `UNAVAILABLE`, and `NA`; never fake zero.
- [x] Process-lifetime health-report failure count and exact last error use lock-independent atomics.
- [x] Record pre-lock validation, lock, identity/transition, injected, and unlock failures.
- [x] Preserve primary errors and avoid recursive health reporting.
- [x] Expose bounded diagnostics through `HFP STATS`.

## Validation pending

- [ ] Pass final duplex-state, audio-control, diagnostics, and command tests.
- [ ] Record real heap, stack, callback, ring, and health metrics on hardware.

---

# FD-14 and FD-15 — CVSD hardware bring-up

- [ ] Obtain explicit approval before flashing.
- [ ] Connect common ground plus GPIO32 BCLK, GPIO33 WS/LRCLK, and GPIO27 DOUT.
- [ ] Verify 16 kHz signed 16-bit mono Philips timing and captured PCM.
- [ ] Verify CVSD 8-to-16 kHz duplication in captured samples.
- [ ] Test at least 20 start/stop cycles.
- [ ] Test receiver absent/stalled behavior.
- [ ] Pair target earbuds and establish same-peer A2DP plus HFP SLC.
- [ ] Start/stop CVSD SCO and verify incoming microphone PCM.
- [ ] Test power cycle, remote disconnect, wrong peer, and reconnect.
- [ ] Capture binary, heap, stack, callback, ring, I2S, and A2DP measurements.

---

# FD-16 — Duplex policy and A2DP lifecycle identity

## Software implemented

- [x] `DISABLED` preserves ordinary A2DP behavior.
- [x] Strict `A2DP_MIC` reports incompatibility rather than silently changing mode.
- [x] `HFP_FULL` reserves HFP ownership without claiming unimplemented playback.
- [x] `AUTO` may select compatibility-required `HFP_FULL` and emits the transition.
- [x] Serialize mode transitions and assign exactly one downlink owner.
- [x] Treat A2DP suspend/stop during SCO as explicit policy input.
- [x] Use the ESP-IDF A2DP `conn_hdl` from each connection/audio callback as the event-owned connection identity.
- [x] Bind peer, `conn_hdl`, application lifecycle serial, and duplex generation.
- [x] Reject missing binding, wrong peer, and stale same-peer old-handle events.
- [x] Permit legitimate HFP generation rotation only inside the matching A2DP connection.
- [x] Prevent old-handle audio from marking a newer same-peer connection as playing.
- [x] Prevent old-handle disconnect from disconnecting the newer connection or invoking its callback.
- [x] Validate/create binding, mutate `bt_ctx`, and capture callbacks under one lock acquisition.
- [x] Invoke callbacks, forwarding, autostart, and policy only after successful atomic commit and unlock.
- [x] A `bt_ctx_lock()` failure occurs before any binding, state mutation, callback, forwarding, autostart, or policy side effect.

## Focused coverage present

- [x] Missing binding, wrong peer, stale old handle, reconnect rotation, and valid generation refresh.
- [x] Forced unavailable `bt_ctx` mutex proves no partial state or downstream side effect.

## Capability boundary

- [x] `HFP_FULL` remains `COMPATIBILITY_REQUIRED` with `HFP_DOWNLINK_NOT_IMPLEMENTED` until FD-18/FD-19.
- [ ] Do not mark operational HFP full-duplex playback complete.

## Validation pending

- [ ] Pass final Bluetooth/A2DP integration and FD-16 policy suites.
- [ ] Pass current-head ESP-IDF compile-only validation.

---

# FD-17 — Simultaneous A2DP playback and HFP microphone hardware gate

- [ ] Start known continuous A2DP playback.
- [ ] Start HFP microphone audio.
- [ ] Record whether each target earbud keeps, suspends, or stops A2DP.
- [ ] Record exact A2DP/HFP events and policy output.
- [ ] Verify microphone PCM continues through I2S0.
- [ ] Verify I2S1 and existing playback counters remain stable.
- [ ] Confirm strict-mode success or explicit incompatibility, never silent fallback.

---

# FD-18 and FD-19 — HFP compatibility downlink [implemented for CVSD, 2026-12-24]

## FD-18 playback voice tap

- [x] Tap canonical playback PCM without adding a second source consumer. The tap reads through `audio_processor_read()`, which now admits one reader at a time (`READ_CONTENDED` in `HFP STATS` counts meetings); the policy runs the tap only while A2DP is not streaming.
- [x] Downmix and resample with explicit bounded phase state.
- [x] Write to a bounded generation-bound downlink ring (4096 bytes).
- [x] Disable work when HFP downlink is inactive.
- [x] Reset phase/ring on session or codec change. Every start empties the ring and the converter, including a restart inside one call. A codec change between calls restarts it at the new rate (host-tested). Within one call no codec change can occur yet.
- [ ] Preserve source priority and A2DP timing. Source priority is preserved (the tap takes the engine's mixed output). A2DP timing after a call hands the ring back is not measured.
- [x] Count overflow and reject hidden loss (`OVERFLOW_SAMPLES`, `SILENCE_BYTES`, `PARTIAL`, `SILENT` in `HFP STATS`).

## FD-19 outgoing PCM send path

- [x] Verify the installed ESP-IDF outgoing API contract before implementation. Checked against v6.1: with `CONFIG_BT_HFP_USE_EXTERNAL_CODEC` there is no outgoing callback; frames are pushed with `esp_hf_ag_audio_buff_alloc()` and `esp_hf_ag_audio_data_send()`, 120 bytes per CVSD frame, and a failed send leaves the buffer with the caller.
- [x] Read only from the bounded downlink ring.
- [x] Perform no callback-path allocation, blocking wait, or resampling. The incoming callback stores two integers and notifies the `hfp_dl_tx` task, which does the rest.
- [x] Bind outgoing data to peer, generation, codec, and active audio state (session generation, CVSD-connected audio state, SCO up).
- [x] Count required silence and threshold repeated underrun visibly. 20 underrun frames in a row (padded, silent or skipped; 150 ms) set health `DEGRADED` with `EVENT|HFP|HEALTH|DEGRADED|TIMEOUT`; 133 clean frames in a row (about 1 s) or the end of the call clear it. `STATS_DL5` in `HFP STATS` shows the counts. Seen on hardware 2026-12-24 with a forced source failure.
- [ ] Add full/partial/empty/inactive/codec-transition/timing tests. `test_hfp_downlink.c` covers full, partial, empty, inactive, stale generation, restart, overflow, the underrun alert, and timing (first frame full at every input rate, real-time source consumption, ring latency bound, pulls per tick, no catch-up burst after missed ticks, no long-run drift). Codec-transition tests wait for a second codec.

---

# FD-20 and FD-21 — Operational HFP full duplex and mSBC [future/hardware]

- [x] Implement FD-18 and FD-19 before FD-20.
- [x] Suspend A2DP from the firmware when an `HFP_FULL` call opens while A2DP is streaming, and restart it when the call ends (only if the firmware suspended it). Run on hardware 2026-12-24 with the peer holding the A2DP stream open.
- [ ] Validate simultaneous earbud speaker downlink and microphone-to-I2S0 CVSD. Done on 2026-12-24 against a Linux HFP hands-free peer, not earbuds: board beep received at 262 Hz while the peer's 1 kHz tone reached I2S0 at 993 Hz.
- [ ] Verify no false A2DP-streaming status.
- [ ] Test AUTO transitions and all playback sources.
- [x] Enable WBS/mSBC only after CVSD acceptance. `CONFIG_BT_HFP_WBS_ENABLE=y` (2026-12-25). The firmware decodes and encodes mSBC itself (`bt_hfp_msbc.c`, Bluedroid's bundled SBC codec through private headers) because the external-codec option is on. Run on hardware against a Linux hands-free peer: the call negotiates mSBC, board beep received at the peer at 260 Hz with 100% tone share, 400/800/1600 Hz tones from the peer measured at I2S0 with 97% tone share each (frame loss about 3% in that run). A CVSD-only peer still gets CVSD in both directions.
- [ ] Measure flash/DRAM growth. DRAM: about 17.4 KB free in an mSBC call (lowest 13 KB) against about 21 KB (lowest 17 KB) on CVSD, same board. Flash growth against the CVSD-only build is not measured.
- [ ] Handle negotiation, fallback, codec changes, and stale old-codec data explicitly. Done: the route follows the codec each audio connection reports, the downlink restarts empty when the rate changes, and frames of the wrong shape for the session's codec are counted and dropped. Lost mSBC frames are concealed (`bt_hfp_plc.c`, 2026-12-25): waveform substitution as in HFP 1.6 appendix B, with a fade that stops after 8 lost frames (60 ms) in a row; `HFP STATS` reports `STATS_RX5|CONCEALED_FRAMES`. Measured on the board with an 800 Hz tone and the real decoder: concealed frames keep 99% of their energy at the tone (lowest 96%), and the first frame after a loss goes from 70% to 99%. Codec choice (2026-12-25, `bt_hfp_codec_pref.c`): `HFP CODEC AUTO|CVSD` picks mSBC-when-offered or always-CVSD for the next audio connection. The preference is stored in NVS (key `hfp_codec`) and read back at start-up; `CODEC_SET` reports `STORED=YES|NO` (checked on hardware across three resets). Every call that comes up on CVSD emits `EVENT|HFP|CODEC|CVSD|<reason>|<gen>` with `FORCED`, `PEER_NO_CODEC_NEGOTIATION`, `PEER_NO_MSBC` or `MSBC_SETUP_FAILED`; `HFP CODEC` reports `PREF`, `PEER_MSBC` and `CVSD_REASON`. Run on hardware against a Linux hands-free peer: forced CVSD before connecting and on a live connection, back to mSBC, and audio measured at I2S0 after each switch (1 kHz: 100% tone share on mSBC, 93-94% on CVSD). Only `FORCED` was seen on hardware; the other three reasons are host-tested. CVSD concealment (2026-12-25): the same module run at 8 kHz on the 60-sample PCM frames the controller delivers, with every length halved and no decoder tail; a frame of any other length passes through and restarts it. On hardware with a forced-CVSD call and a 1 kHz tone, 103 of 103 lost frames were concealed, tone share at I2S0 went from 93-94% to 95-96% and the frequency read from 973-982 Hz to 996-1000 Hz; worst callback 1.0 ms. Strict mode (2026-12-25): `HFP CODEC MSBC` is mSBC or nothing. `HFP AUDIO START` answers `ERR|HFP|MSBC_UNAVAILABLE|<reason>` without opening audio when the connected peer does not offer mSBC; a call that still comes up on CVSD (peer-opened, or the stack's own fallback) emits `EVENT|HFP|CODEC|REJECTED|<reason>|<gen>` and is closed at once, and `HFP CODEC` keeps the reason as `REJECT_REASON`. Run on hardware against a Linux hands-free peer with and without mSBC: strict call on mSBC succeeds; without mSBC the start is refused, and with the up-front check disabled in a temporary build the CVSD link was closed in the same 10 ms it connected. A rejected call no longer touches health (2026-12-25): the firmware tells the audio control layer the disconnect is its own (`bt_hfp_audio_control_expect_local_disconnect`), so only a call the peer drops is reported `DEGRADED`; re-run on hardware, health stayed `OK` through two rejected calls. A call the peer drops still sets `DEGRADED`, and the next call that connects and is routed now clears it with `EVENT|HFP|HEALTH|OK|RECOVERED` (only a `DEGRADED` state that still carries the dropped-call text; seen on hardware by having the peer close the audio link mid-call).
- [ ] Add transition/fallback/flush/strict-mode tests and hardware validation. Host tests cover mSBC routing, frame location, bad/invalid frames, loss concealment (`test_bt_hfp_plc`, plus receive-path cases), CVSD-to-mSBC-to-CVSD route changes, wideband downlink timing and the old-rate flush. Codec preference and CVSD-reason tests are in `test_bt_hfp_codec_pref` plus command and event-contract cases; strict-mode cases are in the same three places. Hardware: see the first item; not run against earbuds.

---

# FD-22 through FD-24 — Failure, teardown, and race hardening

- [ ] Reconcile all thresholds in one maintained table.
- [ ] Verify isolated/repeated/sustained underflow and overflow boundaries.
- [ ] Complete failure injection for callback/profile/SLC/ring/I2S/task/SCO/deinit stages.
- [ ] Prove exact errors, no leaked allocation/channel/task, and no false running state.
- [ ] Complete A2DP-first/HFP-first disconnect, ACL loss, SCO race, codec-after-disconnect, reconnect-before-stale-event, stop/mode-change, and duplicate-event matrices.
- [x] Prove stale events cannot resurrect stopped sessions. Verified across all 6 stale-event categories, each with a direct test: stale A2DP connection event (`test_a2dp_stale_same_peer_handle_cannot_mutate_new_connection`, `test_a2dp_stale_terminal_from_prior_session_cannot_change_new_session`), stale A2DP audio event (`test_a2dp_late_stopped_after_disconnect_is_ignored`), stale HFP profile event (`test_hfp_late_same_peer_event_after_new_generation_is_counted`), stale HFP audio-control event (`test_late_old_connected_event_after_timeout_is_ignored`), stale I2S-ring generation (`test_ring_generation_and_reset_contract`, `test_stale_generation_is_rejected_by_generation_bound_i2s`), stale duplex-state generation (`test_stale_generation_is_ignored_and_counted`).
- [x] Prove counters remain monotonic except explicit baseline reset. Verified by enumerating every field in all 5 `HFP STATS` counter groups (`duplex`, `slc`, `audio_control`, `incoming`, `i2s`) against `bt_hfp_manager_fd11.c`'s `SUB()` (RESETSTATS baseline) and `REG()` (never-regressed) macro lists: every true cumulative counter participates in both; the only fields excluded from `SUB()` are point-in-time gauges (`callback_last_us`, `ring_current_used` — legitimately fluctuate, not counters) and documented lifetime-max gauges (`callback_max_us_lifetime`, `ring_peak_used_lifetime` — by design survive `RESETSTATS` unchanged per the comment in `bt_hfp_manager.h`, and are still checked via `REG()` for never-regressed). No unclassified gap found. Backed by `test_manager_stats_detects_regressed_lifetime_source`, `test_manager_stats_detects_regressed_lifetime_maximum`, and the `RESETSTATS`-gating tests in `test_bt_hfp_manager_cases.c`.

---

# FD-25 — Host and device compile validation [P0]

## Historical evidence only

- [x] Older phase host CI passed through the FD-16 phase baseline.
- [x] ESP-IDF v5.5.1 compile-only run `30407430615` passed for `e48341ae665781dd6da6e40c4137bfbead4d1205`.
- [x] Historical image: 1,025,808 bytes (`0xFA710`).
- [x] Historical partition headroom: 743,664 bytes (`0xB58F0`), 42% free.
- [x] No hardware was flashed.

## Required for the final documentation head

- [x] Pass HFP incoming-audio sanitizer tests and allocation gate. (`run_bt_hfp_audio_test.sh`, 15/15)
- [x] Pass HFP audio-control sanitizer tests. (`run_bt_hfp_audio_control_test.sh` chain, 23+17+2+24/same)
- [x] Pass duplex-state and health-report diagnostics tests. (`run_bt_duplex_state_test.sh` 18/18, `run_bt_hfp_diagnostics_test.sh` 7/7)
- [x] Pass HFP command tests including forced transport failure. (`run_bt_hfp_commands_test.sh`, 24/24, includes `test_hfp_audio_status_unavailable_propagates_uart_failure`)
- [x] Pass Bluetooth/A2DP stale-handle and lock-failure integration tests. (`run_bt_a2dp_binding_lifecycle_test.sh`, all 7 targets incl. `test_bt_ctx_lock`, `test_bt_manager_init_rollback` x4 cases)
- [x] Pass HFP I2S writer/accounting tests. (`run_hfp_i2s_output_test.sh` 15/15, `run_hfp_pcm_ring_test.sh` 8/8, `run_hfp_voice_convert_test.sh` 11/11)
- [x] Pass FD-16 policy/runtime tests. (`run_bt_duplex_policy_test.sh` chain, all sub-binaries)
- [x] Pass changed-Python lint and Python unit tests. (workflow run: "No changed Python files in maintained tool paths"; legacy full-tree flake8 backlog is advisory-only per CI design)
- [x] Pass full CTest. (100/100)
- [x] Record exact host workflow run ID, final SHA, conclusion, and test counts. **Run [30674261295](https://github.com/ekkus93/esp32_btaudio/actions/runs/30674261295), SHA `ab3ab8a35b25f269cbef903c2cbae8e128339f0d`, conclusion `success`, CTest 100/100, all 13 standalone sanitizer scripts passed with 0 failures / 0 sanitizer errors.** This run required fixing a real regression first (AUDIT_FIX_TODO Part E): the file splits from earlier in this session (`bt_manager_profiles.c`, `bt_hfp_audio_control_{i2s,work,events}.c`, `cmd_handlers_hfp_{wire,stats}.c`, `bt_events_a2dp_{binding,data}.c`) were missing from 3 standalone `cc`-based sanitizer scripts and a 4th, fully separate CMake project (`test/host_test/a2dp_binding_lifecycle/`) that CI runs but the main `test/host_test/CMakeLists.txt`-based `ctest` flow never touches — that project's `bt_ctx_lock.c` gap predated this session entirely.
- [x] Pass fresh ESP-IDF v5.5.1 compile-only workflow. **Run [30674261291](https://github.com/ekkus93/esp32_btaudio/actions/runs/30674261291), SHA `ab3ab8a35b25f269cbef903c2cbae8e128339f0d`, conclusion `success`.**
- [x] Record exact device-build run ID, final SHA, image size, partition size, and headroom. Image `0xfb220` bytes (1,028,512 bytes; total padded image 1,028,529 bytes), partition `0x1b0000` bytes, headroom `0xb4de0` bytes (42% free) — consistent with the historical baseline above (no meaningful regression from this session's changes).
- [x] Confirm no flash. Workflow step is titled "Build esp_bt_audio_source (no flash)" / "Clean reconfigure and build firmware" — compile-only, confirmed no flash occurred.

---

# FD-26 and FD-27 — Runtime resources and final hardware acceptance

- [x] Historical compile-only partition headroom exceeded 256 KiB.
- [x] Confirm current-head partition headroom exceeds 256 KiB. `0xb4de0` bytes = 740,832 bytes ≈ 723 KiB, well over 256 KiB (compile-only evidence; not a runtime heap/stack measurement — those remain hardware-pending per FD-26's other bullets).
- [ ] Record heap and stack checkpoints at boot, A2DP, HFP SLC, CVSD SCO, simultaneous mode, future HFP downlink, mSBC, and post-stop.
- [ ] Minimum internal heap at least 32 KiB or explicit reviewed exception.
- [ ] Largest internal block at least 16 KiB or explicit reviewed exception.
- [ ] Every affected task has measured stack margin.
- [ ] Callback p99 below 500 microseconds and maximum below 2 milliseconds, or explicit reviewed exceptions.
- [ ] No persistent heap loss over 100 start/stop cycles.
- [ ] Thirty-minute simultaneous playback/microphone soak.
- [ ] Zero sustained overflow, underflow, timeout, invalid-frame, watchdog, panic, brownout, or reboot failures.

---

# FD-28 — Maintained documentation

- [ ] Update README and architecture after hardware behavior is known.
- [ ] Update command/event protocol documentation.
- [ ] Add final wiring and receiver checklist.
- [ ] Document CVSD/mSBC behavior and earbud compatibility.
- [ ] Document counters, failure interpretation, and recovery.
- [ ] Add final runtime resource measurements.
- [x] State explicitly that microphone audio does not start automatically at boot. See `README.md` (HFP full-duplex microphone audio note) and `ESP_BT_AUDIO_FULL_DUPLEX_SPEC_2026-07-27.md` §8. Behavior was already correct (single call site: the `HFP AUDIO START` command handler); this closes the documentation gap only.
- [ ] Update `memory.md` with verified final results.

---

# FD-29 — Final review and handoff

## Review-fix software complete

- [x] Callback overlap is fail-closed and visible.
- [x] Same-peer stale A2DP events use the ESP-IDF event-owned connection handle.
- [x] A2DP identity, binding, and base-state mutation commit atomically or not at all.
- [x] Health-report failures are visible without relying on the state mutex.
- [x] Status-unavailable command results and transport failures cannot look like ordinary success.
- [x] Callback stack-array bounds are statically enforced and documented.
- [x] I2S writer zero-fill and write loss are accounted inside one bounded critical section.
- [x] HFP callback registration success is published atomically with no vulnerable post-registration relock.
- [x] Focused tests cover both final software failure boundaries.
- [x] Final post-production static/manual sweeps completed.
- [x] No generated build/log artifacts are in the reviewed changed-file list.
- [x] No hardware was flashed.

## Closeout blockers

- [x] Pass final host CI at the final documentation head. Run [30674261295](https://github.com/ekkus93/esp32_btaudio/actions/runs/30674261295), SHA `ab3ab8a35b25f269cbef903c2cbae8e128339f0d`, `success`.
- [x] Pass final ESP-IDF compile-only CI at the same head. Run [30674261291](https://github.com/ekkus93/esp32_btaudio/actions/runs/30674261291), same SHA, `success`.
- [x] Record exact workflow IDs, final SHA, test counts, image metrics, and headroom. See FD-25 above.
- [x] Create `esp_bt_audio_source/docs/ESP_BT_AUDIO_FULL_DUPLEX_REVIEW_FIX_CLOSEOUT_2026-07-28.md` only after both workflows pass. Created — documents SHA `ab3ab8a3` as the validated head; the closeout doc's own commit is documentation-only and changes no tested code.
- [x] Record final changed files, no-flash status, limitations, and pending hardware. See the closeout doc.

---

# Full project definition of done

- [ ] One real HFP AG SLC and SCO/eSCO connection operates safely.
- [ ] CVSD microphone PCM reaches I2S0 at the fixed wire format.
- [ ] GPIO32/33/27 are physically verified.
- [ ] A2DP plus HFP microphone behavior is known for every target earbud.
- [ ] FD-18 and FD-19 provide the real HFP compatibility downlink.
- [ ] Operational HFP full-duplex compatibility mode works when A2DP is suspended.
- [ ] mSBC is implemented and validated if retained in release scope.
- [x] Implemented mode changes, incompatibilities, unavailable metrics, rejected frames, and supported fallbacks are explicit.
- [x] The HFP incoming callback is designed not to block, allocate, call direct I2S, or log per frame.
- [ ] Current-head full host CI passes.
- [ ] Current-head ESP-IDF compile-only CI passes with more than 256 KiB headroom.
- [ ] Runtime heap, stack, callback, and soak gates pass or receive explicit reviewed exceptions.
- [ ] Final thirty-minute hardware soak passes.
- [ ] Maintained documentation and `memory.md` are current.
- [x] Hardware was not flashed without explicit approval.
