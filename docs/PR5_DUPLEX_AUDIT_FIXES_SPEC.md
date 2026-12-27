# PR #5 — Duplex audit fixes

[Implementation checklist](PR5_DUPLEX_AUDIT_FIXES_TODO.md) · [PR #5](https://github.com/ekkus93/esp32_btaudio/pull/5) · [Audited revision 76d25d70](https://github.com/ekkus93/esp32_btaudio/commit/76d25d703d52b58d267cb2eba10983ffe40850fc)

**Status — Proposed.** This follow-up covers F1–F12 from the second review. The [original spec](PR5_DUPLEX_REVIEW_FIXES_SPEC.md) still applies. The [original checklist](PR5_DUPLEX_REVIEW_FIXES_TODO.md) records earlier results. Its line numbers below refer to the audited revision.

The audit verified 30 of 41 checked items. Five were partial and six contradicted their requirements. The following table identifies all 11. F9–F12 extend the review beyond those items.

| Original task | Incorrect lines | Partial lines | Follow-up |
| --- | --- | --- | --- |
| R2 playback handoff | 27, 28 | 29 | F4, F5, F7 |
| R3 cancellation | 39, 40 | 41 | F1, F2, F3, F8, F11 |
| R4 downlink health | 53 | — | F6 |
| R6 retry budget | 76 | 72 | F1, F2, F3 |
| Hardware | — | 152, 155 | H1 and H2 below |

F1–F5 are high priority. F6–F12 are medium priority. F7 needs a policy decision, F8 is a risk found by inspection and F12 concerns the difference between the documented and compiled role policy. Host reproductions establish event ordering and software effects. Physical outcomes require separate evidence.

Bluetooth source names below are relative to [bt_manager](../esp_bt_audio_source/components/bt_manager/). Command handlers are in [command_interface](../esp_bt_audio_source/components/command_interface/).

## F1

### Make disconnect final across page setup and submission

In `bt_connection_manager.c`, clearing the target during short-timeout setup returned before the worker opened and then closed a connection. The short timeout remained active. Checking the cancellation sequence only after the open misses this window.

- Serialize page-timeout changes, actual open submission and cancellation. Keep the reconnect state lock out of stack calls. Revalidate the round, operation, target and cancellation state after setup. Prevent a clear from completing between validation and submission.
- Count an attempt once when calling the stack, including an immediate rejection. Cancelled preparation costs nothing. Close an already accepted open once and retain enough identity for F2.
- Track the last successful timeout submission separately from the desired setting. An old completion cannot override a newer restore. On failure, expose the error and retain a recoverable state. Never report a successful restore on failure.

**Acceptance** — For ordinary and takeover work, no cancelled open starts after a successful `DISCONNECT` response. Cancellation before submission produces zero opens. The final stack setting is the default, including when setup and restore finish out of order.

## F2

### Reject late success after cancellation or shutdown

`bt_connection_manager.c` currently treats a late CONNECTED as a new success. A subsequent DISCONNECTED can start another retry round. Coordinate `bt_events_a2dp.c`, the binding, manager and shutdown paths before publishing success.

Retain the cancelled attempt through its terminal event. Check lifecycle, peer and available handle identity. When callbacks cannot distinguish two same-peer attempts, serialize reuse until the old attempt is resolved. A late success must take the close path without double-closing, auto-starting, restoring the target, notifying success or writing the last-peer MAC to NVS. Stop accepting connection work before profile teardown. Preserve legitimate subsequent connections.

**Acceptance** — After either clear or stop, inject CONNECTED then DISCONNECTED for the old attempt. Observe zero new timers, pages, persistence writes or playback starts. After restart, accept a fresh explicit request to the same MAC and a valid incoming connection from another peer.

## F3

### Route incoming CONNECTING through the production callback

`bt_events_a2dp.c` logs CONNECTING without telling the reconnect manager. Forward a validated transition so a pending retry or the first boot page waits for the incoming connection. Ignore stale handles and keep an outgoing attempt's own CONNECTING from becoming a competing incoming attempt.

**Acceptance** — Incoming CONNECTING before boot work or during a wait produces zero overlapping opens. Success ends the round. Failure resumes the held operation once with the remaining budget. Preserve five ordinary submissions, two candidate submissions, the 4 s and 1.5 s waits, candidate freshness and the full timeout on the first boot page.

## F4

### Bound the wait for media completion

In `bt_hfp_manager_fd16.c`, a successful START acknowledgment without STARTED left one request pending and zero failures through 100 refreshes. Submission, acknowledgment and observed playback state are separate events.

Give START and SUSPEND a documented completion deadline and a wakeup independent of policy input changes. Scope the deadline to the binding and request. Reconcile the current audio state before retrying. A matching state may arrive before the ACK. ESP-IDF 6.1 ACKs carry command and status only, so serialize outstanding commands and do not assume an ACK identifies a peer or request.

**Acceptance** — Immediate errors, negative ACKs, missing ACKs and missing state events settle without another unrelated event. Preserve the three-submission cap per obligation. Count and expose failures. On exhaustion leave the pending state, keep reader ownership safe and allow a later explicit operation. Late callbacks and expired timers cannot restart a different stream or duplicate a completed action.

## F5

### Preserve media ownership across calls on the same stream

`bt_hfp_audio_control.c` begins a new audio session for each call. `bt_duplex_state_audio.c` advances the SCO generation. Resetting all policy state at that boundary loses a pending A2DP resume.

Keep the media request, restart obligation, retry count and deadline tied to the live A2DP binding. Reset call-specific state separately. A replaced binding, even at the same MAC, inherits no old obligation.

**Acceptance** — Start a second real audio session after START but before STARTED. Keep the HFP reader off while START is pending. If A2DP resumes during the new full-duplex call, suspend it once and wait for observed relinquishment before enabling HFP. Cover timeout, call end and binding replacement. At most one reader may own playback at any transition.

## F6

### Change underrun health only while the alert owns it

`bt_hfp_downlink_alert.c` currently reads a snapshot and updates health later. A different DEGRADED reason arriving in between can be erased. In `bt_duplex_state_core.c`, check generation, peer, severity and alert ownership and perform the change under one state lock. Emit events after releasing it.

**Acceptance** — Raise only from OK. Recovery or session stop clears only the same alert. A replacement reason, including another DEGRADED report, survives. Preserve FAULTED, stale-generation rejection, 20 underruns to raise and 133 clean frames to recover. A rejected transition emits no false health change.

## F7

### Respect an explicit pause during call setup

A STOPPED event during HFP_FULL setup triggered a restart even without a local suspend. Some peers also pause automatically at this point, as documented at original line 190.

Carry explicit STOP intent from `cmd_handlers_audio.c` through `bt_manager_ops.c` into the binding's handoff state. Cancel automatic restart and its retries even if the stream already appears stopped. Reconcile any START already in flight. Only a fresh play request or binding replacement should clear the explicit pause.

**Proposed policy** — Keep the existing automatic resume for an otherwise unexplained peer stop during HFP_FULL setup when the stream was playing and no explicit pause is known. Treat a known independent pause as authoritative. Timing alone cannot reveal peer intent. Record the final choice and its limits against the original R2 guarantee.

**Acceptance** — An explicit pause before or during setup leaves playback stopped after call success or failure. A locally suspended stream resumes exactly once when eligible. Test the ambiguous peer-only case separately under the documented policy.

## F8

### Keep timer callbacks within the queue lifetime

In `bt_connection_manager.c`, a delayed callback reads the current operation ID. In `bt_app_core.c`, a producer can pass the queue check before shutdown deletes the queue. No device crash was established.

Bind immutable operation identity to each timer arm. Stop new dispatches and rearming during shutdown. Quiesce in-flight timer producers before freeing the queue or reusing callback storage, including initialization rollback. Keep expiry nonblocking. Propagate mutex allocation failure to startup and unwind cleanly.

**Acceptance** — An old expiry cannot borrow a new token, post to a deleted queue or restart a stopped timer. Dispatch failure retries only valid work. If rearming also fails, report the failure and leave the round recoverable. No unlocked fallback on initialization failure.

## F9

### Apply the newest Bluetooth channel map

In `bt_afh.c`, an old deferred map reached the controller after the newer default request. Status reported 79 channels and nothing pending while the last submitted map had 71.

Serialize controller submissions from command and HFP paths. Recheck the desired revision and call state before submission. After completion, reconcile the newest request. Defer changes during a call and keep failed or superseded submissions from suppressing required work.

**Acceptance** — After overlapping updates settle, the last successful controller submission matches the desired map. A failure remains visible and retryable. An identical request is suppressed only when already satisfied or correctly queued. Verify actual submitted bytes and status.

## F10

### Make the S3 web build reproducible

With Node 24.22.2 and npm 11.19.1, `npm ci` in [esp_i2s_source/web](../esp_i2s_source/web/) reported missing `@emnapi/core` and `@emnapi/runtime` 1.11.3 and `@emnapi/wasi-threads` 1.2.3. The audit's 22 passing web tests followed a temporary lock refresh.

Document a supported Node/npm pair, regenerate and review the lockfile with that pair and exercise a clean install in [S3 CI](../.github/workflows/ci-i2s-source.yml). Keep the existing firmware build and embedded web bundle checks.

**Acceptance** — A clean checkout installs with `npm ci`, runs web tests and builds the bundle without repairing the lockfile. Record tool versions and review any generated bundle change separately.

## F11

### Roll back an immediately rejected manual connection

`bt_connection.c` marks the target as connecting before submitting an explicit CONNECT. An immediate error leaves a phantom open. Roll back the flag and address under the context lock only if the failed request still owns them.

**Acceptance** — CONNECT fails synchronously, then DISCONNECT succeeds with zero stack disconnect calls. A subsequent valid request succeeds. An older failure cannot erase a newer request or an established connection. Keep delayed SDP failures separate from this path.

## F12

### Reconcile incoming ACL role policy with the production binary

Original line 203 describes accepting incoming links as central. The ESP-IDF 6.1 production ELF routes both acceptance calls through `bt_acl_accept_role.c`, which forces peripheral. `bt_link_role.c` restricts role switching. The requested role alone does not establish the final negotiated role.

Define the intended behavior for a first incoming peer, a second peer joining a stream and a peer arriving during paging. Account for the original headset-drop workaround before changing the wrapper. Align the wrapper, default policy, later role requests and documentation. Preserve stack-version guards and the mock image.

**Acceptance** — Inspect both compiled call sites and record requested and negotiated roles on hardware. A second peer is accepted or refused cleanly without losing the first stream. Exercise calls and playback in the resulting roles. Document any fallback when a switch is refused.

## Hardware and unresolved observations

Keep these checks separate from software acceptance. Historical observations are leads for investigation. Record the tested revision, setup and outcome. If a problem recurs, capture the failing sequence, fix it and repeat the same test. Leave inconclusive cases open.

| ID | Required evidence |
| --- | --- |
| H1 | Physical headset, call end observed **between** suspend submission and the suspend event, plus a call ended after suspension. Confirm one audible resume per eligible call and none after explicit STOP. Earlier tests missed the exact window. |
| H2 | Abrupt streaming ACL loss through supervision timeout, same-headset reconnect and a second peer joining and leaving. Verify fresh sniff suppression and uninterrupted playback. Earlier laptop losses were announced with reason 0x15. |
| H3 | Recheck two-peer retries and cancellation, the isolated boot authentication failure (0x05), manual peripheral roles and a second CONNECT while the old ACL has no profiles. Distinguish controller limits from application retries. Define a bounded wait or an explicit busy response if the SDP failure recurs. |
| H4 | Repeat raw SCAN during playback after the buffer changes. Measure feed holds, heap and audio gaps. If it still starves, defer scanning or make interruption explicit. Repeat laptop and headset playback with the current endpoint configuration. |
| H5 | Exercise an HFP service-level connection timeout with no terminal report, then a late report. Establish a bounded recovery path that permits a new request without inventing a disconnect. Recheck real playback-ring starvation and recovery on CVSD and mSBC where supported. Idle I2S can supply valid silence. |
