#!/usr/bin/env python3
"""
Consolidated runner for flashing and capturing Unity test output.

Behavior:
- Builds the test image (using `idf.py build`),
- Flashes and monitors the target (`idf.py -p <port> flash monitor`),
- Captures monitor output to `build/one_run_unity.log`,
- Watches for deterministic completion markers (numeric Unity summary,
  `TEST_RUN_COMPLETE: ...`, or conservative `Auto-run of tests completed`) and
  exits with an appropriate status code.

This script attempts to source the user's ESP-IDF environment script (EIM's
`activate_idf_<ver>.sh`, or a legacy `export.sh`; see idf_env.py) when `idf.py`
is not found on PATH (convenience for interactive shells).
"""

import argparse
import errno
import os
import pty
import re
import shlex
import signal
import subprocess
import sys
import threading
import time
import shutil
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import idf_env  # noqa: E402

# Write a short invocation marker so callers can detect that this script started
# even if their stdout/stderr capture swallowed output. Appends lines to
# <repo>/tmp/run_unity_invocations.log with timestamp, pid and argv.
try:
    _inv_log = Path(__file__).resolve().parents[2] / "tmp" / "run_unity_invocations.log"
    _inv_log.parent.mkdir(parents=True, exist_ok=True)
    try:
        with open(_inv_log, "a", encoding="utf-8") as _fh:
            _fh.write(f"{time.time()} PID={os.getpid()} ARGV={shlex.join(sys.argv)}\n")
    except Exception:
        # best-effort only
        pass
except Exception:
    pass

# Track the start of Unity output so we only parse the latest block when computing
# PASS/FAIL at the end of the run.
UNITY_START_RE = re.compile(r"^\s*-----\s*UNITY(?:\s+TEST)?(?:\s+START)?\b", re.IGNORECASE | re.MULTILINE)
# Broad summary detection: Unity prints several different summary markers across
# versions and user code (RUNNING TESTS, TEST SUMMARY, OK, PASS/FAIL, Tests: N)
UNITY_SUMMARY_RE = re.compile(r"(RUNNING TESTS|TESTS? SUMMARY|^\s*OK\b|\bPASS(?:ED)?\b|\bFAIL(?:ED)?\b|Tests:)",
                              re.IGNORECASE | re.MULTILINE)
UNITY_RESULT_RE = re.compile(r"(?P<total>\d+)\s+Tests?\s+(?P<fail>\d+)\s+Failures?\s+(?P<ignored>\d+)\s+Ignored",
                             re.IGNORECASE)
# Final completion markers printed by test_main once *all* suites are finished.
RUN_COMPLETE_RE = re.compile(
    r"(ENTERING IDLE LOOP - TESTS COMPLETE|======== OVERALL TEST SUMMARY ========"
    r"|----- UNITY TEST COMPLETE|ALL TESTS COMPLETED)",
    re.IGNORECASE)
# Explicit deterministic marker emitted by the device-side test runner. When
# present we should treat this as a definitive signal to stop the monitor and
# consider the run finished.
TEST_RUN_COMPLETE_RE = re.compile(r"TEST_RUN_COMPLETE:\s*(\d+)\s+(\d+)\s+(\d+)", re.IGNORECASE)
# Some test apps emit a human-friendly completion line when auto-running tests.
# `test_app2` prints "Auto-run of tests completed" before (in some cases) crashing
# or rebooting; treat that as a deterministic completion marker so the runner
# doesn't wait for a numeric Unity summary that may never appear.
AUTORUN_COMPLETE_RE = re.compile(r"Auto-run of tests completed", re.IGNORECASE)
# Patterns that indicate the ESP32 has rebooted / booted. Monitor should stop after we
# see a boot banner following test completion so CI/runners don't need to manually stop.
# Include generic 'ets' (month varies), 'rst:', hard reset lines and the monitor header.
BOOT_BANNER_RE = re.compile(
    r"(ESP-IDF|rst:|\bets\b|Chip is ESP32|Hard resetting via RTS|--- esp-idf-monitor)", re.IGNORECASE
)
WATCHDOG_RE = re.compile(
    r"(task[_ ]wdt|watchdog got triggered|Reset (?:\w+ )?due to WDT|WDT reset|WDT in task)", re.IGNORECASE
)
ANSI_ESCAPE_RE = re.compile(r"\x1B\[[0-9;]*[A-Za-z]")


