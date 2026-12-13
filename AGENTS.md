# Guidelines for AI Coding Agents

This repository contains low-level hardware validation tests for the Xbox NV2A GPU.
When contributing to or modifying this codebase, the following practices are **mandatory**:

## 1. Documentation Requirements
- **Doxygen-style Doc Comments**: Every test class header must include Doxygen-style doc comments (`//!`) documenting:
  - High-level purpose of the test.
  - An explicit enumerated list of behaviors/invariants validated by the test.
- **Concise Implementation Comments**:
  - Do not add redundant or obvious comments that merely restate what code does.
  - Do not use decorative block banners or divide test methods into artificial "Part X" sections; if a test is validating distinct behaviors, separate them into distinct `TestCase` structs.

## 2. Test Logging
- Tests report results with the macros in `src/test_log.h` (`TEST_PASS`, `TEST_FAIL`, `TEST_INFO`, `TEST_ERROR`, their `_EX` variants taking `TestFields("key", value, ...)`, `TEST_SCOPE`, `TEST_HEXDUMP`). Do not print/log directly; the macros echo to the screen and record structured JSON with the source file and line.
- Do not print banners or test names; `TestRunner` opens/closes each test in the log. Every test class must provide `Name()` and `Source()` (`return __FILE__;`).

## 3. Code Formatting Requirements
- **Run `clang-format`**: Before completing any task, format all newly created or modified source and header files (`*.cpp`, `*.h`, `*.c`) using `clang-format`:
  ```bash
  clang-format -i <path/to/changed/file>
  ```
- Ensure changes adhere cleanly to repository indentation (2 spaces) and style.

## 4. Timing and Hardware Verification Considerations
- Avoid I/O (such as `LogMsg`, `DbgPrint`, or filesystem writes) between time-sensitive MMIO register operations, as disk I/O on the Xbox FATX filesystem can take several milliseconds and introduce race conditions (e.g. Setting alarms in the past).

## 5. nxdk `libm` / `<cmath>` Limitations
- nxdk's `libm` is very minimal and many `<cmath>` functions (e.g. `std::exp2`, `std::log2`, `std::pow`) assert/hang at runtime rather than being implemented.
- Do not compute floating-point reference values at runtime using `<cmath>`; precompute exact IEEE-754 bit patterns offline and store them in `constexpr` tables instead.

## 6. Running Tests on a Target (`utils/run_on_xbox.py`)
- `utils/run_on_xbox.py <target>` syncs a built test XBE (`<build>/src/xbe/<target>_xiso`) to an XBDM target with the
  [`xbdm`](https://github.com/abaire/xbdm_gdb_bridge) binary, runs it, watches its DbgPrint output and fetches the
  suite's JSON log into `results/run_on_xbox/`. Run `utils/run_on_xbox.py --help` for options and exit codes.
- **xemu**: an xemu instance with XBDM forwarded is at `localhost:1731` (`--xbox localhost:1731`). Use it freely to
  try out changes.
- **Hardware**: the default target is `$XBDM_XBOX_ADDRESS`, which may be a real Xbox. Do not run anything on it
  (including `reboot`) without asking first; the user may have a long run in progress. `xbdm <address> -- help` is
  local and always safe.
- **Traps**: pbkit reports PGRAPH traps (e.g. a format exception) only on screen; the console sits on the error screen
  with XBDM still alive and DbgPrint output stops. The script treats `--idle-timeout` seconds of silence (default 20)
  as a trap: it saves a screenshot of the error screen, warm reboots, fetches the partial log and names the test that
  has no result. Do not wait much longer than that by hand: a trapped NV2A can escalate into a full console freeze,
  after which XBDM is gone and the console must be power cycled (exit code 4). Raise `--idle-timeout` only for suites
  with long tests that log nothing.
- Over XBDM, E: is `Partition1\DEVKIT`, while the XBE mounts the partition root, so the XBE's
  `e:\devkit\nxdk_low_level_nv2a_tests\x_log.json` is `e:\nxdk_low_level_nv2a_tests\x_log.json` to `xbdm`.
- `c:\test_suite_config.ini` on the target can override `log_path` and `shutdown`; the script honors the former and
  refuses to run if `shutdown` is enabled (the console would power off).
