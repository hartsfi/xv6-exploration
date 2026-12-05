# Exploring xv6

Operating Systems extra credit, Ethan Hartsfield.

This project changes four parts of xv6-riscv: CPU time slices, heap allocation, pipe buffering, and file append behavior. Each topic has a small C demonstration that runs inside the operating system. The tests compare the original behavior with one change at a time, then run all four changes together.

The starting source is MIT's [xv6-riscv](https://github.com/mit-pdos/xv6-riscv), revision [`fa2ddcb7ca87a77af579380a6eafd5aff163b44f`](https://github.com/mit-pdos/xv6-riscv/tree/fa2ddcb7ca87a77af579380a6eafd5aff163b44f). The original `README` and `LICENSE` are preserved. The baseline build keeps the original behavior for these four topics, but includes the same demonstration programs and scheduling counters as the modified build. It is an instrumented baseline. The inherited GitHub Actions workflow was removed; verification runs locally or in a Linux container.

## Videos

Each linked recording is five minutes long. They are screen recordings of source-code walkthroughs with AI-generated narration and replayed output from actual QEMU runs. They do not use my voice, and the displayed console output is labeled as captured output rather than a live terminal.

1. [CPU scheduling: a longer Round Robin slice](videos/01-scheduling.mp4)
2. [Memory management: grow the heap on demand](videos/02-memory.mp4)
3. [Process communication: a larger bounded pipe](videos/03-pipes.mp4)
4. [File systems: append under the inode lock](videos/04-append.mp4)

If GitHub does not play an MP4 inline, open its file page and choose **View raw** or download it. The videos are included in this repository rather than hosted on YouTube.

## Build and run

Use Linux, WSL, or a Linux container with a RISC-V compiler and QEMU. The recorded tests used Ubuntu 24.04, GCC 13.3.0, and QEMU 8.2.2. Install the build dependencies on Ubuntu with:

```sh
sudo apt-get update
sudo apt-get install build-essential gcc-riscv64-linux-gnu \
  binutils-riscv64-linux-gnu qemu-system-misc python3 perl bc
```

Clone this repository, enter its directory, and run the modified kernel:

```sh
git clone https://github.com/hartsfi/xv6-exploration.git
cd xv6-exploration
make clean
make qemu CPUS=1
```

At the xv6 `$` prompt, run:

```text
schedemo 4
memdemo lazy
pipedemo large
appenddemo append
```

Exit QEMU with **Ctrl+A**, then **X**. These commands run in xv6, not in the host shell.

To run the original behavior, exit QEMU and rebuild from the host shell:

```sh
make clean LABFLAGS=''
make qemu CPUS=1 LABFLAGS=''
```

Then run `schedemo 1`, `memdemo eager`, `pipedemo small`, and `appenddemo baseline` at the xv6 prompt.

Always run `make clean` when changing `LABFLAGS`. Make does not automatically rebuild an object just because a command-line macro changed. Keep the same flags on the clean, build, and QEMU commands for a configuration.

## 1. CPU scheduling

**Course connection:** Chapter 05, CPU Scheduling, slides 38–44 on Round Robin, time quantum, and scheduling results.

The original kernel calls `yield()` after each timer interrupt. The modified kernel lets a process use four timer ticks before forcing it to yield. This is still preemptive Round Robin, not FCFS. A process can still block or exit before its slice ends.

`usertrap()` and `kerneltrap()` in [`kernel/trap.c`](kernel/trap.c) both call `timer_tick()`. In [`kernel/proc.c`](kernel/proc.c), that function increments the current process's CPU-tick and slice counters. When the slice expires, it counts a timer preemption and calls `yield()`. `yield()` takes the process lock, changes `RUNNING` to `RUNNABLE`, and calls `sched()`, which switches contexts back to the CPU scheduler. `scheduler()` resets the slice before dispatching a process with `swtch()`.

The fields are in [`kernel/proc.h`](kernel/proc.h). The read-only `schedstat()` system call in [`kernel/syslab.c`](kernel/syslab.c) returns the caller's own counters. Its number, dispatch entry, declaration, and user stub are in `kernel/syscall.h`, `kernel/syscall.c`, `user/user.h`, and `user/usys.pl`.