def find_export_sh():
    """Return the script that activates an ESP-IDF environment, or None.

    Despite the name this also finds EIM's activate_idf_<ver>.sh (ESP-IDF 6.x);
    see idf_env.py for the selection order.
    """
    return idf_env.find_idf_env_script()


def idf_available():
    return shutil.which('idf.py') is not None


def make_shell_cmd(args_list, export_sh=None):
    """Return a command suitable for subprocess when `idf.py` may not be in PATH.

    If `export_sh` is provided, wrap the command in `bash -lc " . export_sh && idf.py ..."`.
    Otherwise return the raw list for direct execution.
    """
    if export_sh and not idf_available():
        # join args correctly with quoting for bash -lc
        cmd = ' '.join(shlex.quote(a) for a in args_list)
        shell_cmd = ['bash', '-lc', f". {shlex.quote(export_sh)} && {cmd}"]
        return shell_cmd
    else:
        return args_list


def tail_process_output(proc, stdout_stream, logfile_path, stop_event, summary_event, boot_event,
                        test_complete_event, watchdog_event, reboot_event):
    """Read process stdout line-by-line, write to logfile, and signal when summary seen."""
    tests_started = False
    boot_after_start = 0
    with open(logfile_path, "ab", buffering=0) as fh:
        while True:
            try:
                line = stdout_stream.readline()
            except OSError as exc:
                if exc.errno in (errno.EIO, errno.EBADF):
                    break
                raise
            if not line:
                if proc.poll() is not None:
                    break
                time.sleep(0.05)
                continue
            fh.write(line)
            fh.flush()
            try:
                decoded = line.decode('utf-8', errors='replace')
            except Exception:
                decoded = str(line)
            if UNITY_START_RE.search(decoded):
                tests_started = True

            # If we see an explicit run-complete marker, set the summary flag.
            if RUN_COMPLETE_RE.search(decoded):
                print("[run_unity DEBUG] RUN_COMPLETE_RE matched in monitor output", file=sys.stderr)
                summary_event.set()

            # Treat explicit numeric Unity result or an explicit OK line as an
            # indicator that the test run has completed. Avoid using the broad
            # UNITY_SUMMARY_RE here because many intermediate test-suite lines
            # include tokens like "PASS"/"OK" and can cause the monitor to be
            # stopped prematurely. Also accept the device-emitted deterministic
            # marker: "TEST_RUN_COMPLETE: <total> <fail> <ignored>".
            # If we detect the explicit TEST_RUN_COMPLETE marker, set both the
            # summary_event and the stronger test_complete_event so the main
            # loop can short-circuit the usual boot/wait logic and stop quickly.
            if UNITY_RESULT_RE.search(decoded) or re.search(r"^\s*OK\s*$", decoded, re.MULTILINE):
                print("[run_unity DEBUG] UNITY summary/result line matched in monitor output", file=sys.stderr)
                tests_started = True
                summary_event.set()
            elif AUTORUN_COMPLETE_RE.search(decoded):
                print("[run_unity DEBUG] AUTORUN_COMPLETE marker matched in monitor output", file=sys.stderr)
                tests_started = True
                summary_event.set()
                test_complete_event.set()
            elif TEST_RUN_COMPLETE_RE.search(decoded):
                print("[run_unity DEBUG] TEST_RUN_COMPLETE marker matched in monitor output", file=sys.stderr)
                tests_started = True
                summary_event.set()
                test_complete_event.set()
                print("[run_unity DEBUG] UNITY summary/result line matched in monitor output", file=sys.stderr)
                summary_event.set()

            if WATCHDOG_RE.search(decoded):
                print("[run_unity DEBUG] WATCHDOG pattern matched in monitor output", file=sys.stderr)
                watchdog_event.set()
                summary_event.set()
                test_complete_event.set()
                stop_event.set()

            elif UNITY_SUMMARY_RE.search(decoded):
                print("[run_unity DEBUG] UNITY summary-ish line seen (not triggering completion)", file=sys.stderr)

            if BOOT_BANNER_RE.search(decoded):
                print("[run_unity DEBUG] BOOT_BANNER_RE matched in monitor output", file=sys.stderr)
                boot_event.set()
                if tests_started and not summary_event.is_set():
                    boot_after_start += 1
                    print(f"[run_unity DEBUG] BOOT_BANNER after tests started (count={boot_after_start})",
                          file=sys.stderr)
                    if boot_after_start >= 1:
                        reboot_event.set()
                        summary_event.set()
                        test_complete_event.set()
                        stop_event.set()
            if stop_event.is_set():
                break


