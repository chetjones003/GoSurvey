#!/usr/bin/env python3
"""Pretty colored build runner for GoSurvey's build.bat.

Displays GoSurvey surveying pixel art, streams CMake/Ninja output with in-place
replacing progress lines, and preserves colorized warnings and errors.
"""

import argparse
import os
import re
import shlex
import shutil
import subprocess
import sys
import time

# Enable UTF-8 and Windows ANSI VT100 escape sequences.
if hasattr(sys.stdout, "reconfigure"):
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
if os.name == "nt":
    os.system("")

RESET   = "\033[0m"
BOLD    = "\033[1m"
DIM     = "\033[2m"
RED     = "\033[91m"
GREEN   = "\033[92m"
YELLOW  = "\033[93m"
BLUE    = "\033[94m"
MAGENTA = "\033[95m"
CYAN    = "\033[96m"
WHITE   = "\033[97m"
GRAY    = "\033[90m"
BG_RED  = "\033[41m"
BG_GRN  = "\033[42m"

# Surveying total station (handle, side-profile telescope, EDM laser, tribrach, tripod, prism rod) + GoSurvey title
BANNER = f"""
  {GRAY}  ╭───╮  {RESET}            {CYAN}{BOLD} ██████╗  ██████╗ ███████╗██╗   ██╗██████╗ ██╗   ██╗███████╗██╗   ██╗{RESET}
  {GRAY}═╡{YELLOW}█{CYAN}◉{YELLOW}█{GRAY}╞═{RED}━━━━━━━━━━━━{CYAN}◈{RESET} {CYAN}{BOLD}██╔════╝ ██╔═══██╗██╔════╝██║   ██║██╔══██╗██║   ██║██╔════╝╚██╗ ██╔╝{RESET}
  {YELLOW}  │███│  {RESET}          {WHITE}┃{RESET} {GREEN}{BOLD}██║  ███╗██║   ██║███████╗██║   ██║██████╔╝██║   ██║█████╗   ╚████╔╝ {RESET}
  {GRAY} ═╧═══╧═ {RESET}          {WHITE}┃{RESET} {GREEN}{BOLD}██║   ██║██║   ██║╚════██║██║   ██║██╔══██╗╚██╗ ██╔╝██╔══╝    ╚██╔╝  {RESET}
  {YELLOW}  ╱ │ ╲  {RESET}          {RED}┃{RESET} {CYAN}{BOLD}╚██████╔╝╚██████╔╝███████║╚██████╔╝██║  ██║ ╚████╔╝ ███████╗   ██║   {RESET}
  {YELLOW} ╱  │  ╲ {RESET}          {WHITE}▼{RESET} {GRAY} ╚═════╝  ╚═════╝ ╚══════╝ ╚═════╝ ╚═╝  ╚═╝  ╚═══╝  ╚══════╝   ╚═╝   {RESET}
"""

NINJA_STEP_RE = re.compile(r"^\[(\d+)/(\d+)\]\s+(.*)$")
ERROR_RE = re.compile(
    r"(?:^FAILED:|error\s+[A-Z]+\d+:|fatal error|CMake Error|LINK\s*:\s*fatal|lld-link:\s*error:|:\s*error:)",
    re.IGNORECASE,
)
WARN_RE = re.compile(
    r"(?:warning\s+[A-Z]+\d+:|CMake Warning|lld-link:\s*warning:|:\s*warning:)",
    re.IGNORECASE,
)
NOTE_RE = re.compile(r"(?:\bnote:|\s+with\s*$|\s+\[|\s+the template instantiation)", re.IGNORECASE)


def term_width() -> int:
    return max(60, min(140, shutil.get_terminal_size((100, 24)).columns))