[`user/schedemo.c`](user/schedemo.c) starts two CPU-bound workers through a pipe gate. Each uses twelve of its own timer ticks. The baseline produced twelve timer preemptions per worker, while the four-tick build produced three. These counters measure timer preemptions, not every context switch or exact CPU runtime. Fewer forced yields do not by themselves prove better throughput. The tradeoff is that other runnable processes can wait longer for their turn.

## 2. Memory management

**Course connection:** Chapter 08, Main Memory, slides 30–41 on pages and page tables; Chapter 09, Virtual Memory, slides 8–17 on demand paging and page faults.

The change in [`kernel/sysproc.c`](kernel/sysproc.c) makes ordinary positive `sbrk()` requests lazy. Instead of allocating all requested physical pages immediately, the kernel increases `p->sz` after checking the address limits. Shrinking still calls `growproc()` and frees pages immediately.

This upstream revision already has `sbrklazy()`, `vmfault()`, and support for unmapped heap holes. The new part is the default allocation policy, not a new fault handler. On a first load or store to an unmapped reserved page, `usertrap()` calls the existing `vmfault()` in [`kernel/vm.c`](kernel/vm.c). It allocates and zeroes a physical page, installs its mapping, and returns so the faulting instruction can run again. The existing copy helpers also support lazy pages used as system-call buffers.

[`user/memdemo.c`](user/memdemo.c) requests 160 MiB with ordinary `sbrk()` on a 128 MiB machine. The eager build rejects that request. The lazy build accepts it and successfully uses a few far-apart pages. Both modes check zero-filled pages, private child writes after `fork()`, kernel `copyin`/`copyout`, shrinking, regrowing, and invalid accesses. The printed fault messages come from children deliberately touching invalid addresses; their termination is expected.

Lazy reservation does not create physical memory or add swapping. Touching too many pages can cause allocation failure later. While this experiment is enabled, even an explicit eager mode passed to `sys_sbrk()` is treated as lazy for growth. This is a changed policy, not a promise to preserve eager allocation semantics.

## 3. Process communication

**Course connection:** Chapter 03, Processes, slides 50–53 on the bounded-buffer problem, slide 69 on buffering, and slides 80–81 on pipes.

[`kernel/pipe.c`](kernel/pipe.c) changes `PIPESIZE` from 512 to 2,048 bytes. The buffer still uses the same spinlock, unsigned read/write counters, and modulo indexing. A compile-time assertion checks that the entire pipe structure fits in the single page allocated by `pipealloc()`. The capacity must also be a power of two so unsigned counter wraparound preserves the buffer index. This uses more of the page xv6 was already allocating.

When `nwrite == nread + PIPESIZE`, `pipewrite()` wakes readers, registers its wait channel, releases the pipe lock, and sleeps. After a reader advances `nread`, `piperead()` wakes waiting writers. This revision separates `sleep_prepare()` from `sleep()`, so a wakeup between those operations is remembered. Those synchronization rules are unchanged by the larger buffer.

[`user/pipedemo.c`](user/pipedemo.c) writes 1,024 bytes while the consumer deliberately waits five ticks. The original buffer forces the writer to wait five ticks. The larger buffer holds the whole write, which completes within the clock's resolution and reports zero ticks. The test also checks a 12,416-byte transfer across repeated buffer wraparounds, EOF, a zero-length read, and a closed reader. The result shows that a larger buffer absorbs a larger burst, not that a slow consumer can never cause blocking.

## 4. File systems

**Course connection:** Chapter 10, File Systems, especially slide 7 on file operations and slide 9 on access methods and file positions.

The new `O_APPEND` flag is defined in [`kernel/fcntl.h`](kernel/fcntl.h). [`kernel/file.h`](kernel/file.h) stores it per open file, and `sys_open()` in [`kernel/sysfile.c`](kernel/sysfile.c) initializes it. `filealloc()` clears the field when reusing a file-table slot. Regular descriptors without the flag keep their original behavior. Append mode is rejected for device files, including the console.

The important change is inside `filewrite()` in [`kernel/file.c`](kernel/file.c). After `begin_op()` and `ilock()`, an append write sets `f->off` to the inode's current size, calls `writei()`, and updates the offset before releasing the inode lock. Another writer cannot get between choosing the end and writing there. Choosing the end only at open time would not prevent two independent descriptors from using the same old position.

