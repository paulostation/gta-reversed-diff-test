#!/usr/bin/env python3
"""Preflight + postflight assertions for a difftest build.

Every build failure this session was DETECTABLE before or immediately after the
build, and each one wasted a ~6 minute cycle because the check was missing:

  1. Docker Hub TLS timeout      -> `docker build` re-pulls the base image and
                                    dies on a network blip. The image is already
                                    local; the pull is pure risk.
  2. A source edit broke a patch -> `git apply` fails under `set -e`, the build
                                    aborts before compiling.
  3. Shell-mangled escapes       -> an inline SSH heredoc collapsed "\\\\" to "\\"
                                    and turned "\\n" into a real newline, so the
                                    file no longer compiled.

All three produced ZERO "error C" lines, because in cases 1 and 2 the compiler
never ran. Reading "0 compile errors" as "build ok" is what made them expensive.

Usage:
    preflight.py check          # before building: patches + escapes + image
    preflight.py verify <log>   # after building: did a binary actually appear
"""
from __future__ import annotations
import re, subprocess, sys, os

ROOT = "/opt/difftest/gta-reversed-diff-test"
SRC = f"{ROOT}/gta-reversed"
PATCHES = f"{ROOT}/patches"
ASI = f"{ROOT}/build-output/gta_reversed.asi"
IMAGE = "gta-reversed-build"

# Applied in this order by build.sh; 04 needs the Audio case rename and 11
# needs 01+10, so they are only checkable in sequence, not individually.
ORDERED = [
    "01-headless-wine-runtime.patch",
    "10-dllmain-headless-wiring.patch",
    "11-winmain-probes.patch",
]

FAIL = []


def check(name: str, ok: bool, detail: str = "") -> None:
    print(f"  {'PASS' if ok else 'FAIL'}  {name}" + (f"  -- {detail}" if detail and not ok else ""))
    if not ok:
        FAIL.append(name)


def sh(cmd: list[str], cwd: str | None = None) -> subprocess.CompletedProcess:
    return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)


def preflight() -> None:
    print("=== PREFLIGHT ===")

    # (1) The base image must already exist locally, so the build never needs
    # the registry. This is the check that would have caught the TLS timeout.
    r = sh(["docker", "images", "-q", IMAGE])
    check("docker image present locally", bool(r.stdout.strip()),
          "run docker-build.sh with no action to build it" if not r.stdout.strip() else "")

    # (2) Patches must apply, IN ORDER, against the current source. A source
    # edit inside a patched region breaks this and aborts the build silently.
    work = "/tmp/_preflight_tree"
    sh(["rm", "-rf", work])
    r = sh(["git", "clone", "-q", "--shared", "--no-checkout", SRC, work])
    if r.returncode != 0:
        check("clone source for patch check", False, r.stderr.strip()[:120])
    else:
        sh(["git", "checkout", "-q", "HEAD"], cwd=work)
        # Copy the working-tree versions of every file the patches touch, plus
        # any file we may have edited, so the check reflects reality.
        for rel in ("source/extensions/Configuration.hpp",
                    "source/extensions/Configs/FastLoader.hpp",
                    "source/app/platform/win/WinMain.cpp",
                    "source/dllmain.cpp"):
            src, dst = f"{SRC}/{rel}", f"{work}/{rel}"
            if os.path.exists(src):
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                sh(["cp", src, dst])
        # Audio case rename, which 04 depends on.
        aud = f"{work}/source/game_sa/Audio"
        for d in ("Config", "Entities", "Hardware", "Loaders", "Managers"):
            low = f"{aud}/{d.lower()}"
            if os.path.isdir(low) and not os.path.exists(f"{aud}/{d}"):
                os.rename(low, f"{aud}/{d}")
                os.symlink(d, low)
        allok = True
        for p in ORDERED:
            r = sh(["git", "apply", f"{PATCHES}/{p}"], cwd=work)
            if r.returncode != 0:
                check(f"patch applies: {p}", False, r.stderr.strip().splitlines()[0][:110])
                allok = False
                break
        if allok:
            check("patches apply in order (01,10,11)", True)
        sh(["rm", "-rf", work])

    # (3) Escapes in our instrumented files must have survived transport. A
    # collapsed "\\\\" or a literal newline inside a string produces C2144 and
    # kills a build six minutes later.
    for rel in ("source/extensions/Configuration.hpp",
                "source/extensions/Configs/FastLoader.hpp"):
        path = f"{SRC}/{rel}"
        if not os.path.exists(path):
            continue
        txt = open(path).read()
        if "saveprobe" not in txt:
            continue
        bad_path = re.search(r'fopen\("C:\\[^\\]', txt)          # single backslash
        check(f"escapes intact: {os.path.basename(rel)}", bad_path is None,
              "fopen path lost its backslash escape" if bad_path else "")
        # A string literal split across lines by a real newline.
        bad_nl = re.search(r'"[^"\n]*\n\s*",', txt)
        check(f"no literal newline in string: {os.path.basename(rel)}", bad_nl is None,
              "string literal broken across lines" if bad_nl else "")


def verify(log: str) -> None:
    print("=== POSTFLIGHT ===")
    txt = open(log, errors="replace").read() if os.path.exists(log) else ""

    # The decisive check. "0 error C" is NOT success -- in a network or patch
    # failure the compiler never runs and there are no compiler errors at all.
    check("build reached completion", "Build complete" in txt or "Incremental build complete" in txt,
          "no completion marker: the compiler may never have run")

    n_err = len(re.findall(r"error C\d+", txt))
    check("no compile errors", n_err == 0, f"{n_err} error(s)")

    for pat, name in ((r"TLS handshake timeout|failed to authorize", "no registry failure"),
                      (r"patch does not apply|patch failed", "no patch failure"),
                      (r"ninja: build stopped", "ninja did not stop early")):
        check(name, re.search(pat, txt) is None)

    if os.path.exists(ASI):
        age = os.path.getmtime(ASI)
        import time
        mins = (time.time() - age) / 60
        check("ASI is fresh (<15 min)", mins < 15, f"{mins:.1f} min old")
    else:
        check("ASI exists", False)


if __name__ == "__main__":
    mode = sys.argv[1] if len(sys.argv) > 1 else "check"
    if mode == "check":
        preflight()
    else:
        verify(sys.argv[2] if len(sys.argv) > 2 else "/tmp/pr5b.log")
    print()
    if FAIL:
        print(f"BLOCKED: {len(FAIL)} check(s) failed -> {', '.join(FAIL)}")
        sys.exit(1)
    print("ALL CHECKS PASSED")
