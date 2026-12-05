#!/usr/bin/env python3
"""Build six isolated configurations and compare their real QEMU results."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess

from run import run

ALL = "-DLAB_QUANTUM=4 -DLAB_LAZY_HEAP=1 -DLAB_PIPE_SIZE=2048 -DLAB_APPEND=1"
EAGER_FEATURES = "-DLAB_QUANTUM=4 -DLAB_PIPE_SIZE=2048 -DLAB_APPEND=1"
CASES = [
    ("baseline", "", 1, "eager", "small", "baseline"),
    ("scheduling", "-DLAB_QUANTUM=4", 4, "eager", "small", "baseline"),
    ("memory", "-DLAB_LAZY_HEAP=1", 1, "lazy", "small", "baseline"),
    ("pipe", "-DLAB_PIPE_SIZE=2048", 1, "eager", "large", "baseline"),
    ("append", "-DLAB_APPEND=1", 1, "eager", "small", "append"),
    ("combined", ALL, 4, "lazy", "large", "append"),
]


def source_hashes():
    paths = [Path("Makefile")]
    for directory in ("kernel", "user", "mkfs", "tests"):
        paths.extend(p for p in Path(directory).rglob("*") if p.is_file()
                     and p.as_posix() != "user/usys.S"
                     and p.suffix in (".c", ".h", ".S", ".ld", ".pl", ".py"))
    return {p.as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(paths)}


def build(flags, log):
    with log.open("w") as output:
        for command in (["make", "clean", "LABFLAGS=" + flags],
                        ["make", "-j4", "LABFLAGS=" + flags, "kernel/kernel", "fs.img"]):
            output.write("$ " + " ".join(command) + "\n")
            output.flush()
            subprocess.run(command, stdout=output, stderr=subprocess.STDOUT, check=True)


def check(text, quantum, memory, pipe, append):
    for marker in ("PASS scheduling", "PASS memory " + memory, "PASS pipe", "PASS " + append, "PASS plain"):
        assert marker in text, "Missing result: " + marker
    assert "FAIL" not in text and "panic:" not in text, text
    workers = re.findall(r"worker=(\d+) cpu_ticks=(\d+) timer_preemptions=(\d+)", text)
    assert len(workers) == 2 and {w[0] for w in workers} == {"0", "1"}
    for _, ticks, preemptions in workers:
        ticks, preemptions = int(ticks), int(preemptions)
        assert ticks >= 12
        assert (ticks - 1) // quantum <= preemptions <= (ticks + quantum) // quantum
    match = re.search(r"write_bytes=1024 writer_elapsed_ticks=(\d+)", text)
    assert match, "Missing pipe measurement"
    delay = int(match[1])
    assert delay <= 1 if pipe == "large" else delay >= 4
    if append == "append":
        assert '"aaaabbbbcccc" (12 bytes)' in text
        assert "4 writers x 40 records x 32 bytes -> file has 5120 bytes" in text
    else:
        assert '"bbbbcccc" (8 bytes)' in text
        assert "4 writers x 40 records x 32 bytes -> file has 1280 bytes" in text
    return {"workers": [{"worker": int(w), "cpu_ticks": int(t), "timer_preemptions": int(p)}
                        for w, t, p in workers], "pipe_writer_ticks": delay}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--regressions", action="store_true",
                        help="also run upstream usertests -q in baseline and combined builds")
    parser.add_argument("--eager-regressions", action="store_true",
                        help="run upstream quick tests in baseline and the other three features with eager heap")
    parser.add_argument("--results", type=Path, default=Path("results"))
    args = parser.parse_args()
    if args.repeats < 1:
        parser.error("--repeats must be positive")
    args.results.mkdir(parents=True, exist_ok=True)
    summary = {"ram": "128M", "comparison_cpus": 1, "source_sha256": source_hashes(),
               "versions": {}, "runs": [], "regressions": []}
    summary["known_behavior_change"] = {
        "case": "combined", "command": "usertests -q",
        "reason": "The unchanged countfree() helper reserves pages without touching them and assumes eager physical allocation. It is not a physical-memory probe under the lazy policy.",
        "source": "user/usertests.c:3520",
        "observed_timeout_console": "combined-usertests-timeout.txt"
    }
    for program in ("riscv64-linux-gnu-gcc", "qemu-system-riscv64", "make", "python3"):
        summary["versions"][program] = subprocess.check_output([program, "--version"], text=True).splitlines()[0]
    manifest = args.results / "summary.json"
    # Mark the evidence incomplete until every configured run has passed.
    summary["complete"] = False
    summary["comparisons_complete"] = False
    manifest.write_text(json.dumps(summary, indent=2) + "\n")
    for name, flags, quantum, memory, pipe, append in CASES:
        print("Building " + name, flush=True)
        build(flags, args.results / (name + "-build.txt"))
        commands = ["schedemo " + str(quantum), "memdemo " + memory,
                    "pipedemo " + pipe, "appenddemo " + append, "appenddemo plain"]
        for trial in range(1, args.repeats + 1):
            filename = name + "-" + str(trial) + ".txt"
            text = run(commands, output=args.results / filename)
            measurements = check(text, quantum, memory, pipe, append)
            summary["runs"].append({"case": name, "trial": trial, "cpus": 1,
                                    "flags": flags, "console": filename, **measurements})
            manifest.write_text(json.dumps(summary, indent=2) + "\n")
            print(name + " trial " + str(trial) + ": PASS", flush=True)
        if name == "combined":
            text = run(commands, cpus=3, output=args.results / "combined-3cpu.txt")
            check(text, quantum, memory, pipe, append)
            summary["multicore_smoke"] = {"cpus": 3, "console": "combined-3cpu.txt", "passed": True}
        if (args.regressions and name in ("baseline", "combined")) or (args.eager_regressions and name == "baseline"):
            filename = name + "-usertests.txt"
            try:
                text = run(["usertests -q"], timeout=600, cpus=3,
                           output=args.results / filename)
            except RuntimeError:
                summary["regressions"].append({"case": name, "command": "usertests -q",
                                               "cpus": 3, "passed": False,
                                               "status": "runner_error_or_timeout", "console": filename})
                manifest.write_text(json.dumps(summary, indent=2) + "\n")
                raise
            passed = "ALL TESTS PASSED" in text and "FAILED" not in text and "panic:" not in text
            summary["regressions"].append({"case": name, "command": "usertests -q",
                                           "cpus": 3, "passed": passed, "console": filename})
            manifest.write_text(json.dumps(summary, indent=2) + "\n")
            assert passed, "Upstream regression failed: " + filename
            print(name + " upstream quick suite: PASS", flush=True)
        manifest.write_text(json.dumps(summary, indent=2) + "\n")
    summary["comparisons_complete"] = True
    if args.eager_regressions:
        build(EAGER_FEATURES, args.results / "eager-features-build.txt")
        text = run(["usertests -q"], timeout=600, cpus=3,
                   output=args.results / "eager-features-usertests.txt")
        passed = "ALL TESTS PASSED" in text and "FAILED" not in text and "panic:" not in text
        summary["regressions"].append({"case": "eager-features", "command": "usertests -q",
                                       "flags": EAGER_FEATURES, "cpus": 3, "passed": passed,
                                       "console": "eager-features-usertests.txt"})
        manifest.write_text(json.dumps(summary, indent=2) + "\n")
        assert passed, "Upstream eager-features regression failed"
        print("eager-features upstream quick suite: PASS", flush=True)
    summary["complete"] = True
    manifest.write_text(json.dumps(summary, indent=2) + "\n")
    print("PASS all six configurations, repeated comparisons, and multicore smoke", flush=True)


if __name__ == "__main__":
    main()