[`user/appenddemo.c`](user/appenddemo.c) passes the **same `O_APPEND` requests to both builds**. The original kernel ignores the flag, so two independent writers produce `bbbbcccc` (8 bytes). The append-enabled kernel produces `aaaabbbbcccc` (12 bytes). The same four-process workload leaves only 1,280 bytes in the baseline because the writers overwrite one another, while the modified build preserves all 160 records, totaling 5,120 bytes. The checker validates record contents and sequence numbers. In append mode it also requires all forty records from every writer. A separate `appenddemo plain` control confirms that ordinary opens still overwrite on both builds. The append-mode checks also cover reads through an append descriptor and ordinary offset behavior.

The 32-byte records fit within one log-sized write chunk. Large writes can be split into several transactions, so this implementation does **not** guarantee atomicity for an arbitrary multi-chunk `write()`. It adds an open flag, not shell `>>` redirection.

## Automated comparisons and evidence

From the host shell, run:

```sh
python3 tests/compare.py --repeats 3
```

This clean-builds six configurations: baseline, scheduling only, memory only, pipe only, append only, and all four combined. Each configuration runs all four demonstrations and the plain-open control three times with one CPU and 128 MiB of RAM. The combined build also runs them on three CPUs. [`tests/run.py`](tests/run.py) drives the actual QEMU console, and `compare.py` validates the required results. The runner terminates QEMU after the commands finish.

To also run the unchanged upstream quick suite with compatible eager-memory semantics:

```sh
python3 tests/compare.py --repeats 3 --eager-regressions
```

That mode checks the baseline and a build with the scheduling, pipe, and append changes enabled, but heap growth still eager. The lazy memory change is checked by `memdemo`, including the combined four-feature build.

**Known compatibility limitation:** the unchanged `usertests -q` timed out in its startup memory probe under the lazy policy. Its `countfree()` helper repeatedly calls `sbrk(PGSIZE)` without touching the pages, assuming each successful call consumes physical memory. With lazy growth, it instead reserves virtual addresses toward the address-space limit. The [original 600-second timeout](results/combined-usertests-600s-timeout.txt), [short reproduction](results/combined-usertests-timeout.txt), and [reproduction metadata](results/lazy-upstream-limitation.json) preserve that result. This is **not** a passing full-kernel upstream regression, and `user/usertests.c` was not edited to hide it. The optional `--regressions` flag still requests the original baseline/combined suite and reports its failure or timeout rather than treating this limitation as a pass.

The captured console transcripts, compiler output, configuration flags, tool versions, and source SHA-256 values are saved in [`results/`](results/). Trailing whitespace is trimmed from the published text logs; printed results and measurements are unchanged. [`results/summary.json`](results/summary.json) records the final repeated comparisons. [`results/eager-regression-summary.json`](results/eager-regression-summary.json) preserves the separately run baseline and eager-policy upstream quick suites; their kernel and user source inputs match the final code. A completed comparison run does not mean the known incompatible lazy upstream suite passed. The hashes describe the tested working files, including their line endings, so a clone with different newline settings can have different hashes. `tests/test_runner.py` checks that a timed-out QEMU run keeps its partial console output, and `tests/test_manifest.py` checks that generated syscall assembly is excluded from the source-input manifest.

| Demonstration | Baseline observation | Modified observation |
|---|---|---|
| Scheduling, each worker over 12 CPU ticks | 12 timer preemptions | 3 timer preemptions |
| Ordinary `sbrk(160 MiB)` with 128 MiB RAM | Rejected | Reserved successfully; sparse accesses passed |
| 1,024-byte pipe write, consumer waits 5 ticks | Writer took 5 ticks | Writer took 0 ticks |
| Two independent file writers | `bbbbcccc`, 8 bytes | `aaaabbbbcccc`, 12 bytes |
| Same concurrent writers using `O_APPEND` | Overwrites leave 1,280 bytes | 160 intact records, 5,120 bytes |

Individual build switches are `-DLAB_QUANTUM=4`, `-DLAB_LAZY_HEAP=1`, `-DLAB_PIPE_SIZE=2048`, and `-DLAB_APPEND=1`. Set `LABFLAGS` to just one of those to isolate a topic, or to an empty string for the baseline. [`kernel/lab.h`](kernel/lab.h) provides the original-value defaults; the Makefile enables all four for an ordinary build.

## AI use

AI helped generate and modify the code, execute tests, write explanations, and produce the narrated recordings. The explanations distinguish existing xv6 mechanisms from project changes, and the results come from executed tests rather than invented examples. The local lecture slides were used to select and connect the topics; the slides themselves are not redistributed here.
