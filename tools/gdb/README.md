<!-- Copyright (c) 2014 Thomas Heller                                             -->
<!-- Copyright (c) 2016 Parsa Amini                                               -->
<!-- Copyright (c) 2026 Hartmut Kaiser                                            -->
<!--                                                                              -->
<!-- SPDX-License-Identifier: BSL-1.0                                             -->
<!-- Distributed under the Boost Software License, Version 1.0. (See accompanying -->
<!-- file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)        -->

# Debugging HPX threads with gdb

gdb only knows the OS threads of a process. In a hung HPX program they usually
sit idle in their scheduling loops, and the main thread waits for `hpx_main`:
the threads that matter are suspended HPX threads, which run on no OS thread,
so `thread apply all bt` doesn't show their stacks (an HPX thread that spins
without yielding runs on an OS thread, and `thread apply all bt` does show
it). `hpx.py` adds gdb commands that find the HPX threads and show their
stacks. The method (load the registers that a
suspended thread's context switch saved into an OS thread) is that of
Scimitar, https://github.com/parsa/scimitar.

## Use

    source /path/to/hpx/tools/gdb/hpx.py

at gdb's prompt or as a line of `~/.gdbinit`, with `/path/to/hpx` replaced by
the HPX source directory (gdb doesn't expand environment variables in
`source`).

| command | what it does |
|---|---|
| `hpx list threads [text]` | one line per HPX thread: id, pool, state, restart state, priority, parent, description and what it waits on (only the lines containing text) |
| `hpx thread info <id>` | the data of one HPX thread |
| `hpx bt <id> [n]` | the backtrace of a suspended HPX thread |
| `hpx bt all [state] [n]` | the backtraces of all HPX threads that have a stack to show, or only of those in state (e.g. `suspended`) |
| `hpx thread <id>` | show HPX thread `<id>` in the selected OS thread: from the frame it reports on (#1, or later if frames are inlined into the OS thread's newest one), `bt`, `frame`, `up`, `info locals` work on its stack (the frames before it stay the OS thread's own) |
| `hpx thread restore` | show the OS thread's own stack again (continuing the program does that too) |

A thread id is the address of the thread's `thread_data`
(`hpx::threads::get_self_id_data()` inside the thread, `thrd_` of a
`thread_id`); an `<id>` is a number or a variable that holds it (a variable
of the program, a member of one, `a.b` or `p->b`, or a convenience variable,
`$t`), other expressions are refused. The first thing to try on a hang is
usually `hpx list threads` and `hpx bt all`.

The commands call no functions of the program: they work on core files, and
on processes that hang while holding locks. On a running program, all its
threads have to be stopped (gdb's default all-stop mode): in non-stop mode,
stop them with `interrupt -a` first, else an HPX thread may resume while a
command reads its state and stack. `set non-stop off` has to come before the
program is started or attached to. They need HPX's debug information
(a Debug or RelWithDebInfo build).

## How it works

- **Finding the threads:** the runtime (the function static `runtime_` of
  `hpx::get_runtime_ptr()`) has a thread manager with the thread pools, each
  pool a scheduler, and each scheduler thread queues. Every queue holds the
  ids of the threads it owns in `thread_map_`. The commands search a
  scheduler's members for these maps, so they don't depend on the scheduler's
  layout. Threads that are only a task description so far (staged) and
  depleted threads are in no map.
- **A thread's state:** `current_state_` holds the `thread_schedule_state` in
  its upper 8 bits and the `thread_restart_state` in the next 8 bits
  (`libs/core/thread_support/include/hpx/thread_support/thread_enums.hpp`).
- **A suspended thread's stack:** the thread's coroutine saved its registers
  on its stack when it switched away:
  - HPX's own context on x86_64 Linux (`swapcontext64.ipp`): `m_sp` of the
    coroutine points to r15, r14, r13, r12, rdx, rax, rbx and rbp (offsets 0
    to 56); the address to continue at is at offset 64, the stack pointer
    after the switch is `m_sp + 72`.
  - Boost.Context (`HPX_WITH_GENERIC_CONTEXT_COROUTINES`, and the context on
    aarch64 and riscv64): `ctx_` of the coroutine is the `fcontext_t` that
    `jump_fcontext` returned, a pointer to the registers it saved. Their
    layout depends on the version of Boost.Context and on how it was built
    (e.g. the shadow stack on x86_64), so `hpx.py` reads it from the
    program's own `jump_fcontext`. If that fails (no symbol `jump_fcontext`,
    or code it doesn't know), the commands say that the thread's stack is
    unavailable rather than assume a layout. It knows `jump_fcontext` on
    x86_64, aarch64 and riscv64. On riscv64 (`jump_riscv64_sysv_elf_gas.S`)
    it saves fs0 to fs11, s0 to s11 and ra on the stack, and ra once more as
    the address to continue at; the stack is shown with s0 to s11 and ra.

  The commands show the thread's stack with these registers through a gdb
  unwinder (`gdb.unwinder`): it reports them as the registers of the caller
  of the selected OS thread's newest frame. No register is changed, which is
  why this works on core files too.

## Pitfalls

- **Active threads:** an HPX thread in state `active` runs on an OS thread
  right now. The registers saved in its context are stale; its stack is that
  of an OS thread (`thread apply all bt`). A thread that waits with
  `yield_while` is active or pending most of the time: look for it on the OS
  threads (frames `execution_agent::do_yield`, `yield_k` with a huge `k`).
- **Recycled threads:** a terminated thread's `thread_data` may already belong
  to a new thread.
- **gdb's expression parser** fails on some HPX names
  (`No type "execution" within class or namespace "hpx"`). In Python use
  `gdb.lookup_global_symbol`/`lookup_static_symbol` for variables,
  `gdb.lookup_type(name).pointer()` with `gdb.Value(addr).cast(...)` for
  casts, and `value["member"]` for members, as `hpx.py` does.
- **A process in a container** (such as the CI images): attach with the
  host's gdb after `set sysroot /proc/<pid>/root`.
- **Kill a hung test only after the dump:** killing its launcher
  (`hpxrun.py`) first takes the test with it.

## Diagnostics for timing-dependent hangs

A hang that depends on timing often goes away under a diagnostic that takes
time: seq_cst stores, a timed wait or writing to a file can each hide it. Keep
the diagnostic as small as possible, e.g. plain stores of thread ids
(`get_self_id_data()`) and object addresses into global variables, and read
everything afterwards in gdb (`gdb.lookup_global_symbol(name).value()`),
together with `hpx bt <id>` for the stored ids.