def run_flash_and_monitor(port, project_root, timeout, spiffs_image: str | None = None,
                          spiffs_offset_arg: str | None = None, force_spiffs: bool = False,
                          allow_fallback: bool = False):
    logfile = os.path.join(project_root, "build", "one_run_unity.log")
    os.makedirs(os.path.dirname(logfile), exist_ok=True)
    # Start with a clean logfile so stale watchdog strings from prior runs don't trigger detection.
    try:
        with open(logfile, "wb"):
            pass
    except OSError:
        # best-effort; continue with append if truncate fails
        pass
    env = os.environ.copy()

    # Prefer the ESP-IDF managed Python env over any outer conda/system python
    # so `idf.py` can import its dependencies (e.g., click). Prepend to PATH so
    # the shebang `#!/usr/bin/env python` resolves to the IDF interpreter.
    # Normalize IDF_PYTHON_ENV_PATH which points to the venv root (not /bin).
    idf_py_root = env.get("IDF_PYTHON_ENV_PATH")
    idf_py_bin = None
    if idf_py_root:
        root_path = Path(idf_py_root)
        candidate = root_path / "bin"
        if candidate.is_dir():
            idf_py_bin = str(candidate)
        elif (root_path / "python").is_file():
            idf_py_bin = str(root_path)
    if idf_py_bin and os.path.isdir(idf_py_bin):
        env["PATH"] = f"{idf_py_bin}:{env.get('PATH', '')}"
        env["PYTHON"] = os.path.join(idf_py_bin, "python")
    else:
        # Leave PATH untouched; rely on the caller's environment to select the
        # correct IDF-managed Python instead of defaulting to an older toolchain.
        pass

    export_sh = find_export_sh()

    # Build the project first using the IDF-managed Python to avoid missing deps
    # Use the idf.py launcher directly so the shebang selects the IDF-managed Python.
    idf_py_script = shutil.which("idf.py") or "idf.py"
    build_args = [idf_py_script, 'build']
    build_cmd = make_shell_cmd(build_args, export_sh=export_sh)
    with open(logfile, "ab", buffering=0) as fh:
        fh.write(b"\n=== idf.py build output ===\n")
        fh.write(f"build_cmd={build_cmd}\n".encode("utf-8", "replace"))
        fh.write(f"env.PATH={env.get('PATH', '')}\n".encode("utf-8", "replace"))
        fh.write(f"env.PYTHON={env.get('PYTHON', '')}\n".encode("utf-8", "replace"))
        fh.write(f"env.IDF_PATH={env.get('IDF_PATH', '')}\n".encode("utf-8", "replace"))
        # Run the build and stream output to logfile
        try:
            ret = subprocess.run(build_cmd, cwd=project_root, env=env, stdout=fh, stderr=subprocess.STDOUT)
        except FileNotFoundError as exc:
            fh.write(f"FileNotFoundError while launching build: {exc}\n".encode("utf-8", "replace"))
            return 3, logfile
        if ret.returncode != 0:
            fh.write(f"idf.py build exited {ret.returncode}\n".encode("utf-8", "replace"))
            return 3, logfile

    # Attempt to flash an in-tree SPIFFS image, if present. This helps ensure
    # device-side tests that expect /spiffs/... assets (e.g. worker_long_norm.wav)
    # are available. We append outputs/warnings to the same logfile used by the
    # monitor so callers have a single capture to inspect.
    try:
        # Determine spiffs image path: explicit CLI override wins, otherwise
        # search common candidate locations.
        spiffs_bin = None
        if spiffs_image:
            cand = Path(spiffs_image)
            if cand.exists():
                spiffs_bin = cand
        else:
            # common candidate locations for spiffs.bin inside the project
            spiffs_candidates = [
                project_root / "main" / "assets" / "spiffs" / "spiffs.bin",
                project_root / "main" / "assets" / "spiffs.bin",
                project_root / "main" / "assets" / "spiffs" / "spiffs.img",
                project_root / "spiffs.bin",
                project_root / "build" / "spiffs.bin",
                project_root / "build" / "spiffs" / "spiffs.bin",
            ]
            for p in spiffs_candidates:
                try:
                    if p.exists():
                        spiffs_bin = p
                        break
                except Exception:
                    continue

        if spiffs_bin:
            # Determine target offset: CLI override wins, otherwise parse partitions.csv
            spiffs_offset = spiffs_offset_arg
            if not spiffs_offset:
                part_file = project_root / "partitions.csv"
                if part_file.exists():
                    try:
                        with open(part_file, 'r', encoding='utf-8', errors='ignore') as pf:
                            for line in pf:
                                if 'spiffs' in line.lower():
                                    cols = [c.strip() for c in line.split(',')]
                                    for c in cols:
                                        if c.lower().startswith('0x'):
                                            spiffs_offset = c
                                            break
                                    if spiffs_offset:
                                        break
                    except Exception:
                        spiffs_offset = None

            with open(logfile, "ab", buffering=0) as fh:
                fh.write(b"\n=== SPIFFS flash attempt ===\n")
                fh.write(f"Found spiffs image: {str(spiffs_bin)}\n".encode('utf-8', 'replace'))

                if not spiffs_offset:
                    # If caller forced flashing but didn't provide an offset, we can't
                    # safely proceed. Otherwise, skip flashing and log why.
                    if force_spiffs:
                        fh.write(b"Force flash requested but no spiffs offset provided and none parsed from "
                                 b"partitions.csv; skipping SPIFFS flash.\n")
                    else:
                        fh.write(b"Could not determine spiffs offset from partitions.csv and no --spiffs-offset "
                                 b"provided; skipping spiffs flash.\n")
                else:

                    def _esptool_command() -> list[str] | None:
                        """Resolve an esptool invocation suitable for flashing SPIFFS."""
                        # 1) Prefer esptool(.py) from PATH (user may have installed it globally).
                        from_path = shutil.which('esptool.py') or shutil.which('esptool')
                        if from_path:
                            return [from_path, '--chip', 'esp32', 'write_flash', spiffs_offset, str(spiffs_bin)]

                        # 2) If ESP-IDF is available, call its bundled esptool.py with the
                        #    current Python interpreter. This avoids depending on pip installs.
                        idf_path = env.get('IDF_PATH') or os.environ.get('IDF_PATH')
                        if not idf_path and export_sh:
                            # When we sourced the env script via bash -lc the env changes are
                            # not propagated back to this process, so ask the script itself
                            # (export.sh: its directory; EIM activate script: its -e output).
                            derived = idf_env.idf_path_for_script(export_sh)
                            if derived is not None:
                                idf_path = str(derived)

                        if idf_path:
                            bundled = Path(idf_path) / 'components' / 'esptool_py' / 'esptool' / 'esptool.py'
                            if bundled.exists():
                                return [sys.executable, str(bundled), '--chip', 'esp32', 'write_flash',
                                        spiffs_offset, str(spiffs_bin)]

                        # 3) Fall back to python -m esptool; this will fail cleanly with the
                        #    current interpreter if the module is absent, which we log below.
                        return [sys.executable, '-m', 'esptool', '--chip', 'esp32', 'write_flash',
                                spiffs_offset, str(spiffs_bin)]

                    flash_cmd = _esptool_command()

                    try:
                        fh.write(f"Flashing SPIFFS image at offset {spiffs_offset}...\n".encode('utf-8', 'replace'))
                        ret = subprocess.run(flash_cmd, cwd=project_root, env=env, stdout=fh, stderr=subprocess.STDOUT)
                        if ret.returncode != 0:
                            fh.write(b"SPIFFS flash command returned non-zero exit status.\n")
                        else:
                            fh.write(b"SPIFFS flash completed (esptool exited 0).\n")
                    except FileNotFoundError:
                        fh.write(b"esptool not found and python -m esptool failed; could not flash spiffs.bin.\n")
                    except Exception as e:
                        fh.write(b"Exception while attempting to flash spiffs.bin: ")
                        fh.write(str(e).encode('utf-8', 'replace'))
                        fh.write(b"\n")
        else:
            # no spiffs image found; nothing to do
            with open(logfile, "ab", buffering=0) as fh:
                fh.write(b"\n=== No spiffs.bin found in common candidate locations and no --spiffs-image "
                         b"provided; skipping spiffs flash. ===\n")
    except Exception:
        # best-effort only; do not break the runner if this fails
        with open(logfile, "ab", buffering=0) as fh:
            fh.write(b"\n=== Unexpected error during SPIFFS flash attempt (ignored) ===\n")

    # Flash + monitor
    flash_args = ['idf.py', '-p', port, 'flash', 'monitor']
    flash_cmd = make_shell_cmd(flash_args, export_sh=export_sh)

    stdout_stream = None
    try:
        master_fd, slave_fd = pty.openpty()
        try:
            proc = subprocess.Popen(
                flash_cmd,
                cwd=project_root,
                env=env,
                stdin=slave_fd,
                stdout=slave_fd,
                stderr=slave_fd,
                close_fds=True,
            )
        except FileNotFoundError:
            os.close(master_fd)
            os.close(slave_fd)
            return 3, logfile
        finally:
            try:
                os.close(slave_fd)
            except OSError:
                pass
        stdout_stream = os.fdopen(master_fd, "rb", buffering=0)
    except OSError:
        return 3, logfile

    stop_event = threading.Event()
    summary_event = threading.Event()
    boot_event = threading.Event()
    test_complete_event = threading.Event()
    watchdog_event = threading.Event()
    reboot_event = threading.Event()

    t = threading.Thread(
        target=tail_process_output,
        args=(proc, stdout_stream, logfile, stop_event, summary_event, boot_event,
              test_complete_event, watchdog_event, reboot_event),
        daemon=True,
    )
    t.start()

    start = time.time()
    try:
        while True:
            if watchdog_event.is_set():
                print("[run_unity DEBUG] Watchdog detected; stopping monitor", file=sys.stderr)
                try:
                    proc.send_signal(signal.SIGINT)
                    for _ in range(10):
                        if proc.poll() is not None:
                            break
                        time.sleep(0.1)
                    else:
                        proc.terminate()
                except Exception:
                    try:
                        proc.terminate()
                    except Exception:
                        pass
                stop_event.set()
                break

            if reboot_event.is_set():
                print("[run_unity DEBUG] Reboot detected after tests started; stopping monitor", file=sys.stderr)
                try:
                    proc.send_signal(signal.SIGINT)
                    for _ in range(10):
                        if proc.poll() is not None:
                            break
                        time.sleep(0.1)
                    else:
                        proc.terminate()
                except Exception:
                    try:
                        proc.terminate()
                    except Exception:
                        pass
                stop_event.set()
                break

            if summary_event.is_set():
                if test_complete_event.is_set():
                    time.sleep(0.2)
                else:
                    grace_start = time.time()
                    grace_timeout = 60.0
                    time.sleep(0.5)
                    while not boot_event.is_set() and (time.time() - grace_start) < grace_timeout:
                        if proc.poll() is not None:
                            break
                        time.sleep(0.2)

                try:
                    proc.send_signal(signal.SIGINT)
                    for _ in range(10):
                        if proc.poll() is not None:
                            break
                        time.sleep(0.1)
                    else:
                        proc.terminate()
                except Exception:
                    try:
                        proc.terminate()
                    except Exception:
                        pass

                stop_event.set()
                break

            if proc.poll() is not None:
                break

            if timeout and (time.time() - start) > timeout:
                stop_event.set()
                try:
                    proc.terminate()
                except Exception:
                    pass
                # Timeout fallback: inspect logfile for numeric results or deterministic markers.
                # Root cause: the real-time parser depends on TEST_RUN_COMPLETE_RE,
                # AUTORUN_COMPLETE_RE, or RUN_COMPLETE_RE + boot_event to set summary_event.
                # If none of these arrive within `timeout` seconds the run is considered lost.
                # All current device test apps emit TEST_RUN_COMPLETE; this fallback exists
                # only as a last resort for legacy / externally-built test images.  Off by
                # default so CI detects broken real-time paths immediately.  Enable with
                # --allow-fallback for diagnostic runs against unknown binaries.
                if allow_fallback:
                    try:
                        max_wait = 10.0
                        stable_for = 1.0
                        last_size = -1
                        stable_start = None
                        t_wait_start = time.time()
                        while (time.time() - t_wait_start) < max_wait:
                            try:
                                size = os.path.getsize(logfile)
                            except Exception:
                                size = 0
                            if size == last_size:
                                if stable_start is None:
                                    stable_start = time.time()
                                elif (time.time() - stable_start) >= stable_for:
                                    break
                            else:
                                last_size = size
                                stable_start = None
                            time.sleep(0.2)

                        with open(logfile, 'r', encoding='utf-8', errors='replace') as fh:
                            text = fh.read()
                        clean_text = ANSI_ESCAPE_RE.sub("", text)

                        result_matches = [m for m in UNITY_RESULT_RE.finditer(clean_text)]
                        if result_matches:
                            last_match = result_matches[-1]
                            failures = int(last_match.group('fail'))
                            print("[run_unity DEBUG] Timeout fallback: numeric UNITY result found "
                                  f"-> failures={failures}", file=sys.stderr)
                            return (1 if failures else 0), logfile

                        m = TEST_RUN_COMPLETE_RE.search(clean_text)
                        if m:
                            total = int(m.group(1))
                            failures = int(m.group(2))
                            ignored = int(m.group(3))
                            print("[run_unity DEBUG] Timeout fallback: TEST_RUN_COMPLETE marker found "
                                  f"-> total={total} failures={failures} ignored={ignored}", file=sys.stderr)
                            return (1 if failures else 0), logfile

                        if AUTORUN_COMPLETE_RE.search(clean_text):
                            fail_count = len(re.findall(r":\s*FAIL\b", clean_text, re.IGNORECASE))
                            print("[run_unity DEBUG] Timeout fallback: AUTORUN_COMPLETE marker seen "
                                  f"-> fail_count={fail_count}", file=sys.stderr)
                            return (1 if fail_count else 0), logfile

                        pass_count = len(re.findall(r":\s*PASS\b", clean_text, re.IGNORECASE))
                        fail_count = len(re.findall(r":\s*FAIL\b", clean_text, re.IGNORECASE))
                        print("[run_unity DEBUG] Timeout fallback: per-test counts "
                              f"-> pass_count={pass_count} fail_count={fail_count}", file=sys.stderr)
                        if fail_count:
                            return 1, logfile
                        if pass_count:
                            return 0, logfile
                    except Exception:
                        pass
                else:
                    print("[run_unity DEBUG] Timeout reached and --allow-fallback not set; "
                          "treating as missing summary (rc=2)", file=sys.stderr)

                return 2, logfile

            time.sleep(0.2)

        t.join(timeout=5)

        with open(logfile, 'r', encoding='utf-8', errors='replace') as fh:
            text = fh.read()
        clean_text = ANSI_ESCAPE_RE.sub("", text)

        if watchdog_event.is_set() or WATCHDOG_RE.search(clean_text):
            print("[run_unity DEBUG] Watchdog pattern found in log; treating run as failure", file=sys.stderr)
            return 1, logfile

        complete_matches = list(RUN_COMPLETE_RE.finditer(clean_text))
        if complete_matches:
            complete_idx = complete_matches[-1].start()
        else:
            complete_idx = len(clean_text)

        result_matches = [m for m in UNITY_RESULT_RE.finditer(clean_text) if m.start() < complete_idx]
        if result_matches:
            last_match = result_matches[-1]
            failures = int(last_match.group("fail"))
            return (1 if failures else 0), logfile

        last_pos = -1
        for m in UNITY_START_RE.finditer(clean_text):
            last_pos = m.start()
        for m in UNITY_SUMMARY_RE.finditer(clean_text):
            if m.start() > last_pos and m.start() < complete_idx:
                last_pos = m.start()

        if last_pos != -1:
            search_region = clean_text[last_pos:complete_idx]
        else:
            search_region = clean_text[-10000:]

        if re.search(r"^\s*OK\s*\(\s*\d+\s*(tests?|TESTS?)?\s*\)", search_region, re.MULTILINE):
            return 0, logfile

        if re.search(r"\bFAIL(?:ED)?\b|\bFAILURES?\b", search_region, re.IGNORECASE):
            return 1, logfile

        pass_count = len(re.findall(r":\s*PASS\b", search_region, re.IGNORECASE))
        fail_count = len(re.findall(r":\s*FAIL\b", search_region, re.IGNORECASE))
        if fail_count:
            return 1, logfile
        if pass_count:
            return 0, logfile

        if (re.search(r"Tests:\s*\d+", search_region)
                and not re.search(r"\bFAIL(?:ED)?\b", search_region, re.IGNORECASE)):
            return 0, logfile

        return 2, logfile

    except KeyboardInterrupt:
        stop_event.set()
        try:
            proc.terminate()
        except Exception:
            pass
        return 3, logfile
    finally:
        if stdout_stream is not None:
            try:
                stdout_stream.close()
            except Exception:
                pass