def render_progress(cur: int, tot: int, desc: str, elapsed: float, is_tty: bool) -> None:
    width = term_width()
    bar_w = 22
    ratio = min(1.0, max(0.0, cur / max(1, tot)))
    filled = int(bar_w * ratio)
    bar = f"{GREEN}{'█' * filled}{GRAY}{'░' * (bar_w - filled)}{RESET}"
    pct = int(ratio * 100)

    # Shorten long object paths for readability
    short = desc
    for prefix in ("Building CXX object ", "Building C object ", "Building RC object "):
        if short.startswith(prefix):
            obj = short[len(prefix):]
            obj = obj.split("\\")[-1].split("/")[-1]
            if obj.endswith(".obj"):
                obj = obj[:-4]
            short = f"{CYAN}compile{RESET} {obj}"
            break
    else:
        if short.startswith("Linking "):
            parts = short.split()
            target = parts[-1].split("\\")[-1].split("/")[-1]
            short = f"{MAGENTA}link{RESET}    {target}"
        else:
            short = f"{BLUE}step{RESET}    {short}"

    prefix_plain_len = 2 + bar_w + 1 + len(f"{cur}/{tot}") + 1 + len(f"{pct:3d}%") + 1 + len(f"{elapsed:5.1f}s") + 3
    max_desc = max(16, width - prefix_plain_len)
    # Strip ANSI for length check
    plain_short = re.sub(r"\033\[[0-9;]*m", "", short)
    if len(plain_short) > max_desc:
        trim = len(plain_short) - max_desc + 1
        short = short[:-trim] + "…"

    line = f"  {bar} {WHITE}{BOLD}{cur}/{tot}{RESET} {DIM}({pct:3d}% | {elapsed:4.1f}s){RESET}  {short}"
    if is_tty:
        sys.stdout.write(f"\r\033[K{line}")
        sys.stdout.flush()
    else:
        print(line, flush=True)


def clear_progress(is_tty: bool) -> None:
    if is_tty:
        sys.stdout.write("\r\033[K")
        sys.stdout.flush()


