#!/usr/bin/env python3
"""Runs one test XBE on an XBDM-enabled Xbox (or xemu), watches it for hardware traps, and fetches its JSON log.

The staged XBE directory of a CMake target (`<build>/src/xbe/<target>_xiso`) is synced to the target with the `xbdm`
(xbdm_gdb_bridge) binary and launched. DbgPrint output is echoed and saved while the suite runs. TestRunner never exits
on its own, so the run is complete once the "N/M passed" summary and "See <log path>" lines arrive.

pbkit reports PGRAPH traps (format exceptions, etc.) only on the screen, and the recoverable handler leaves the console
sitting on that screen with XBDM still alive. A trap therefore shows up as silence: after `--idle-timeout` seconds
without output (and no change to the log file), the exception screen is captured, the console is warm rebooted and the
partial log is fetched. The trapped test is the last test in the log without a result.

The log path is read from the XBE (its compiled-in `*_log.json` path) and mapped from the XBE's view of E:
(`e:\\devkit\\...`) to XBDM's (`e:\\...`, see --devkit-dir). A `log_path` in c:\\test_suite_config.ini overrides it.

Exit codes:
    0 - The suite completed and every test passed.
    1 - Setup or communication failure.
    2 - The suite completed with failing tests.
    3 - The XBE trapped, hung or raised a CPU exception.
    4 - The console did not come back after a reboot (power cycle it).
    130 - Interrupted.

Examples:
    utils/run_on_xbox.py pfifo_test --build-dir build
    utils/run_on_xbox.py vsh --xbox localhost:1731
"""

from __future__ import annotations

import argparse
import contextlib
import datetime
import json
import logging
import os
import queue
import re
import shutil
import subprocess
import sys
import threading
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from collections.abc import Sequence
    from typing import TextIO

_REPO_ROOT = Path(__file__).resolve().parent.parent
_DEFAULT_XBOX = os.environ.get("XBDM_XBOX_ADDRESS", "localhost:1731")
_CONFIG_INI_PATH = r"c:\test_suite_config.ini"

_LOG_PATH_IN_XBE = re.compile(rb"[A-Za-z]:\\[\x20-\x7e]{1,240}?_log\.json")
_DEBUGSTR_PATTERN = re.compile(r"DebugStr: thread_id: \d+ text: (.*)")
_STATE_PATTERN = re.compile(r"State changed: (.*)", re.IGNORECASE)
_IMAGE_LOADED_PATTERN = re.compile(r"Xbox image loaded: (.+)")
_EXCEPTION_PATTERN = re.compile(r"Received exception: (.*)")
_OPENING_LOG_PATTERN = re.compile(r"Opening log file at (.+)")
_TEST_START_PATTERN = re.compile(r"^Test: (.+)$")
_SUMMARY_PATTERN = re.compile(r"^(\d+)/(\d+) passed$")
_SEE_LOG_PATTERN = re.compile(r"^See (.+)$")

# XBDM responses are echoed as "<command>: <status code> <message>".
_XBDM_ERROR_STATUS = re.compile(r"^[a-z%/][a-z0-9_%/]*: [45]\d\d\b", re.MULTILINE)
# Errors logged by xbdm_gdb_bridge itself, e.g. `src/rdcp/xbdm_transport.cpp:25  (02) error > XBDM connect failed 61`.
_BRIDGE_ERROR = re.compile(r"^\S+\.\w+:\d+ +\(\d+\) +(?:\x1b\[[0-9;]*m)?error\b", re.MULTILINE | re.IGNORECASE)
_BENIGN_BRIDGE_ERROR = "ST_XboxIface select failed"

# The partial (possibly truncated) JSON log: one object per test, "result" written when it ends.
_LOG_TEST_NAME = re.compile(r'^ {4}\{\n {6}"name": "((?:[^"\\]|\\.)*)"', re.MULTILINE)
_LOG_TEST_RESULT = re.compile(r'^ {6}"result": "(\w+)"', re.MULTILINE)

logger = logging.getLogger(__name__)


class XBDMError(RuntimeError):
    """Raised when an XBDM command fails."""


