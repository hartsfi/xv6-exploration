#!/usr/bin/env python3
"""Boot the actual RISC-V kernel and run commands over QEMU's console."""
import argparse
from pathlib import Path
import queue
import subprocess
import threading
import time


def run(commands, timeout=120, cpus=1, output=None):
    command = ["qemu-system-riscv64", "-machine", "virt", "-bios", "none",
               "-kernel", "kernel/kernel", "-m", "128M", "-smp", str(cpus),
               "-nographic", "-monitor", "none",
               "-global", "virtio-mmio.force-legacy=false",
               "-drive", "file=fs.img,if=none,format=raw,id=x0",
               "-device", "virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0"]
    process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    assert process.stdin is not None and process.stdout is not None
    received = queue.Queue()

    def read_console():
        while True:
            data = process.stdout.read(1)
            if not data:
                received.put(None)
                return
            received.put(data)

    threading.Thread(target=read_console, daemon=True).start()
    transcript = bytearray()

    def wait_prompt():
        start = len(transcript)
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                data = received.get(timeout=0.25)
            except queue.Empty:
                continue
            if data is None:
                raise RuntimeError("QEMU exited before the shell prompt")
            transcript.extend(data)
            if len(transcript) > start and transcript.endswith(b"$ "):
                return
        raise TimeoutError("xv6 did not return to the shell prompt")

    try:
        wait_prompt()
        for command in commands:
            process.stdin.write((command + "\n").encode())
            process.stdin.flush()
            wait_prompt()
        return transcript.decode(errors="replace").replace("\r", "")
    except Exception as error:
        raise RuntimeError(str(error) + "\n" + transcript.decode(errors="replace")) from error
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)
        if output is not None:
            output = Path(output)
            output.parent.mkdir(parents=True, exist_ok=True)
            output.write_text(transcript.decode(errors="replace").replace("\r", ""))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("commands", nargs="+", help="commands to run in the xv6 shell")
    parser.add_argument("--timeout", type=int, default=120)
    parser.add_argument("--cpus", type=int, default=1)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--expect", action="append", default=[])
    args = parser.parse_args()
    text = run(args.commands, args.timeout, args.cpus, args.output)
    print(text, end="")
    for expected in args.expect:
        if expected not in text:
            raise SystemExit("Missing expected result: " + expected)
    if "FAIL" in text or "panic:" in text:
        raise SystemExit("xv6 reported a failure")
