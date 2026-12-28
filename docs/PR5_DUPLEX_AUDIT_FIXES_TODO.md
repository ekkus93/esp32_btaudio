# PR #5 — Duplex audit fixes TODO

[Fix specification](PR5_DUPLEX_AUDIT_FIXES_SPEC.md) · [Original checklist](PR5_DUPLEX_REVIEW_FIXES_TODO.md) · [PR #5](https://github.com/ekkus93/esp32_btaudio/pull/5) · Audited head `76d25d70`

**Status — Open.** F1–F3, F8 and F11 are fixed in `e460dcc2`, F9 in `0a84e6ff`, F6 in `39f59784`, F10 in `ded17bc3`, F4, F5 and F7 in `66b28703` (host tests, sanitizers and device builds; hardware checks below still open). Record the tested revision and evidence before checking an item. The previous audit used temporary probes. Turn the sequences below into permanent tests in [the Bluetooth host suite](../esp_bt_audio_source/test/host_test/). Use deterministic hooks or barriers to control ordering. Avoid sleeps and assertions that only inspect cached state.

Work on F1–F3 and F8 together, then check F11 against the same connection lifecycle. Address F4, F5 and F7 together. F6, F9 and F10 can proceed independently. Establish the F12 hardware baseline before changing role selection.

## [F1](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f1) — Cancel across page setup · High

- [x] In `test_bt_reconnect_deferred.c` and `mocks/fake_reconnect_sched.c`, pause timeout setup before it takes effect. Issue clear from another execution context. Reproduce one late open, one close and a short timeout left active.
- [x] Serialize the actual submission boundary with cancellation in `bt_connection_manager.c`. Recheck validity after setup. Count only submitted attempts. Do not hold the state lock across stack calls.
- [x] Reconcile timeout settings on completion. Exercise reversed completion order and stack failure. Verify the last successful setting at the stack spy.
- [x] Run ordinary and takeover cancellation before setup, during setup, inside an accepted open and after dispatch. Assert zero unissued pages after success, no charge for cancelled preparation and one close for an accepted open.

Evidence, `e460dcc2` (host, no hardware): `test_bt_reconnect_deferred` 49/49. On the previous code the new `test_f1_disconnect_during_page_timeout_setup_makes_no_open` gives stack calls `dsOC` (default, short, open, close): one late open, one close, short timeout left active. Now `sd`, no open, nothing counted. Cases: `test_f1_*` (8), plus the rewritten `test_r3_disconnect_while_the_open_is_being_submitted`, which now disconnects from a second thread (`sOdC`). A refused setting is logged, counted and retried at the next occasion; it is not retried on a timer.

## [F2](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f2) — Reject late connection success · High

- [x] Submit an open, then clear or stop. Deliver CONNECTED followed by DISCONNECTED through both the manager and `test_bt_reconnect_routing.c`. Reproduce the unwanted timer in each ordering.
- [x] Track cancellation through terminal events and stop accepting work before profile teardown. Protect binding changes, autostart, success notifications, retry state and NVS writes from late callbacks.
- [x] Assert no stale success, persistence, page or timer. Test duplicate terminal events, reinit, a fresh explicit CONNECT to the same MAC and an unrelated valid incoming peer.

Evidence, `e460dcc2` (host): `test_f2_*` in `test_bt_reconnect_deferred` (7) and `test_bt_reconnect_routing` (5); 12 of them fail on the previous code. Until the stack reports the end of a cancelled open, CONNECT to the same peer is refused (30 s at most, in case the report never comes). Not yet seen on hardware: that Bluedroid always reports DISCONNECTED after such a close.

## [F3](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f3) — Hold outgoing work for an incoming connection · High

- [x] Send CONNECTING through `bt_events_a2dp_callback` before boot work and during a retry wait. Release the pending work and reproduce the redundant open.
- [x] Route validated CONNECTING in `bt_events_a2dp.c`. Distinguish an outgoing attempt's own event and reject stale handles.
- [x] Verify zero overlapping submissions, success resetting the round and incoming failure resuming once. Retain budget, timeout, candidate-expiry and fifth-page takeover tests.

Evidence, `e460dcc2` (host): `test_f3_*` in `test_bt_reconnect_routing` (4) and `test_bt_reconnect_deferred` (2), plus `test_f1_cancelled_preparation_is_not_charged_to_the_round`. The earlier budget, timeout, candidate and takeover tests pass unchanged.

## [F4](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f4) — Recover from missing completion · High

- [x] Extend `test_bt_duplex_policy.c` with a fake clock. Accept START, deliver a successful ACK and omit STARTED. Repeat with SUSPEND. Advance past the deadline without injecting policy events.
- [x] Implement deadlines, wakeups and failure reporting in the handoff policy. Document the chosen duration and retry timing. Carry the binding and operation identity into timeout work.
- [x] Cover immediate rejection, negative ACK, missing ACK, state before ACK, no state, late state and duplicate events. Check just before and at expiry. Assert at most three submissions per obligation.
- [x] Verify terminal failure clears the pending request safely. Exercise a later explicit action, cancellation, binding replacement and stale timer delivery. Keep both orders of the short-call regression passing.

Evidence, `66b28703` (host): `test_f4_*` in `test_bt_duplex_policy` (11 cases; file 59/59), all failing on the previous code. Deadline 6 s per request, chosen beyond the stack's own 4 s limit (`BTA_AV_RET_TOUT`); the next try follows at once, so one obligation ends after 18 s at most. A request the stack would not take is retried after 0.5 s. The count is `HANDOFF_FAILURES` in `HFP STATUS`. A suspend that lands after all three tries were given up counts as somebody's pause and is not undone.

## [F5](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f5) — Preserve ownership across SCO generations · High

- [x] Start a second call through `bt_duplex_audio_session_begin()` after the first call requests START and before STARTED. Assert the generation changed and the HFP reader remains off.
- [x] Separate A2DP binding identity from per-call state in `bt_hfp_manager_fd16.c`. Preserve outstanding requests, deadlines, retry counts and restart obligations on the same binding.
- [x] Trace reader ownership through late STARTED, re-suspend, timeout and second-call teardown. Replace the binding at the same MAC and at another peer. Assert no inherited restart or simultaneous ownership.

Evidence, `66b28703` (host): `test_f5_*` (6 cases) start the second call through `bt_duplex_audio_session_begin()`; all fail on the previous code. The binding is identified by a new counter, `a2dp_binding`, in the duplex snapshot. The new spy check also found that the restart was requested while the HFP reader still had the ring; the reader now stops first.

## [F6](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f6) — Preserve unrelated health reports · Medium

- [x] In `test_hfp_downlink_starvation.c`, inject a new DEGRADED reason between the old snapshot and clear. Repeat during raise and with FAULTED and stale sessions.
- [x] Put conditional health changes in `bt_duplex_state_core.c`. Validate peer, generation and current owner atomically. Update `bt_hfp_downlink_alert.c` and emit health events outside the lock.
- [x] Verify unrelated health text, error and event counts survive recovery and stop. Retain the 19/20 and 132/133 boundaries, zero-valued PCM, mute and both codec byte counts.

Evidence, `39f59784` (host): `test_hfp_downlink_starvation` 23/23, 7 new `test_f6_*`; 5 fail on the previous code with the same injection point. The no-transmit-frame-size report in `bt_hfp_downlink.c` had the same look-then-change pattern and uses the new function too; that file is device-only, so it is covered by the build, not by a test.

## [F7](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f7) — Honor explicit STOP during call setup · Medium

- [x] Reproduce STOPPED during HFP_FULL CONNECTING without a local suspend. Record the selected peer-only policy and its ambiguity alongside the original laptop workaround.
- [x] Propagate explicit STOP through `cmd_handlers_audio.c`, `bt_manager_ops.c` and the binding's handoff state. Handle an already stopped stream, pending suspend and in-flight START.
- [x] Test explicit STOP before and during setup, failed setup, normal hang-up and a subsequent manual START. Assert no automatic restart after an explicit pause. Separately test peer-only stops, mic-only calls and normal automatic resume.

Evidence, `66b28703` (host): `test_f7_*` (10 cases) and `test_bt_stop_and_start_reach_the_playback_handoff`. On the previous code STOP never reached the handoff; a STOP landing during call setup was followed by an automatic restart. **Policy:** the one proposed in the specification. A peer's stop during HFP_FULL call setup, with the stream playing and no STOP given here, is treated as the call's and undone afterwards (BlueZ peers do this). Limit against the original R2 guarantee: a pause the wearer makes on the headset in that short time looks the same and is undone too. After a STOP, only START or a new A2DP binding allows a restart; a stream the peer starts itself plays, but is not resumed after a call.

## [F8](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f8) — Quiesce timer producers before queue deletion · Medium

- [x] Pause an old expiry before it reads its identity. Arm a different target, release the old expiry and verify it cannot obtain the new operation's identity.
- [x] Capture immutable expiry identity and keep callback storage alive. Coordinate stop, initialization rollback and queue destruction in `bt_connection_manager.c`, `bt_manager.c` and `bt_app_core.c`.
- [x] Pause a producer before queue send, then stop and reinitialize. Verify no access after deletion, no stale delivery to the replacement queue and no rearm during shutdown.
- [x] Inject mutex allocation failure, queue refusal and failed timer rearm. Assert clean startup failure or visible, recoverable delivery failure. Verify successful subsequent startup and scheduling.

Evidence, `e460dcc2` (host): `test_f8_*` in `test_bt_reconnect_deferred` (4) and `test_bt_app_core_host` (2, the producer test uses a barrier, no sleep; clean under ASan and TSan). Design note: the timer has one callback argument, so an expiry is tied to its wait by the operation and its due time, stored together when the timer is armed, not by a per-arm object. An old expiry that finds a later operation armed acts only if that operation is itself due. The timer is never deleted.

## [F9](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f9) — Keep the newest AFH map · Medium

- [x] In `test_bt_afh.c`, defer a 71-channel map during a call. Interrupt its call-end submission with a 79-channel default request and repeat the default request. Compare the last submitted bytes with status.
- [x] Serialize submissions in `bt_afh.c` and recheck call state and desired revision. Reconcile after completion and retain failed work for retry.
- [x] Cover a second call starting during submission, a newer Wi-Fi report, identical requests and a controller failure. Verify final map, pending state, result and submission count.

Evidence, `0a84e6ff` (host): `test_bt_afh` 22/22, 7 new `test_f9_*`; 6 fail on the previous code. A refused map is retried at the next request or call end, not on a timer.

## [F10](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f10) — Repair clean S3 web installation · Medium

- [x] Reproduce the lock mismatch in a clean `esp_i2s_source/web` checkout with Node 24.22.2 and npm 11.19.1. Record the missing packages and select a supported toolchain.
- [x] Document the supported versions, regenerate `package-lock.json` and inspect dependency changes. Review any embedded bundle delta independently.
- [x] Add a clean install, web tests and build to `ci-i2s-source.yml` with the selected versions. Verify a fresh run without an install workaround or a skipped web step.

Evidence, `ded17bc3`: `npm ci` failed in a clean copy with Node 24.22.2/npm 11.19.1 and Node 26.13.0/npm 11.20.0, missing the three packages named in the specification. Supported release: Node 24 (`web/.nvmrc`). Lockfile: 3 packages added, 26 `@esbuild` 0.28.1 platform entries removed, no version changed. Bundle byte-identical (`4f52abd28d3f2952`). Clean copy with Node 24: install, 22/22 web tests, build. With Node 26, 17 of 22 web tests fail. The CI job `web` was added in the same commit; its first run is recorded under software verification.

## [F11](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f11) — Roll back a rejected explicit CONNECT · Medium

- [x] In `test_bt_manager_connection_pairing_events.c`, combine immediate CONNECT rejection and DISCONNECT. Check the stale flag and reproduce the extra stack disconnect.
- [x] Roll back only the failed request's connecting flag and target under the context lock in `bt_connection.c`.
- [x] Verify zero disconnect submissions after rejection, a successful later CONNECT and preservation of a newer or already established connection when an older call returns an error.

Evidence, `e460dcc2` (host): `test_f11_*` in `test_bt_manager_connection_pairing_events` (4); two fail on the previous code.

## [F12](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#f12) — Reconcile ACL roles · Medium

- [x] Trace both incoming acceptance calls in the ESP-IDF 6.1 production ELF. Compare `__wrap_btsnd_hcic_accept_conn`, `bt_link_keep_central_role()` and `bt_link_request_central_role()` with the original checklist's lines 203–212.
- [x] Document a role decision for first incoming, concurrent incoming, simultaneous paging and refused switches. Record the first-stream protection needed from the existing workaround.
- [x] Align the wrapper, link policy, role requests and docs. Test the decision logic where possible. Recheck compiled call sites, version guards and the mock build. Complete H2 and H3 before claiming device success.

Trace, production ELF of `66b28703`: `l2c_link_hci_conn_req` calls `__wrap_btsnd_hcic_accept_conn` at both places, and the wrapper passes role 1 (stay peripheral) every time. So the statement in the original checklist's finding 7 that links a peer opens are accepted as central does not hold for this binary: `bt_link_keep_central_role()` sets that wish, the wrapper overrides it. Its hardware runs did end up central on such links, which the accept command does not explain. `bt_link_request_central_role()` cannot correct it, because role switch is off in the link policy. The decision and any change wait for a hardware baseline.

**Role decision** (`bt_link_role.c`, `bt_acl_accept_role.c`), `024c317c`:

| Case | Role of this device |
| --- | --- |
| It opens the link | central; no switch offered (always true only since the fix below) |
| A peer opens it, nothing else going on | central, as part of the connection setup |
| A peer opens it with another link up or a page in progress | peripheral; the switch kills the new link and can take the first one with it |
| The peer is known not to support switching, or refuses | peripheral, and it stays that way |
| Later | nobody switches: role switch is off in the link policy, and the firmware does not ask |

What the hardware runs with kawa showed:

- The old request for the central role after the link was up could not work. The controller refused it (`0x080b`, command disallowed), Bluedroid never closed the request, and it held every call on that link: `HFP AUDIO START` timed out on the first peer-opened link after each boot. Request and bookkeeping removed (`4022ac50`).
- The "no switch offered" setting for links this device opens did not last either: Bluedroid turns the offer on again whenever a music stream closes (`bta_av_str_closed`). After the first link of a boot, kawa took the central role on 3 of 3 links the board opened. The connect request is now changed where it is sent (`__wrap_btsnd_hcic_create_conn`): central on 5 of 5, and 13 of 1,545 call packets lost (0.8%) after a reconnect.
- `L2CA_SetDesireRole(central)` at start-up did not last: `bta_dm_adjust_roles()` resets it when a profile connects or disconnects. Removed; the wrapper decides by itself.
- Uplink loss, mSBC, 7 to 10 s windows. Central: 0 to 1 packet per window in 5 windows. Peripheral: 0.0 to 1.2% in 5 windows, 23% once, and 100% in 12 windows in a row (role confirmed on kawa for 8 of them) of a bad state that a board reset did not clear for peripheral links and that was gone after kawa's adapter was restarted.
- Bluedroid itself calls `BTM_SwitchRole` when a second ACL joins an A2DP link (`bta_dm_adjust_roles`). With role switch off that could hold calls the same way. Not tested: it needs a second peer.

Decision logic: `test_bt_link_acl` (`test_accept_role`). Both call sites checked in the ELF; the ESP-IDF 6.1 guard and the Unity (mock stack) build are kept. Device success is claimed only for the cases above; the second-peer cases are open under H3.

## Software verification

Use a disposable checkout of the candidate revision. The Unity build rewrites its own sdkconfig and the web build embeds a generated file. Run each block from the repository root in a fresh shell. Use the existing root Python environment. In a disposable clone, set `REPO_VENV` to the absolute path of the original checkout's `.venv` before running the host checks.

- [x] Run the full Bluetooth host suite and all existing Bluetooth and HFP sanitizer scripts. Confirm the new regressions ran.

```bash
set -e
. "${REPO_VENV:-.venv}/bin/activate"
host=esp_bt_audio_source/test/host_test
cmake -S "$host" -B "$host/build_host_tests"
cmake --build "$host/build_host_tests" --parallel "$(nproc)"
ctest --test-dir "$host/build_host_tests" --output-on-failure
cd esp_bt_audio_source
for script in tools/run_bt_*_test.sh tools/run_hfp_*_test.sh
do
    bash "$script"
done
```

- [x] Verify the S3 host, sanitizer, gate and web checks. Require npm to be present and confirm the web tests actually ran.

```bash
set -e
. "${REPO_VENV:-.venv}/bin/activate"
node --version
npm --version
(cd esp_i2s_source && ./tools/verify_host.sh)
git diff --exit-code -- esp_i2s_source/web/package-lock.json
```

- [x] Build all three images without flashing. Inspect the configuration diff and check the real stack and wrapper symbols in the production map and ELF.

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
git diff --stat
```

- [x] Record commit, tool versions, test counts, failures and CI links for the same revision. Include the real-stack boundary checks, Unity link and clean web job. Reconcile the 11 earlier checklist gaps with the new evidence.

Results for `024c317c`, clean clone, all three blocks (script order changed so independent parts ran side by side):

| Check | Result |
| --- | --- |
| Bluetooth host suite | 110 of 110 programs; all 27 `test_f4/f5/f7_*` cases and `test_bt_hfp_manager_handoff` ran |
| Bluetooth and HFP sanitizer scripts | 17 of 17 |
| S3 `verify_host.sh` | strict, ASan, UBSan 31 of 31 each; web 22 of 22; lockfile unchanged |
| Images | production 1,032,864 bytes, Unity 421,136, S3 1,849,760; production `sdkconfig` unchanged, only the Unity project rewrote its own |
| Real stack in the production map and ELF | Bluedroid objects present, no stub objects; both accept calls go to the wrapper |
| Failures | none in this run |

Tools: ESP-IDF v6.1, CMake 4.0.3, GCC 14.2.0 (host), Node 24.22.2, npm 11.19.1.

CI for the same revision, all green: [host tests](https://github.com/ekkus93/esp32_btaudio/actions/runs/52140444235), [device build](https://github.com/ekkus93/esp32_btaudio/actions/runs/52140444250), [S3 with clean web job](https://github.com/ekkus93/esp32_btaudio/actions/runs/52140444234), [BBGW](https://github.com/ekkus93/esp32_btaudio/actions/runs/52140444249).

One sanitizer script (`run_bt_a2dp_binding_lifecycle_test.sh`) failed once when all 17 ran in parallel and passed every time on its own; it shares the host build folder with the others. Run it by itself.

The 11 earlier checklist gaps (lines of the original checklist):

| Lines | Now |
| --- | --- |
| 27, 28, 29 (handoff) | closed by F4, F5, F7 on the host; calls with kawa confirm the normal, short, back-to-back and STOP cases |
| 39, 40, 41 (cancellation) | closed by F1, F2, F3, F8, F11 on the host |
| 53 (underrun alert) | closed by F6 on the host |
| 72, 76 (retry budget) | closed by F1, F2, F3 on the host |
| 152, 155 (hardware) | **still open**, as H1 and H2 |

## [Hardware and unresolved observations](PR5_DUPLEX_AUDIT_FIXES_SPEC.md#hardware-and-unresolved-observations)

Obtain explicit confirmation before flashing either board or writing to the WROOM-32 serial port. Record firmware revision, board, peer, codec, time-stamped logs, audio evidence where applicable and limitations. Keep unobserved conditions open.

- [ ] **H1 · Handoff** — On a physical headset, capture suspend request → SCO close → suspend event in that order. Repeat with SCO close after suspension. Count requests and actual starts, and listen for gaps or duplicate starts. Repeat with explicit STOP before and during setup and with two consecutive calls.

  Partly done, kawa, `14145d9b`: normal, short (0.6 s) and two back-to-back calls each resumed the music once within 0.3 s; with STOP during a call or just before it, the music stayed off until START. The first run found a gap in F4, fixed in `14145d9b`: a call that timed out left the music paused, because the start and stop code set the call state without telling the handoff (`test_bt_hfp_manager_handoff`, 4 cases, 3 fail before). That fix was not seen on the board, as the timeouts stopped with the F12 change. Open at that point: a physical headset, the suspend → SCO close → suspend event order, and listening.

  Headset LG HBS750, mSBC, `206edbd3`: 6 calls (normal, short 0.6 s, two back to back, STOP during, STOP just before): one suspend and one restart per call, music back within 0.2 s, none after STOP until START, no handoff failure. Then 14 short calls in a row: 14 connected, 14 resumed. One call with a tone: 7 of 1871 uplink packets lost (0.4%). Still open: SCO close between suspend request and suspend event (the headset confirms the suspend within about 50 ms, so it did not occur). Listening (project owner): call tone a little static, tone after the call solid, no complaint about gaps or double starts; the tone before the call was choppy, see "Choppy music" below.
- [x] **H2 · ACL loss** — Cause an abrupt supervision timeout during streaming. Record the reason and event order. Reconnect the same headset without a prior suspend, verify a fresh sniff-disable call and have a second peer join and leave without disrupting the stream.

  Partly done, kawa (`9ae00497` and the role fix after it): Bluetooth cut during music, reason 0x15 (kawa signs off when it is switched off, so this was not a supervision timeout). Order: link closed, stream stopped, A2DP disconnected, reconnect started. After a 10 s cut (2 of 2) the second try connected, sniff was blocked again without a prior suspend, and the music started by itself; the tone after it was clean. Headset: 20 minutes of tones, never lost. Open: a silent loss (0x08), the headset, the second peer.

  Second peer, kawa streaming, arisu (Realtek) joining: refused cleanly, left again after 4 s; kawa's stream did not stop and no packet was dropped. In a call: 4 of 1,364 packets lost while arisu joined and left, 1 of 937 before, 3 of 938 after. The silent loss and the headset follow.

  Headset (LG HBS750) carried out of range during a tone, build `7813aea4`: link closed with reason 0x08 (supervision timeout), stream stopped, A2DP disconnected, reconnect started, in that order. Two faults found:

  - None of the five tries reached it. It answers a page only after 2.8 to 3.7 s (6 of 6 manual connects), and tries paged for 2.56 s. Tries 2, 4 and 5 now page for 5.12 s; 1 and 3 stay short so that another device can get in (`test_a_round_has_short_and_long_pages`).
  - A half-open link lost at the edge of the range (0x08) was taken for a peer that cannot stand the central role (see H3 Roles), and the headset was accepted as peripheral from then on. A supervision timeout no longer counts (`test_accept_role_is_learned_from_a_dead_link`).

  A manual CONNECT afterwards streamed at once, with sniff blocked again without a prior suspend.

  Second range loss, build `c6a9fba8`: 0x08 again, and the board then stayed in "connecting" for more than six minutes. The headset called in while the board paged it; its link came up, then the board's page failed and Bluedroid applied that failure to the link that was up. It forgot the link, the controller kept it, every new try got "connection exists", and no failure was reported. Such a failure is no longer passed on (`__wrap_btm_acl_connected` in `bt_acl_accept_role.c`; device only, no host test). Provoked with kawa: 4 of 4 links kept, 3 of them with music at once; the fourth carried no data at all and ended with 0x08 after 30 s, after which kawa connected. So the worst case is about 30 s, not for ever.

  Third range loss, build `0ac88185`, all criteria met. 0x08 at 259.87 s; stream stopped, A2DP disconnected, reconnect started. The first try (short) failed, the headset called in right after it and music ran again 9.7 s after the loss, without help. Tone after it: no dropped packets. Then a fresh hands-free link and mSBC call, with sniff blocked and no prior suspend: 10 of 1,869 packets bad (0.5%); music resumed by itself after the call. Second peer joining and leaving: done with kawa, above.

  Not exercised in this run: a long try reaching the headset (it called first), and both calling at once.
- [x] **H3 · Reconnect** — With two peers, capture target addresses, timeout settings, takeover, cancellation, five failed ordinary pages, no sixth and a later successful connection. Include an incoming connection racing boot.

  Seen once, `98a11d8e`: kawa connected in while the boot connect was running; the link was replaced about 10 s later and streaming resumed without help. Open: the rest.

  Kawa off for 32 s: five tries, 6.6 s apart, then "Max reconnection attempts reached", no sixth in the following minute, and a later CONNECT worked. So a device that stays away for more than about 33 s has to connect by itself or be connected by hand. Open: two peers, takeover and cancellation.

  Two peers (kawa, arisu). Three faults found and fixed:

  - CONNECT to another device while the board was trying to get the previous one back was answered `OK|CONNECT|INITIATED` and then lost: the tries for the old device went on. The stack takes one open at a time and silently drops a second. CONNECT now ends the old tries and, with a page running, follows when it has ended (`test_bt_reconnect_routing`, 5 cases). Board: 3 of 3, with CONNECT during a page, after DISCONNECT during a page, and between tries. A connect that has to follow gets up to five tries, a direct one gets one. With a third device already connecting, CONNECT is refused.
  - A device that took over could lose its hands-free link: the stack reported it while the session was still the previous device's, and the session never learned of it (`WRONG_PEER=1`, `ILLEGAL=1`; HFP CONNECT then hung, HFP DISCONNECT did nothing). It is now remembered and handed to the new session (`test_bt_hfp_ag`, 3 cases). Board: same early report, link kept.
  - See the next item for the third.

  Takeover while the board retries the other device, first 3 of 5. Looked into with 34 more tries at different points of the retry cycle, two causes:

  - The retry fell due in the 0.25 s in which kawa's accepted link was being set up. The controller refused the page (`Conn Limit Exceeded`), kawa's link came to nothing, and when kawa got in 7 s later it had no music. Seen once in 10 tries. Fixed: no attempt starts while an incoming link is being set up, for at most 10 s (`test_bt_reconnect_routing`, 2 new cases). Not seen again in 24 tries, but none of these fell into that moment, so the wait itself is only shown by host tests.
  - The board cannot hear a page while it pages itself (2.6 s), and otherwise listens for 11 ms every 1.28 s, the stack's default. A page of 5.1 s that overlaps the board's own can go unheard; seen once in the 24. The next try gets in. Not changed.

  The other miss of the 24 was the known dead link after closing from both ends (0x22), brought on by the test script. The two misses of the first five were not logged closely enough to say which cause they had.
 Open: a race at boot (seen, see the end).
  Boot, build `0ac88185`, seven restarts, the board calling kawa each time:

  | Connecting in | Result |
  |---|---|
  | kawa (2) | connected, music; the board's page got through first |
  | arisu, 0.5 s after the restart command | arisu connected, music; attempt to kawa abandoned |
  | arisu, 1.0 s (2) | both links came up, arisu gave up after about 4.5 s; two tries to arisu failed, then the board went on trying kawa |
  | both, 1.0 s | kawa connected, arisu refused, music not disturbed |
  | both, 0.3 s | kawa and the board called each other: link kept, music, the board's page failure 4.5 s later ignored |

  Five tries with the new lengths, arisu switched off: pages of 2.56, 5.17, 2.56, 5.11 and 5.11 s, each 4 s after the one before, 40.7 s from the loss to "Max reconnection attempts reached", no sixth in the 14 s after it, and a later CONNECT to kawa worked.

- [ ] **H3 · Roles and authentication** — Compare requested and negotiated roles before and after F12 for incoming, outgoing, concurrent and manual reconnects. Measure call quality and streaming continuity. Investigate any 0x05 authentication failure separately using the event trace.

  Partly done: see the F12 results. Open: concurrent peers and the 0x05 failure, which did not recur.

  **F12 regression, fixed.** arisu could not connect to an idle board at all: accepted as central, its link was dead 4 of 4 times and no profile opened; as peripheral it works. The board now learns this: a link accepted as central that ends after 5 s or more without a profile makes it accept that peer as peripheral until the next restart (`test_bt_link_acl`). Board: first try dead, second and third connected. So such a device needs a second try after each restart. kawa is still accepted as central, confirmed by kawa's own view.

  The log's "ACL role is" came from Bluedroid, which notes the role it wished for. For links accepted as peripheral it could say central; corrected. Open: 0x05, not seen.
- [ ] **H3 · Profileless ACL** — Close the first peer's profiles while its ACL remains. Try CONNECT to a second peer before and after ACL release. If SDP fails, implement and verify a bounded wait or a clear busy response.

  Seen, kawa to headset: `DISCONNECT` closes music only. While the hands-free link stayed up, CONNECT to the headset failed at once (`Conn Limit Exceeded`, 6 of 6), and `HFP DISCONNECT` was refused because it looked for the music peer. Fixed: it now closes the link of the session's peer (`test_hfp_disconnect_works_after_music_is_gone`); on the board kawa's ACL was gone within 0.3 s and the next CONNECT paged the headset. Open: an ACL that stays with no profile at all.

  With kawa's hands-free link still closing (31 s, see "Closing a link from both ends"), five opens to arisu failed at once with `Conn Limit Exceeded` and used up all tries. Now an open waits until the other device's link is gone, for at most 35 s and without using up a try; this holds for CONNECT and for the automatic tries. While another device's hands-free link is up, or another device is connecting, CONNECT answers `ERR|CONNECT|BUSY|OTHER_DEVICE` (`test_bt_reconnect_routing`, 4 new cases; `test_hands_free_link_of_another_device`). Board, kawa: busy answer with the hands-free link up; CONNECT 0.1 s after HFP DISCONNECT waited 0.5 s for the link to go and then paged, with no `Conn Limit Exceeded`. Open: the 31 s close itself was not reproduced with the new build, and the second device was switched off, so the page after the wait had nobody to answer it.
- [x] **H4 · Playback** — Repeat raw SCAN under playback on the laptop and headset. Capture feed holds, heap minima, gaps and endpoint selection. If starvation recurs, fix it and repeat the same sequence.

  Laptop part done, kawa. Starvation recurred: 4 of 5 scans during playback gave 266 to 423 feed holds each, right after boot, after calls and after a reconnect. Fix (project owner's decision): SCAN is refused with `ERR|SCAN|BUSY|AUDIO_ACTIVE` while music plays, a call is up or changing state, or music paused for a call has not restarted. Same sequence repeated: refused during music (4 of 4), during a call and right after it; 0 feed holds in the 5 s after 3 of the 4 refusals during music, and one 1 s burst of 21 holds starting 2 s after the other, cause not known. With the music stopped the scan ran, found a device, and START brought the music back. Host: `test_bt_scan`, `test_bt_duplex_policy` (`test_audio_busy_*`), `test_integration_flows`. Headset, `206edbd3`: SCAN during music refused, 0 feed holds. Two 10 s tones without a feed hold. Not covered: music that starts while a scan is already running.
- [x] **H5 · HFP connection** — Inject service-level connection timeout with no report and with a late report in host tests. Verify bounded recovery and a successful later request. Record device evidence separately if the slow connection recurs.

  `98a11d8e`, host: 5 new cases in `test_bt_hfp_connection` (19). After a timeout with no report the next request is refused for 10 s and then goes out; no disconnect is made up, and a late report still settles the state. The slow connection did not recur on hardware.
- [x] **H5 · Downlink** — Starve the actual playback ring, then restore valid samples. Compare CVSD and mSBC audio, padding, `STATS_DL5` and health transitions. Confirm an unrelated degradation survives recovery.

  `d98bf99a` plus a temporary probe (not committed) that pauses the playback producer for 1.5 s; kawa, sound recorded there. Per codec, once during a tone and once on the live S3 input:

  | | mSBC | CVSD |
  |---|---|---|
  | Silent frames per starvation | 190, 183 | 192, 187 |
  | Partial frames per starvation | 1 | 1 |
  | `STATS_DL5` alerts | 1 each | 1 each |
  | Health | DEGRADED/TIMEOUT, then OK/RECOVERED 2.2 to 2.3 s later | the same |
  | Recording | tone, 1.4 s silence, tone | the same |

  Unrelated degradation (probe variant that discards audio, both codecs): set before or during a starvation, it was still there after the alert had cleared, with no RECOVERED event from the alert.

### Found while testing, not on the list

- **Music did not always start after a reconnect. Fixed by a lower limit** (project owner's decision). With A2DP and HFP connected and idle, 22 to 24.7 KB of DRAM is free now (38 KB when the limit was set), and `bt_start_audio` refused at 24 KB, also for an explicit START. It now refuses at 18 KB. Kawa: music started by itself after 6 of 6 reconnects, and resumed after each of 4 calls; lowest free heap over the calls 5.3 KB, against 5.5 to 6.1 KB with the old limit.
- **Closing a link from both ends at once can hang for 31 s** and leaves kawa refusing connections until its adapter is restarted (seen twice; it does not happen every time). Closing from the board only: gone within 1.2 s, 5 of 5. A wake-up lost to a crossing sniff request is now repeated (`024c317c`, `test_bt_link_sniff`; seen working once), which does not cover this case.
- **Lowest free heap 1.6 to 2.6 KB**, five sessions, no failed allocation at those moments and no leak. It comes with calls started in quick succession, not with a single call (5.3 KB). Which allocation takes it is not known.
- **Choppy music (headset), fixed.** Heard by the project owner. Two causes. (1) Packets waiting for the radio were shrunk in place and split the large free block: 17 KB free, largest block 4,096 bytes, a packet needs 4,112; 30 packets lost in a 10 s tone. (2) Below the heap reserve the data callback answered 0; the stack books those frames as owed and makes them up in a burst, which filled the queue again. After one radio disturbance this went on until the stream was restarted (about 200 holds per 10 s tone; 0 after STOP and START). Now each packet moves to a buffer of its own size when it is queued, and is dropped there if the heap is low. Host: `test_bt_a2dp_tx_shrink`, `test_a2dp_data_callback_diagnostics`. Headset: 8 tones of 10 s after 10 calls, no packet lost. Open: no radio disturbance occurred in those runs, so recovery from one is not yet seen on the board; listening.
- While a call is being set up its buffers take the heap under the reserve, so music falls silent until the call starts. Normally well under a second; the first call after a connect took the headset 3 to 5 s.
- **A live source that comes back with nothing queued recovers slowly.** With the probe variant that discards audio instead of pausing it, the playback ring restarts empty and the source only delivers in real time, so there is no reserve: single short frames (10 to 14) for 4 to 5 s, and the alert clears only after them. Not changed.
- **Crossed connection at boot, not recovered once.** kawa connected in while the board was paging it; the link was closed after 4 s (reason 0x16) and kawa did not answer the five tries that followed. `CONNECT` about a minute later worked. In the earlier case (H2) it recovered without help.