def _looks_like_error(output: str) -> bool:
    if _XBDM_ERROR_STATUS.search(output):
        return True
    return any(_BRIDGE_ERROR.search(line) and _BENIGN_BRIDGE_ERROR not in line for line in output.splitlines())


def _quote_arg(arg: str) -> str:
    """Quotes an argument for xbdm, which joins its arguments and re-tokenizes them on whitespace."""
    if '"' in arg:
        msg = f"xbdm arguments may not contain double quotes: {arg!r}"
        raise ValueError(msg)
    return f'"{arg}"' if re.search(r"\s", arg) else arg


def _xbox_path(*parts: str) -> str:
    segments = [seg for part in parts for seg in part.replace("/", "\\").split("\\") if seg]
    return "\\".join(segments)


class XBDM:
    def __init__(self, binary: str, address: str) -> None:
        self.binary = binary
        self.address = address

    def command_line(self, argv: Sequence[str], *, interactive: bool = False) -> list[str]:
        cmd = [self.binary, self.address]
        if interactive:
            cmd.append("-s")
        cmd.append("--")
        cmd.extend(_quote_arg(arg) for arg in argv)
        return cmd

    def run(self, *argv: str, check: bool = True, timeout: float = 600, cwd: Path | None = None) -> str:
        cmd = self.command_line(argv)
        logger.debug("$ %s", " ".join(cmd))
        result = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
            check=False,
            cwd=cwd,
        )
        output = result.stdout + result.stderr
        if output:
            logger.debug("%s", output.rstrip())
        if check and (result.returncode or _looks_like_error(output)):
            msg = f"xbdm command failed ({result.returncode}): {' '.join(cmd)}\n{output}"
            raise XBDMError(msg)
        return output

    def is_responsive(self) -> bool:
        try:
            output = self.run("dmversion", check=False, timeout=15)
        except subprocess.TimeoutExpired:
            return False
        return bool(output.strip()) and not _looks_like_error(output)

    def wait_until_responsive(self, timeout: float) -> bool:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.is_responsive():
                return True
            time.sleep(2)
        return False

    def mkdir(self, path: str) -> bool:
        """Creates a directory, returning True if it was created and False if it already existed."""
        output = self.run("mkdir", path, check=False)
        if re.search(r"^mkdir: 410\b", output, re.MULTILINE):
            return False
        if _looks_like_error(output):
            msg = f"Failed to create {path}:\n{output}"
            raise XBDMError(msg)
        return True

    def fetch(self, remote: str, local: Path, timeout: float = 60) -> bool:
        """Copies a remote file to `local`, returning False if it does not exist or cannot be read."""
        local.unlink(missing_ok=True)
        try:
            self.run("getfile", remote, str(local), check=False, timeout=timeout)
        except subprocess.TimeoutExpired:
            return False
        return local.is_file()

    def reboot(self) -> bool:
        """Warm reboots the target and waits for XBDM to return."""
        logger.info("Rebooting %s", self.address)
        output = ""
        with contextlib.suppress(subprocess.TimeoutExpired):
            output = self.run("reboot", "warm", check=False, timeout=30)
        if _looks_like_error(output):
            logger.error("Reboot request failed:\n%s", output.rstrip())
            return False
        time.sleep(5)
        return self.wait_until_responsive(120)


def find_log_path_in_xbe(xbe: Path) -> str | None:
    """Returns the compiled-in log path (as the XBE sees it), e.g. e:\\devkit\\nxdk_low_level_nv2a_tests\\x_log.json."""
    matches = {m.decode("ascii") for m in _LOG_PATH_IN_XBE.findall(xbe.read_bytes())}
    if len(matches) > 1:
        logger.warning("Multiple log paths found in %s: %s", xbe, ", ".join(sorted(matches)))
    return min(matches) if matches else None


def xbe_to_xbdm_path(xbe_path: str, devkit_dir: str) -> str | None:
    """Maps a path as seen by the XBE (which mounts the partition root as E:) to XBDM's E: (Partition1\\<devkit_dir>).

    Returns None if XBDM cannot reach the path.
    """
    path = _xbox_path(xbe_path)
    drive, _, rest = path.partition("\\")
    devkit_dir = _xbox_path(devkit_dir)
    if drive.lower() != "e:" or not devkit_dir:
        return path
    prefix = devkit_dir.lower() + "\\"
    if not rest.lower().startswith(prefix):
        return None
    return _xbox_path(drive, rest[len(prefix) :])