def run_step(label: str, cmd: list[str], is_tty: bool, is_build: bool = False) -> tuple[int, int, int]:
    t0 = time.perf_counter()
    warnings = 0
    errors = 0
    in_diag = False
    last_was_progress = False

    if is_tty:
        sys.stdout.write(f"  {CYAN}▸{RESET} {BOLD}{label}{RESET} {DIM}...{RESET}")
        sys.stdout.flush()
        last_was_progress = True

    proc = subprocess.Popen(
        cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
        bufsize=1,
    )
    assert proc.stdout is not None

    for raw in proc.stdout:
        line = raw.rstrip("\r\n")
        if not line:
            continue

        m = NINJA_STEP_RE.match(line)
        if m and is_build:
            in_diag = False
            cur, tot, desc = int(m.group(1)), int(m.group(2)), m.group(3)
            render_progress(cur, tot, desc, time.perf_counter() - t0, is_tty)
            last_was_progress = True
            continue

        if ERROR_RE.search(line):
            errors += 1
            in_diag = True
            if last_was_progress:
                clear_progress(is_tty)
                last_was_progress = False
            print(f"  {RED}{BOLD}✖{RESET} {RED}{line}{RESET}", flush=True)
            continue

        if WARN_RE.search(line):
            warnings += 1
            in_diag = True
            if last_was_progress:
                clear_progress(is_tty)
                last_was_progress = False
            print(f"  {YELLOW}{BOLD}▲{RESET} {YELLOW}{line}{RESET}", flush=True)
            continue

        if in_diag and (NOTE_RE.search(line) or line.startswith(" ")):
            print(f"    {GRAY}{line}{RESET}", flush=True)
            continue

        in_diag = False
        if not is_build and line.startswith("-- Prebuilt "):
            # Which prebuilt app libraries are built from source, and why (issue #1832): kept on screen.
            if last_was_progress:
                clear_progress(is_tty)
                last_was_progress = False
            print(f"  {CYAN}●{RESET} {line[3:]}", flush=True)
        elif not is_build:
            # Configure phase: show live replacing status line
            if is_tty:
                short = line.lstrip("- ").strip()
                if len(short) > 68:
                    short = short[:67] + "…"
                sys.stdout.write(f"\r\033[K  {CYAN}▸{RESET} {BOLD}{label}{RESET} {DIM}({time.perf_counter()-t0:.1f}s) {short}{RESET}")
                sys.stdout.flush()
                last_was_progress = True
        elif line.startswith("ninja: no work to do"):
            if last_was_progress:
                clear_progress(is_tty)
                last_was_progress = False
            print(f"  {GREEN}✓{RESET} {DIM}Up to date (no work to do){RESET}", flush=True)
        elif line.startswith("ninja: build stopped"):
            if last_was_progress:
                clear_progress(is_tty)
                last_was_progress = False
            print(f"  {RED}{BOLD}✖ {line}{RESET}", flush=True)

    rc = proc.wait()
    dt = time.perf_counter() - t0
    if last_was_progress:
        clear_progress(is_tty)

    if rc == 0:
        badge = f"{GREEN}{BOLD}✓{RESET}"
        extra = f"  {YELLOW}({warnings} warning{'s' if warnings != 1 else ''}){RESET}" if warnings else ""
        print(f"  {badge} {BOLD}{label}{RESET} {GRAY}in {dt:.2f}s{RESET}{extra}", flush=True)
    else:
        print(f"  {RED}{BOLD}✖ {label} failed{RESET} {GRAY}(exit {rc}, {dt:.2f}s){RESET}", flush=True)

    return rc, warnings, errors


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--preset", required=True)
    parser.add_argument("--config", required=True)
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--runtime-dir", required=True)
    parser.add_argument("--source-dir", required=True)
    parser.add_argument("--vs-config", default="")
    parser.add_argument("--configure-only", action="store_true")
    args = parser.parse_args()

    cfg_args = shlex.split(os.environ.get("GOSURVEY_UI_CFG_ARGS", ""), posix=False)
    cfg_args = [a.strip('"') for a in cfg_args]
    bld_args = shlex.split(os.environ.get("GOSURVEY_UI_BLD_ARGS", ""), posix=False)
    bld_args = [a.strip('"') for a in bld_args]
    user_flags = [a for a in cfg_args if a.startswith(("-D", "-U")) and not a.startswith(("-DCMAKE_PREFIX_PATH=", "-UQt6", "-UGOSURVEY_WINDEPLOYQT", "-DGOSURVEY_BUILD_TESTS="))]

    is_tty = sys.stdout.isatty() and os.environ.get("TERM") != "dumb"
    t_start = time.perf_counter()

    print(BANNER, end="", flush=True)
    print(
        f"  {GRAY}Preset:{RESET} {WHITE}{BOLD}{args.preset}{RESET}   "
        f"{GRAY}Config:{RESET} {CYAN}{args.config}{RESET}   "
        f"{GRAY}Output:{RESET} {DIM}{args.runtime_dir}{RESET}",
        flush=True,
    )
    if user_flags:
        print(f"  {GRAY}Flags: {RESET} {YELLOW}{' '.join(user_flags)}{RESET}", flush=True)
    print(f"  {GRAY}{'─' * 74}{RESET}", flush=True)

    # 1. Configure
    cfg_cmd = ["cmake", "--preset", args.preset, *cfg_args]
    rc, w1, e1 = run_step("Configure", cfg_cmd, is_tty, is_build=False)
    if rc != 0:
        return rc
    if args.configure_only:
        return 0

    # 2. Build
    bld_cmd = ["cmake", "--build", args.build_dir]
    if args.vs_config:
        bld_cmd += ["--config", args.vs_config]
    bld_cmd += bld_args
    rc, w2, e2 = run_step("Build", bld_cmd, is_tty, is_build=True)
    if rc != 0:
        return rc

    # 3. Ensure resources & csmap are mirrored into the runtime directory
    stage_cmd = [
        "cmake",
        f"-DRES_SRC={os.path.join(args.source_dir, 'resources')}",
        f"-DCSMAP_SRC={os.path.join(args.source_dir, 'third_party', 'csmap', 'dictionaries')}",
        f"-DOUT={os.path.join(args.runtime_dir, 'resources')}",
        "-P",
        os.path.join(args.source_dir, "cmake", "StageResourcesFast.cmake"),
    ]
    rc, w3, e3 = run_step("Stage resources", stage_cmd, is_tty, is_build=False)
    if rc != 0:
        return rc

    total_dt = time.perf_counter() - t_start
    total_w = w1 + w2 + w3
    print(f"  {GRAY}{'─' * 74}{RESET}", flush=True)
    warn_part = f"  {YELLOW}▲ {total_w} warning{'s' if total_w != 1 else ''}{RESET}" if total_w else ""
    print(
        f"  {BG_GRN}{WHITE}{BOLD} PASS {RESET} "
        f"{GREEN}{BOLD}Built ({args.config}){RESET} in {WHITE}{BOLD}{total_dt:.2f}s{RESET}"
        f"{warn_part}  {GRAY}→ {args.runtime_dir}{RESET}\n",
        flush=True,
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