def main():
    ap = argparse.ArgumentParser(description="Flash device and capture Unity results to a log file.")
    ap.add_argument('--port', '-p', required=True, help='Serial port, e.g. /dev/ttyUSB0')
    ap.add_argument('--timeout', '-t', type=int, default=300,
                    help='Timeout in seconds to wait for Unity summary (default 300s)')
    ap.add_argument('--project-root', '-r', default='.',
                    help='Project root (defaults to cwd, must contain the test project and idf.py)')
    ap.add_argument('--spiffs-image', help='Explicit path to a spiffs.bin image to flash before running monitor')
    ap.add_argument('--spiffs-offset', help='Explicit offset (e.g. 0x1c0000) where to write the spiffs image')
    ap.add_argument('--force-spiffs', action='store_true',
                    help='Force attempting a SPIFFS flash when --spiffs-image is provided; '
                         'if offset cannot be determined, will skip and log a message')
    ap.add_argument('--allow-fallback', action='store_true',
                    help='Enable timeout fallback log-scraping when no real-time completion '
                         'marker arrives within --timeout seconds.  Off by default so CI '
                         'fails loudly when the canonical real-time path breaks.')
    args = ap.parse_args()

    rc, logfile = run_flash_and_monitor(
        args.port,
        args.project_root,
        args.timeout,
        spiffs_image=args.spiffs_image,
        spiffs_offset_arg=args.spiffs_offset,
        force_spiffs=args.force_spiffs,
        allow_fallback=args.allow_fallback,
    )

    total_count = None
    fail_count = None

    if os.path.isfile(logfile):
        try:
            with open(logfile, 'r', encoding='utf-8', errors='replace') as fh:
                txt = fh.read()
            clean_text = ANSI_ESCAPE_RE.sub('', txt)
            m = TEST_RUN_COMPLETE_RE.search(clean_text)
            if m:
                total_count = int(m.group(1))
                fail_count = int(m.group(2))
                if rc != 0:
                    rc = 1 if fail_count else 0
            else:
                result_matches = list(UNITY_RESULT_RE.finditer(clean_text))
                if result_matches:
                    last = result_matches[-1]
                    total_count = int(last.group('total'))
                    fail_count = int(last.group('fail'))
                    if rc != 0:
                        rc = 1 if fail_count else 0
                elif AUTORUN_COMPLETE_RE.search(clean_text):
                    fail_count = len(re.findall(r":\s*FAIL\b", clean_text, re.IGNORECASE))
                    pass_count = len(re.findall(r":\s*PASS\b", clean_text, re.IGNORECASE))
                    total_count = pass_count + fail_count
                    print("[run_unity DEBUG] Post-check: AUTORUN_COMPLETE marker seen "
                          f"-> fail_count={fail_count}", file=sys.stderr)
                    if rc != 0:
                        rc = 1 if fail_count else 0
        except Exception:
            pass

    def _count_suffix():
        if total_count is not None and fail_count is not None:
            passed = total_count - fail_count
            return f" — {passed}/{total_count} passed"
        return ""

    if rc == 0:
        print(f"Unity tests passed{_count_suffix()} — logfile: {logfile}")
    elif rc == 1:
        print(f"Unity tests had failures{_count_suffix()} — logfile: {logfile}")
    elif rc == 2:
        print(f"No Unity summary found within timeout; logfile: {logfile}")
    else:
        print(f"Error running monitor; logfile: {logfile}")
    sys.exit(rc)


if __name__ == '__main__':
    main()