def parse_ini(text: str) -> dict[str, str]:
    values = {}
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line[0] in "#;" or "=" not in line:
            continue
        key, _, value = line.partition("=")
        values[key.strip().lower()] = value.strip()
    return values


@dataclass
class LogSummary:
    tests: list[tuple[str, str | None]] = field(default_factory=list)
    complete: bool = False
    passed: int | None = None
    failed: int | None = None

    @property
    def unfinished(self) -> str | None:
        """The last test that started but never recorded a result (the one that trapped)."""
        if self.tests and self.tests[-1][1] is None:
            return self.tests[-1][0]
        return None


def summarize_log(text: str) -> LogSummary:
    """Summarizes a TestLog JSON file, tolerating a log truncated mid-test by a trap."""
    with contextlib.suppress(json.JSONDecodeError):
        data = json.loads(text)
        summary = data.get("summary") or {}
        return LogSummary(
            tests=[(t.get("name", "?"), t.get("result")) for t in data.get("tests", [])],
            complete=True,
            passed=summary.get("passed"),
            failed=summary.get("failed"),
        )

    names = list(_LOG_TEST_NAME.finditer(text))
    tests = []
    for i, match in enumerate(names):
        end = names[i + 1].start() if i + 1 < len(names) else len(text)
        result = _LOG_TEST_RESULT.search(text, match.end(), end)
        tests.append((json.loads(f'"{match.group(1)}"'), result.group(1) if result else None))
    return LogSummary(tests=tests)


class Monitor:
    """Follows the `xbdm -s` session's output and decides how the run ended."""

    def __init__(
        self, process: subprocess.Popen[str], log_file: TextIO, expected_log_path: str, xbe_path: str
    ) -> None:
        if process.stdout is None:
            msg = "Monitor requires a process with a stdout pipe"
            raise ValueError(msg)
        self._stdout = process.stdout
        self._log_file = log_file
        self._expected_log_path = expected_log_path.lower()
        # Images are reported as device paths (\Device\Harddisk0\Partition1\DEVKIT\...), so match the drive-relative
        # part.
        self._xbe_suffix = _xbox_path(xbe_path).lower().partition("\\")[2]
        self._lines: queue.Queue[str | None] = queue.Queue()
        threading.Thread(target=self._pump, daemon=True).start()

        self.started = False
        self.saw_test_output = False
        self.current_test: str | None = None
        self.summary_line: str | None = None
        self.actual_log_path: str | None = None

    def _pump(self) -> None:
        try:
            for line in self._stdout:
                self._lines.put(line)
        finally:
            self._lines.put(None)

    def wait(self, launch_timeout: float, idle_timeout: float, check_log_progress) -> str:
        """Returns "complete", "idle", "exception", "xbe_exited", "launch_timeout" or "xbdm_exited".

        `check_log_progress(track_progress)` is called when a timeout expires. It returns "complete" if the log is
        finished, "progress" if `track_progress` is set and the log appeared or changed since the last call, or None.
        Progress is only tracked when no DbgPrint output has arrived (xemu sometimes drops the notification channel),
        so that a trap on hardware is acted on after one idle period.
        """
        last_activity = time.monotonic()
        while True:
            limit = idle_timeout if self.started else launch_timeout
            remaining = last_activity + limit - time.monotonic()
            if remaining <= 0:
                progress = check_log_progress(track_progress=not self.saw_test_output)
                if progress == "complete":
                    return "complete"
                if progress == "progress":
                    self.started = True
                    last_activity = time.monotonic()
                    continue
                return "idle" if self.started else "launch_timeout"
            try:
                line = self._lines.get(timeout=min(remaining, 1.0))
            except queue.Empty:
                continue
            if line is None:
                return "xbdm_exited"
            last_activity = time.monotonic()
            event = self._process_line(line)
            if event:
                return event

    def _process_line(self, line: str) -> str | None:
        self._log_file.write(line)
        self._log_file.flush()

        match = _DEBUGSTR_PATTERN.search(line)
        if match:
            return self._process_debugstr(match.group(1).rstrip())

        match = _STATE_PATTERN.search(line)
        if match:
            logger.info("  [xbdm] %s", match.group(1))
            return None

        match = _EXCEPTION_PATTERN.search(line)
        if match and self.started:
            logger.error("The XBE raised an exception: %s", match.group(1))
            return "exception"

        logger.debug("  [xbdm] %s", line.rstrip())
        return None

    def _process_debugstr(self, text: str) -> str | None:
        logger.info("  [xbox] %s", text)

        match = _IMAGE_LOADED_PATTERN.search(text)
        if match:
            if _xbox_path(match.group(1).strip()).lower().endswith(self._xbe_suffix):
                self.started = True
            elif self.started:
                logger.error("The target left the XBE: %s", match.group(1).strip())
                return "xbe_exited"
            return None

        match = _OPENING_LOG_PATTERN.search(text)
        if match:
            self.started = True
            self.saw_test_output = True
            self.actual_log_path = match.group(1).strip()
            if self.actual_log_path.lower() != self._expected_log_path:
                logger.warning(
                    "The XBE is logging to %s rather than %s (c:\\test_suite_config.ini override?)",
                    self.actual_log_path,
                    self._expected_log_path,
                )
            return None

        match = _TEST_START_PATTERN.match(text)
        if match:
            self.started = True
            self.saw_test_output = True
            self.current_test = match.group(1)
            return None

        if _SUMMARY_PATTERN.match(text):
            self.summary_line = text
            return None

        if self.summary_line and _SEE_LOG_PATTERN.match(text):
            return "complete"
        return None


def _stop_process(process: subprocess.Popen[str]) -> None:
    if process.poll() is not None:
        return
    try:
        if process.stdin:
            process.stdin.write("quit\n")
            process.stdin.flush()
        process.wait(timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        process.kill()
        process.wait()


class _Formatter(logging.Formatter):
    def format(self, record: logging.LogRecord) -> str:
        message = super().format(record)
        return message if record.levelno == logging.INFO else f"{record.levelname}: {message}"


def _parse_args(argv: Sequence[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("target", help='CMake test target, e.g. "pfifo_test" (the "_test" suffix may be omitted).')
    parser.add_argument("--xbox", default=_DEFAULT_XBOX, help="XBDM address (default: %(default)s, $XBDM_XBOX_ADDRESS).")
    parser.add_argument("--xbdm", default="xbdm", help="Path to the xbdm_gdb_bridge binary (default: %(default)s).")
    parser.add_argument(
        "--build-dir",
        type=Path,
        default=_REPO_ROOT / "cmake-build-release",
        help="CMake build directory (default: %(default)s).",
    )
    parser.add_argument(
        "--remote-dir",
        default=r"e:\nxdk_low_level_nv2a_tests_run_on_xbox",
        help="XBDM path of a scratch directory for the XBE (default: %(default)s).",
    )
    parser.add_argument(
        "--devkit-dir",
        default="DEVKIT",
        help="Directory on Partition1 that the debug dashboard mounts as E: (default: %(default)s). Pass an empty "
        "string if XBDM's E: is the partition root.",
    )
    parser.add_argument(
        "--log-path", help="XBDM path of the suite's JSON log, if it cannot be derived from the XBE and config."
    )
    parser.add_argument(
        "--results-dir",
        type=Path,
        help="Local directory for the log, DbgPrint output and screenshots "
        "(default: results/run_on_xbox/<target>_<timestamp>).",
    )
    parser.add_argument(
        "--idle-timeout",
        type=float,
        default=20,
        help="Seconds without DbgPrint output or log changes, once the XBE has started, before the run is treated as "
        "trapped (default: %(default)s). Raise it for suites with long silent tests.",
    )
    parser.add_argument(
        "--launch-timeout", type=float, default=90, help="Seconds to wait for the XBE to start (default: %(default)s)."
    )
    parser.add_argument(
        "--no-reboot",
        action="store_true",
        help="Leave the XBE running on its results screen after a successful run.",
    )
    parser.add_argument("--keep-xbe", action="store_true", help="Leave the XBE on the target.")
    parser.add_argument("-v", "--verbose", action="store_true", help="Log xbdm invocations and output.")
    return parser.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
    args = _parse_args(argv)
    handler = logging.StreamHandler(sys.stdout)
    handler.setFormatter(_Formatter())
    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO, handlers=[handler])
    try:
        return _run(args)
    except KeyboardInterrupt:
        logger.warning("Interrupted")
        return 130
    except (XBDMError, subprocess.TimeoutExpired, ValueError) as err:
        logger.error("%s", err)  # noqa: TRY400 A traceback is not useful for these errors.
        return 1


def _find_staged_dir(build_dir: Path, target: str) -> Path | None:
    xbe_root = build_dir / "src" / "xbe"
    for name in (target, f"{target}_test"):
        staged = xbe_root / f"{name}_xiso"
        if (staged / "default.xbe").is_file():
            return staged
    return None


def _resolve_log_path(args: argparse.Namespace, xbdm: XBDM, xbe: Path, results_dir: Path) -> tuple[str, str] | None:
    """Returns (path as the XBE sees it, path for XBDM), honoring c:\\test_suite_config.ini."""
    xbe_log_path = find_log_path_in_xbe(xbe)
    config_file = results_dir / "test_suite_config.ini"
    if xbdm.fetch(_CONFIG_INI_PATH, config_file, timeout=30):
        config = parse_ini(config_file.read_text(encoding="utf-8", errors="replace"))
        logger.info("Found %s on the target: %s", _CONFIG_INI_PATH, config)
        if config.get("shutdown", "").lower() in {"1", "true", "yes", "on"}:
            msg = (
                f"{_CONFIG_INI_PATH} sets shutdown, which powers the console off after the run. Remove it or set "
                "shutdown=false first."
            )
            raise XBDMError(msg)
        if config.get("log_path"):
            xbe_log_path = config["log_path"]

    if args.log_path:
        return xbe_log_path or args.log_path, args.log_path
    if not xbe_log_path:
        logger.error("Could not find a *_log.json path in %s; pass --log-path.", xbe)
        return None
    xbdm_log_path = xbe_to_xbdm_path(xbe_log_path, args.devkit_dir)
    if not xbdm_log_path:
        logger.error("XBDM cannot reach the log at %s (outside %s); pass --log-path.", xbe_log_path, args.devkit_dir)
        return None
    return xbe_log_path, xbdm_log_path


def _run(args: argparse.Namespace) -> int:
    xbdm_binary = shutil.which(args.xbdm)
    if not xbdm_binary:
        logger.error("Could not find the xbdm binary '%s'. Install xbdm_gdb_bridge or pass --xbdm.", args.xbdm)
        return 1

    staged_dir = _find_staged_dir(args.build_dir, args.target)
    if not staged_dir:
        logger.error("No staged XBE for %s under %s. Build the target first.", args.target, args.build_dir / "src/xbe")
        return 1
    target_name = staged_dir.name.removesuffix("_xiso")

    run_id = datetime.datetime.now(tz=datetime.timezone.utc).astimezone().strftime("%Y%m%d_%H%M%S")
    results_dir: Path = args.results_dir or (_REPO_ROOT / "results" / "run_on_xbox" / f"{target_name}_{run_id}")
    results_dir.mkdir(parents=True, exist_ok=True)

    xbdm = XBDM(xbdm_binary, args.xbox)
    if not xbdm.is_responsive():
        logger.error("XBDM at %s is not responding.", args.xbox)
        return 1

    log_paths = _resolve_log_path(args, xbdm, staged_dir / "default.xbe", results_dir)
    if not log_paths:
        return 1
    xbe_log_path, xbdm_log_path = log_paths
    local_log = results_dir / Path(xbe_log_path.replace("\\", "/")).name
    logger.info("Log: %s (XBDM %s) -> %s", xbe_log_path, xbdm_log_path, local_log)

    # The log is truncated when the XBE opens it; removing it first means a run that never gets that far cannot be
    # mistaken for one that did.
    xbdm.run("rm", xbdm_log_path, check=False)

    remote_root = _xbox_path(args.remote_dir)
    remote_xbe_dir = _xbox_path(remote_root, target_name)
    remote_xbe = _xbox_path(remote_xbe_dir, "default.xbe")
    logger.info("Deploying %s to %s", staged_dir, remote_xbe_dir)
    xbdm.mkdir(remote_root)
    xbdm.mkdir(remote_xbe_dir)
    xbdm.run("%syncdir", str(staged_dir), remote_xbe_dir)

    outcome, monitor = _launch_and_monitor(args, xbdm, remote_xbe, xbe_log_path, xbdm_log_path, results_dir)
    logger.info("Run finished: %s", outcome)

    if outcome != "complete":
        _capture_screenshot(xbdm, results_dir)

    rebooted = False
    if outcome != "complete" or not args.no_reboot:
        if not xbdm.reboot():
            logger.error("XBDM did not come back after the reboot. The console needs a power cycle.")
            return 4
        rebooted = True

    if not xbdm.fetch(xbdm_log_path, local_log):
        logger.error("Could not fetch %s.", xbdm_log_path)
        summary = LogSummary()
    else:
        summary = summarize_log(local_log.read_text(encoding="utf-8", errors="replace"))

    if rebooted and not args.keep_xbe:
        xbdm.run("rm", remote_xbe_dir, "-r", check=False)

    return _report(outcome, monitor, summary, results_dir)


def _launch_and_monitor(
    args: argparse.Namespace, xbdm: XBDM, remote_xbe: str, xbe_log_path: str, xbdm_log_path: str, results_dir: Path
) -> tuple[str, Monitor]:
    probe_file = results_dir / ".log_probe.json"
    last_log = {"text": None}

    def check_log_progress(*, track_progress: bool) -> str | None:
        logger.info("No output from the XBE; checking the log file")
        if not xbdm.fetch(xbdm_log_path, probe_file, timeout=30):
            return None
        text = probe_file.read_text(encoding="utf-8", errors="replace")
        if '"summary":' in text:
            return "complete"
        changed = text != last_log["text"]
        last_log["text"] = text
        return "progress" if track_progress and changed else None

    logger.info("Launching %s", remote_xbe)
    with open(results_dir / "xbdm_output.log", "w", encoding="utf-8") as log_file:
        cmd = xbdm.command_line(["/run", remote_xbe], interactive=True)
        logger.debug("$ %s", " ".join(cmd))
        process = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
        )
        try:
            monitor = Monitor(process, log_file, xbe_log_path, remote_xbe)
            outcome = monitor.wait(args.launch_timeout, args.idle_timeout, check_log_progress)
        finally:
            _stop_process(process)
    probe_file.unlink(missing_ok=True)
    return outcome, monitor


def _capture_screenshot(xbdm: XBDM, results_dir: Path) -> None:
    """Saves the screen (e.g. pbkit's GPU error report) as Screenshot_<timestamp>.png in the results directory."""
    try:
        output = xbdm.run("screenshot", check=False, timeout=60, cwd=results_dir)
    except subprocess.TimeoutExpired:
        logger.warning("Screenshot timed out")
        return
    shots = sorted(results_dir.glob("Screenshot_*"))
    if shots:
        logger.info("Screen captured: %s", shots[-1])
    else:
        logger.warning("No screenshot captured:\n%s", output.rstrip())


def _report(outcome: str, monitor: Monitor, summary: LogSummary, results_dir: Path) -> int:
    for name, result in summary.tests:
        logger.info("  %-48s %s", name, (result or "NO RESULT").upper())
    if summary.complete:
        logger.info("%s passed, %s failed", summary.passed, summary.failed)
    logger.info("Results: %s", results_dir)

    if outcome == "complete":
        if not summary.complete:
            logger.error("The XBE reported completion but the fetched log is incomplete.")
            return 3
        return 0 if not summary.failed else 2

    trapped = summary.unfinished or monitor.current_test
    if outcome == "launch_timeout":
        logger.error("The XBE did not start.")
        return 1
    if trapped:
        logger.error("Trapped/hung in test: %s (%s)", trapped, outcome)
    else:
        logger.error("The run stopped before any test started (%s).", outcome)
    return 3


if __name__ == "__main__":
    sys.exit(main())
