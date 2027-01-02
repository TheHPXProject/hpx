#!/usr/bin/env python3
#
# Copyright (c) 2014 Thomas Heller
# Copyright (c) 2016 Parsa Amini
# Copyright (c) 2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

"""gdb commands for the HPX threads of a program (see README.md).

gdb only knows the OS threads of a process. These commands find the HPX
threads in the thread queues of the runtime's schedulers and show their state
and their stacks, also those of suspended threads: the context switch of a
thread saved its registers on its own stack, the commands show the
thread's stack with these registers (the method of Scimitar,
https://github.com/parsa/scimitar), through an unwinder: no register is
changed.

    hpx list threads [text]   all HPX threads (only those whose state,
                              priority or descriptions contain text)
    hpx thread info <id>      the data of one HPX thread
    hpx thread <id>           show HPX thread <id> in the selected OS thread
                              from frame #1 on (bt, frame, up, ... then work
                              on its stack; a later frame if the OS thread's
                              newest frames are inlined)
    hpx thread restore        show the OS thread's own stack again
    hpx bt <id> [n]           backtrace of HPX thread <id>
    hpx bt all [state] [n]    backtraces of all HPX threads (only those in
                              state, e.g. suspended)

A thread id is the address of the thread's thread_data. Nothing here calls
functions of the program, so the commands work on core files too, and on
processes that hang while holding locks.
"""

import re

import gdb
import gdb.unwinder

# The context switch of HPX's own x86_64 context (x86_linux_context,
# libs/core/coroutines/src/swapcontext64.ipp) pushes rbp, rbx, rax, rdx, r12,
# r13, r14, r15 and saves the stack pointer in m_sp; the address to continue
# at follows them.
HPX_X86_64_CONTEXT = {
    "regs": {"r15": 0, "r14": 8, "r13": 16, "r12": 24, "rdx": 32, "rax": 40,
             "rbx": 48, "rbp": 56},
    "pc": 64,
    "sp": 72,
}

# Boost.Context's fcontext (the generic context, HPX_WITH_GENERIC_CONTEXT_
# COROUTINES, and the context on aarch64) points to the registers that
# jump_fcontext saved. Their layout depends on the version of Boost.Context
# and on how it was built (e.g. the shadow stack on x86_64), so it is read
# from the program's own jump_fcontext (see fcontext_layout); there is no
# layout to assume for a program whose jump_fcontext can't be read. Of what
# jump_fcontext saves on aarch64, the stack is shown with the general purpose
# callee-saved registers (not d8 to d15).
AARCH64_SAVED_REGISTERS = frozenset("x%d" % i for i in range(19, 31))

# On riscv64 jump_fcontext saves fs0 to fs11, s0 to s11 and ra, and ra once
# more as the address to continue at; the stack is shown with the general
# purpose callee-saved registers (s0 to s11) and ra, not fs0 to fs11.
RISCV64_SAVED_REGISTERS = frozenset(["ra"] + ["s%d" % i for i in range(12)])

# hpx::threads::thread_schedule_state (libs/core/thread_support/include/hpx/
# thread_support/thread_enums.hpp), in the upper 8 bits of the thread's state
SCHEDULE_STATES = ["unknown", "active", "pending", "suspended", "depleted",
                   "terminated", "staged", "pending_do_not_schedule",
                   "pending_boost"]

# hpx::threads::thread_restart_state, in the next 8 bits
RESTART_STATES = ["unknown", "signaled", "timeout", "terminate", "abort"]


def arch_name():
    name = gdb.selected_inferior().architecture().name()
    if "aarch64" in name:
        return "aarch64"
    if "x86-64" in name or "x86_64" in name:
        return "x86_64"
    if "riscv" in name:
        # gdb calls it riscv:rv64; HPX runs only on 64-bit RISC-V
        return "riscv64"
    return name


def read_word(addr):
    mem = gdb.selected_inferior().read_memory(addr, 8)
    return int.from_bytes(mem.tobytes(), "little")


def field(value, *names):
    """value[names[0]][names[1]]..., None if a member doesn't exist (members of
    base classes are found too)."""
    try:
        for name in names:
            value = value[name]
        return value
    except (gdb.error, KeyError, TypeError):
        return None


def to_int(value):
    return int(value.cast(gdb.lookup_type("unsigned long")))


def type_name(gdb_type):
    """The name of a type without typedefs and without "class "/"struct "."""
    t = gdb_type.strip_typedefs()
    name = t.tag or t.name or str(t)
    # str() of a pointer type names its target as "struct X *"
    for prefix in ("class ", "struct ", "union ", "enum "):
        if name.startswith(prefix):
            return name[len(prefix):]
    return name


def c_string(value):
    try:
        return value.string() if int(value) != 0 else ""
    except (gdb.error, gdb.MemoryError, UnicodeDecodeError):
        return "?"


###############################################################################
# Standard library containers, through gdb's pretty printers of the standard
# library where they exist, otherwise through libstdc++'s members


def children(value):
    """The elements of a standard container."""
    vis = gdb.default_visualizer(value)
    if vis is not None and hasattr(vis, "children"):
        # The printers of the standard library look up the types of their
        # nodes, e.g. std::__detail::_Hash_node<T, false> for an unordered
        # set. Debug information doesn't always have them (libstdc++ 13 with
        # gcc 13, RelWithDebInfo), and then the printer fails at its first
        # element. Collect all elements first, so that a printer that fails
        # leaves nothing half done, and walk libstdc++'s members below
        # instead.
        try:
            elements = [child for _, child in vis.children()]
        except gdb.error:
            elements = None
        if elements is not None:
            for child in elements:
                yield child
            return
    tname = type_name(value.type)
    if tname.startswith("std::vector<"):
        begin = value["_M_impl"]["_M_start"]
        end = value["_M_impl"]["_M_finish"]
        for i in range(int(end - begin)):
            yield (begin + i).dereference()
    elif tname.startswith("std::array<"):
        # _M_elems is a C array, or an empty struct for a std::array of size 0
        elems = value["_M_elems"]
        etype = elems.type.strip_typedefs()
        if etype.code == gdb.TYPE_CODE_ARRAY:
            low, high = etype.range()
            for i in range(low, high + 1):
                yield elems[i]
    elif tname.startswith("std::unordered_set<"):
        elem_type = value.type.strip_typedefs().template_argument(0)
        node = value["_M_h"]["_M_before_begin"]["_M_nxt"]
        node_size = gdb.lookup_type("void").pointer().sizeof
        while int(node) != 0:
            addr = int(node) + node_size
            yield gdb.Value(addr).cast(elem_type.pointer()).dereference()
            node = node["_M_nxt"]


def pointer_member(value, name, depth=8):
    """The first member called name of pointer type in value or its bases
    (a std::tuple has one _M_head_impl per element, the deleter's is no
    pointer)."""
    vtype = value.type.strip_typedefs()
    if depth == 0 or vtype.code != gdb.TYPE_CODE_STRUCT:
        return None
    for f in vtype.fields():
        if f.is_base_class:
            found = pointer_member(value.cast(f.type), name, depth - 1)
            if found is not None:
                return found
        elif f.name == name and \
                f.type.strip_typedefs().code == gdb.TYPE_CODE_PTR:
            return value[f]
        elif f.name is not None and f.name.startswith("_M_") and \
                f.type.strip_typedefs().code == gdb.TYPE_CODE_STRUCT:
            found = pointer_member(value[f], name, depth - 1)
            if found is not None:
                return found
    return None


def std_string(value):
    """The contents of a std::string."""
    ptr = field(value, "_M_dataplus", "_M_p")
    if ptr is not None:
        return c_string(ptr)
    vis = gdb.default_visualizer(value)
    if vis is not None:
        return str(vis.to_string()).strip('"')
    return str(value)


def smart_pointer_target(value):
    """The raw pointer held by a std::unique_ptr or a std::shared_ptr."""
    tname = type_name(value.type)
    if tname.startswith("std::unique_ptr<"):
        vis = gdb.default_visualizer(value)
        if vis is not None and hasattr(vis, "children"):
            for _, child in vis.children():
                if child.type.strip_typedefs().code == gdb.TYPE_CODE_PTR:
                    return child
        return pointer_member(value, "_M_head_impl")
    if tname.startswith("std::shared_ptr<"):
        return field(value, "_M_ptr")
    return None


###############################################################################
# Finding the HPX threads


def runtime_pointer():
    """The hpx::runtime* of the program (the function static of
    hpx::get_runtime_ptr())."""
    for name in ("hpx::get_runtime_ptr()::runtime_",
                 "'hpx::get_runtime_ptr()::runtime_'"):
        try:
            sym = gdb.lookup_static_symbol(name)
            if sym is not None:
                return sym.value()
        except gdb.error:
            pass
        try:
            return gdb.parse_and_eval(name)
        except gdb.error:
            pass
    func = gdb.lookup_global_symbol("hpx::get_runtime_ptr()")
    if func is None:
        func = gdb.lookup_static_symbol("hpx::get_runtime_ptr()")
    if func is not None:
        block = gdb.block_for_pc(int(func.value().address))
        while block is not None:
            for sym in block:
                if sym.name == "runtime_":
                    return sym.value()
            block = block.superblock
    raise gdb.GdbError("can't find hpx::get_runtime_ptr()::runtime_ (are "
                       "HPX's symbols loaded?)")


def thread_pools():
    """(name, pool) of each thread pool of the runtime."""
    rt = runtime_pointer()
    if int(rt) == 0:
        raise gdb.GdbError("the runtime isn't running (runtime_ is null)")
    rt = rt.dereference()
    rt = rt.cast(rt.dynamic_type)
    tm = smart_pointer_target(rt["thread_manager_"])
    for pool in children(tm.dereference()["pools_"]):
        ptr = smart_pointer_target(pool)
        if ptr is None or int(ptr) == 0:
            continue
        obj = ptr.dereference()
        obj = obj.cast(obj.dynamic_type)
        name = field(obj, "id_", "name_")
        yield (std_string(name) if name is not None else "?"), obj


def thread_maps(value, depth, seen):
    """The thread_map_ members of the thread queues reachable from value (a
    scheduler): every thread queue knows the threads it owns there."""
    if depth == 0:
        return
    vtype = value.type.strip_typedefs()
    if vtype.code == gdb.TYPE_CODE_PTR:
        if int(value) == 0 or int(value) in seen:
            return
        target = vtype.target().strip_typedefs()
        if target.code != gdb.TYPE_CODE_STRUCT or \
                not type_name(target).startswith("hpx::"):
            return
        seen.add(int(value))
        yield from thread_maps(value.dereference(), depth - 1, seen)
        return
    if vtype.code == gdb.TYPE_CODE_ARRAY:
        low, high = vtype.range()
        for i in range(low, min(high, 4096) + 1):
            yield from thread_maps(value[i], depth - 1, seen)
        return
    if vtype.code != gdb.TYPE_CODE_STRUCT:
        return
    tname = type_name(vtype)
    if tname.startswith("std::"):
        ptr = smart_pointer_target(value)
        if ptr is not None:
            yield from thread_maps(ptr, depth, seen)
        elif tname.startswith(("std::vector<", "std::array<")):
            # only containers whose elements may lead to a thread queue
            try:
                elem = type_name(vtype.template_argument(0))
            except (gdb.error, RuntimeError):
                return
            if not elem.startswith(("hpx::", "std::unique_ptr<hpx::")):
                return
            try:
                for child in children(value):
                    yield from thread_maps(child, depth - 1, seen)
            except gdb.error:
                return
        return
    if not tname.startswith("hpx::"):
        return
    for f in vtype.fields():
        if f.artificial or not hasattr(f, "bitpos"):
            continue
        if f.name == "thread_map_":
            yield value[f]
            continue
        try:
            if f.is_base_class:
                yield from thread_maps(value.cast(f.type), depth, seen)
            elif f.name is not None:
                yield from thread_maps(value[f], depth - 1, seen)
        except gdb.error:
            # a member gdb can't read (incomplete type, optimized out)
            continue


def hpx_threads():
    """(pool name, thread_data address) of every HPX thread (except depleted
    ones, which belong to no queue)."""
    seen_threads = set()
    for name, pool in thread_pools():
        sched = smart_pointer_target(pool["sched_"]) \
            if field(pool, "sched_") is not None else None
        if sched is None or int(sched) == 0:
            continue
        sched = sched.dereference()
        sched = sched.cast(sched.dynamic_type)
        # a map that can't be read completely (e.g. a node missing from a core
        # file) ends with what was read, the other maps follow; queues that
        # can't be read end the pool's maps, the other pools follow
        try:
            for tmap in thread_maps(sched, 8, set()):
                try:
                    for tid in children(tmap):
                        thrd = field(tid, "thrd_")
                        addr = int(thrd) if thrd is not None else 0
                        if addr != 0 and addr not in seen_threads:
                            seen_threads.add(addr)
                            yield name, addr
                except gdb.error as e:
                    gdb.write("a thread map of pool %s can't be read "
                              "completely, its other threads are left out: "
                              "%s\n" % (name, e))
        except gdb.error as e:
            gdb.write("the queues of pool %s can't be read completely, the "
                      "pool's other threads are left out: %s\n" % (name, e))


###############################################################################
# One HPX thread


class HpxThread:
    def __init__(self, addr):
        self.addr = addr
        data_type = gdb.lookup_type("hpx::threads::thread_data")
        self.data = gdb.Value(addr).cast(data_type.pointer()).dereference()

    def state(self):
        """(schedule state, restart state) as names."""
        word = field(self.data, "current_state_", "_M_i", "state_")
        if word is None:
            word = field(self.data, "current_state_", "__a_", "__a_value",
                         "state_")
        if word is None:
            return "?", "?"
        word = int(word)
        st, ex = (word >> 56) & 0xff, (word >> 48) & 0xff
        return (SCHEDULE_STATES[st] if st < len(SCHEDULE_STATES) else str(st),
                RESTART_STATES[ex] if ex < len(RESTART_STATES) else str(ex))

    def description(self, member="description_"):
        desc = field(self.data, member, "data_")
        if desc is None:
            return "?"
        kind = str(field(self.data, member, "type_"))
        if kind.endswith("address"):
            addr = to_int(desc["addr_"])
            if hasattr(gdb, "format_address"):
                return gdb.format_address(addr)
            return "0x%x" % addr
        return c_string(desc["desc_"])

    def priority(self):
        prio = field(self.data, "priority_")
        return str(prio).split("::")[-1] if prio is not None else "?"

    def parent(self):
        parent = field(self.data, "parent_thread_id_", "thrd_")
        return int(parent) if parent is not None else 0

    def saved_context(self):
        """(registers, layout) of the suspended thread: the address the saved
        registers start at and the layout of HPX_X86_64_CONTEXT or of
        fcontext_layout."""
        # thread_data_state::is_stackless: a stackless thread is no
        # thread_data_stackful, and has no context to read
        flags = field(self.data, "state_")
        if flags is not None and int(flags) & 0x04:
            raise gdb.GdbError("0x%x is a stackless HPX thread (it has no "
                               "stack of its own)" % self.addr)
        stackful = gdb.lookup_type("hpx::threads::thread_data_stackful")
        thrd = gdb.Value(self.addr).cast(stackful.pointer()).dereference()
        impl = field(thrd, "coroutine_", "impl_")
        if impl is None:
            raise gdb.GdbError("0x%x is not a stackful HPX thread (stackless "
                               "threads have no stack of their own)" %
                               self.addr)
        sp = field(impl, "m_sp")
        if sp is not None:
            if arch_name() != "x86_64":
                raise gdb.GdbError("x86_linux_context on " + arch_name())
            return to_int(sp), HPX_X86_64_CONTEXT
        fctx = field(impl, "ctx_")
        if fctx is not None:
            return to_int(fctx), fcontext_layout()
        raise gdb.GdbError("unknown coroutine context (neither m_sp nor ctx_ "
                           "in %s)" % impl.type)


###############################################################################
# The layout of Boost.Context's fcontext, from the program's jump_fcontext

# by the architecture and the address of jump_fcontext, cleared when gdb
# unloads the object files (another program or core file)
_fcontext_layouts = {}


def _number(text):
    text = text.strip().lstrip("#$")
    return int(text, 0) if text else 0


def _parse_x86_64(lines):
    regs, pc, sp = {}, None, None
    cur, base, switched = 0, None, False
    loaded = {}
    for line in lines:
        ins = line.split(None, 1)
        if not ins:
            continue
        op, args = ins[0], (ins[1] if len(ins) > 1 else "")
        args = args.split("#")[0].replace(" ", "")
        if not switched:
            m = re.fullmatch(r"(-?0x[0-9a-f]+|-?\d+)?\(%rsp\),%rsp", args)
            if op.startswith("lea") and m:
                cur += _number(m.group(1) or "0")
                continue
            m = re.fullmatch(r"%(r\w+),(-?0x[0-9a-f]+|-?\d+)?\(%rsp\)", args)
            if op.startswith("mov") and m and m.group(1) != "rcx":
                regs[m.group(1)] = cur + _number(m.group(2) or "0")
                continue
            if op.startswith("mov") and args == "%rsp,%rax":
                base = cur
                continue
            if op.startswith("mov") and args == "%rdi,%rsp":
                switched, cur = True, 0
            continue
        m = re.fullmatch(r"(-?0x[0-9a-f]+|-?\d+)?\(%rsp\),%rsp", args)
        if op.startswith("lea") and m:
            cur += _number(m.group(1) or "0")
            continue
        m = re.fullmatch(r"(-?0x[0-9a-f]+|-?\d+)?\(%rsp\),%(r\w+)", args)
        if op.startswith("mov") and m:
            loaded[m.group(2)] = cur + _number(m.group(1) or "0")
            continue
        m = re.fullmatch(r"\*%(r\w+)", args)
        if op.startswith("jmp") and m:
            pc = loaded.get(m.group(1))
            sp = cur
            break
    if base is None or pc is None or not regs:
        return None
    return {"regs": {r: off - base for r, off in regs.items()},
            "pc": pc, "sp": sp}


def _parse_aarch64(lines):
    regs, pc, sp = {}, None, None
    cur, base, switched = 0, None, False
    for line in lines:
        ins = line.split(None, 1)
        if not ins:
            continue
        op, args = ins[0], (ins[1] if len(ins) > 1 else "")
        args = args.split("//")[0].replace(" ", "")
        if not switched:
            m = re.fullmatch(r"sp,sp,#?(0x[0-9a-f]+|\d+)", args)
            if op == "sub" and m:
                cur -= _number(m.group(1))
                continue
            m = re.fullmatch(
                r"(x\d+),(x\d+),\[sp(?:,#?(-?0x[0-9a-f]+|-?\d+))?\]", args)
            if op == "stp" and m:
                off = _number(m.group(3) or "0")
                regs[m.group(1)] = cur + off
                regs[m.group(2)] = cur + off + 8
                continue
            m = re.fullmatch(r"(x\d+),\[sp(?:,#?(-?0x[0-9a-f]+|-?\d+))?\]",
                             args)
            if op == "str" and m:
                # the return address, saved as the pc
                pc = cur + _number(m.group(2) or "0")
                continue
            if op == "mov" and re.fullmatch(r"x\d+,sp", args):
                # the fcontext: the stack pointer after saving
                base = cur
                continue
            if op == "mov" and re.fullmatch(r"sp,x\d+", args):
                switched, cur = True, 0
            continue
        m = re.fullmatch(r"sp,sp,#?(0x[0-9a-f]+|\d+)", args)
        if op == "add" and m:
            cur += _number(m.group(1))
            continue
        if op == "ret":
            sp = cur
            break
    if base is None or pc is None or sp is None or not regs:
        return None
    regs = {r: off - base for r, off in regs.items()
            if r in AARCH64_SAVED_REGISTERS}
    return {"regs": regs, "pc": pc - base, "sp": sp}


def _parse_riscv64(lines):
    """The layout of Boost.Context's jump_fcontext for riscv64
    (jump_riscv64_sysv_elf_gas.S): it makes room on the stack (addi sp,sp,-N),
    saves the registers there (sd, fsd), keeps the stack pointer as the
    fcontext (mv a2,sp), switches to the other context's stack (mv sp,a0),
    loads its registers and the address to continue at (ld a2,off(sp)), frees
    the room (addi sp,sp,N) and jumps (jr a2)."""
    regs, pc, sp = {}, None, None
    cur, base, switched = 0, None, False
    loaded = {}
    # x8 is both s0 and fp; the disassembler may use either name
    alias = {"fp": "s0"}
    # the stack adjustment: older disassemblers (e.g. gdb 13) print addi with
    # an immediate as add, and the compressed form may show as c.addi16sp
    adjust = ("addi", "add", "c.addi16sp", "c.addi")
    adjusted = [False, False]
    for line in lines:
        ins = line.split(None, 1)
        if not ins:
            continue
        op, args = ins[0], (ins[1] if len(ins) > 1 else "")
        args = args.split("#")[0].replace(" ", "")
        if not switched:
            m = re.fullmatch(r"sp,(?:sp,)?(-?0x[0-9a-f]+|-?\d+)", args)
            if op in adjust and m:
                cur += _number(m.group(1))
                adjusted[0] = True
                continue
            m = re.fullmatch(r"(\w+),(-?0x[0-9a-f]+|-?\d+)?\(sp\)", args)
            if op in ("sd", "c.sdsp") and m:
                r = alias.get(m.group(1), m.group(1))
                off = cur + _number(m.group(2) or "0")
                if r == "ra" and "ra" in regs:
                    # ra a second time: the address to continue at
                    pc = off
                else:
                    regs[r] = off
                continue
            if op == "mv" and re.fullmatch(r"\w+,sp", args):
                # the fcontext: the stack pointer after saving
                base = cur
                continue
            if op == "mv" and re.fullmatch(r"sp,\w+", args):
                switched, cur = True, 0
            continue
        m = re.fullmatch(r"(\w+),(-?0x[0-9a-f]+|-?\d+)?\(sp\)", args)
        if op in ("ld", "c.ldsp") and m:
            loaded[alias.get(m.group(1), m.group(1))] = \
                cur + _number(m.group(2) or "0")
            continue
        m = re.fullmatch(r"sp,(?:sp,)?(-?0x[0-9a-f]+|-?\d+)", args)
        if op in adjust and m:
            cur += _number(m.group(1))
            adjusted[1] = True
            continue
        if op in ("jr", "jalr", "c.jr") or (op == "ret" and not args):
            # the address jumped to was loaded from the other context, at the
            # offset where this one saved its own (pc, from the second ra)
            target = args.split(",")[-1].split("(")[0] if args else "ra"
            if pc is None and target in loaded and base is not None:
                # loaded counts from the fcontext, pc from before saving
                pc = loaded[target] + base
            sp = cur
            break
    # without the stack adjustments the offsets and the stack pointer would be
    # wrong: a layout that isn't understood is rejected, not guessed
    if base is None or pc is None or sp is None or not regs or \
            not all(adjusted) or sp <= 0:
        return None
    regs = {r: off - base for r, off in regs.items()
            if r in RISCV64_SAVED_REGISTERS}
    return {"regs": regs, "pc": pc - base, "sp": sp}


def _jump_fcontext_address():
    try:
        sym = gdb.lookup_global_symbol("jump_fcontext") or \
            gdb.lookup_static_symbol("jump_fcontext")
        if sym is not None:
            return int(sym.value().address)
        return int(gdb.parse_and_eval("(long)&jump_fcontext"))
    except gdb.error:
        return None


def _image_of(address):
    """What identifies the image at address for the layout cache: its build
    id, or else the program space (an image is replaced in a program space
    only when its symbols are reloaded, which clears the cache)."""
    progspace = gdb.current_progspace()
    if address is None:
        return progspace
    try:
        objfile = progspace.objfile_for_address(address)
    except (AttributeError, gdb.error):
        # objfile_for_address is there since gdb 9
        objfile = None
    build_id = objfile.build_id if objfile is not None else None
    return build_id if build_id else progspace


def fcontext_layout():
    arch = arch_name()
    start = _jump_fcontext_address()
    # also the image jump_fcontext is in (its build id, or else the program
    # space, which is the inferior's): two inferiors may have it at the same
    # address and with the same file names, but with different versions of
    # Boost.Context
    key = (arch, _image_of(start), start)
    if key in _fcontext_layouts:
        return _fcontext_layouts[key]
    layout = None
    try:
        if start is None:
            raise gdb.error("no jump_fcontext")
        flavor = gdb.parameter("disassembly-flavor") \
            if arch == "x86_64" else None
        if flavor is not None and flavor != "att":
            gdb.execute("set disassembly-flavor att", to_string=True)
        try:
            dis = gdb.selected_inferior().architecture().disassemble(
                start, count=64)
        finally:
            if flavor is not None and flavor != "att":
                gdb.execute("set disassembly-flavor " + flavor,
                            to_string=True)
        lines = [d["asm"] for d in dis]
        if arch == "x86_64":
            layout = _parse_x86_64(lines)
        elif arch == "aarch64":
            layout = _parse_aarch64(lines)
        elif arch == "riscv64":
            layout = _parse_riscv64(lines)
    except gdb.error:
        layout = None
    if layout is None:
        # not cached: the next try may find jump_fcontext (a shared library
        # loaded later)
        raise gdb.GdbError(
            "can't read the layout of Boost.Context's jump_fcontext in this "
            "program (%s), which depends on the version of Boost.Context: the "
            "HPX thread's stack is unavailable" % arch)
    _fcontext_layouts[key] = layout
    return layout


###############################################################################
# Loading a thread's registers into an OS thread


# gdb.unwinder.FrameId exists from gdb 14 on; before, create_unwind_info takes
# any object with the attributes sp and pc
_FrameId = getattr(gdb.unwinder, "FrameId", None)
if _FrameId is None:
    class _FrameId:
        def __init__(self, sp, pc):
            self.sp = sp
            self.pc = pc


class HpxThreadUnwinder(gdb.unwinder.Unwinder):
    """Shows a suspended HPX thread in an OS thread without changing any
    register (which a core file doesn't allow): the OS thread's newest frame
    (#0, with the frames inlined into it) stays, its caller (#1 on) is the HPX
    thread's stack, with the registers the thread's context switch saved."""

    def __init__(self):
        super().__init__("hpx-thread")
        self.os_thread = None    # (inferior number, thread number)
        self.values = None       # register name: value
        # the level of the OS thread's newest frame that isn't inlined: gdb
        # unwinds only real frames, and inlined frames above one (a libc
        # with debug information inlines its futex wait, for one) come first
        self.level = 0

    def __call__(self, pending_frame):
        if self.values is None or pending_frame.level() != self.level:
            return None
        current = gdb.selected_thread()
        if current is None or \
                (current.inferior.num, current.num) != self.os_thread:
            return None
        sp_name, pc_name = ("rsp", "rip") if arch_name() == "x86_64" \
            else ("sp", "pc")
        # gdb wants each caller at a higher stack address than its callee: the
        # id of frame #0 gets one just below the HPX thread's stack pointer
        # (the HPX thread's stack is not where the OS thread's is)
        frame_sp = self.values[sp_name] - 16
        frame_id = _FrameId(
            gdb.Value(frame_sp).cast(
                pending_frame.read_register(sp_name).type),
            pending_frame.read_register(pc_name))
        info = pending_frame.create_unwind_info(frame_id)
        for name, value in self.values.items():
            reg_type = pending_frame.read_register(name).type
            info.add_saved_register(name, gdb.Value(value).cast(reg_type))
        return info


class State:
    def __init__(self):
        self.unwinder = HpxThreadUnwinder()
        gdb.unwinder.register_unwinder(None, self.unwinder, replace=True)

    def load(self, thread):
        start, layout = thread.saved_context()
        values = {r: read_word(start + off)
                  for r, off in layout["regs"].items()}
        sp_name, pc_name = ("rsp", "rip") if arch_name() == "x86_64" \
            else ("sp", "pc")
        values[pc_name] = read_word(start + layout["pc"])
        values[sp_name] = start + layout["sp"]
        current = gdb.selected_thread()
        # the OS thread's own frames, without the overlay, to find its
        # newest real frame
        self.unwinder.values = None
        gdb.invalidate_cached_frames()
        level = 0
        frame = gdb.newest_frame()
        while frame is not None and frame.type() == gdb.INLINE_FRAME:
            level += 1
            frame = frame.older()
        self.unwinder.level = level
        self.unwinder.os_thread = (current.inferior.num, current.num)
        self.unwinder.values = values
        gdb.invalidate_cached_frames()

    def top_level(self):
        """The level of the HPX thread's top frame: the caller of the OS
        thread's newest real frame (#1 unless inlined frames come first)."""
        return self.unwinder.level + 1

    def confirm(self, thread):
        """Raises if the frame at top_level() of the selected OS thread isn't
        the HPX thread's top frame (the unwinder 'hpx-thread' disabled, or
        another unwinder in front of it)."""
        pc_name = "rip" if arch_name() == "x86_64" else "pc"
        top = self.top_level()
        try:
            caller = gdb.newest_frame()
            for _ in range(top):
                if caller is None:
                    break
                caller = caller.older()
            ok = caller is not None and \
                caller.pc() == self.unwinder.values[pc_name]
        except gdb.error:
            ok = False
        if not ok:
            raise gdb.GdbError(
                "the stack of HPX thread 0x%x is unavailable: frame #%d isn't "
                "its frame (is the unwinder 'hpx-thread' enabled? see 'info "
                "unwinder')" % (thread.addr, top))

    def saved(self):
        """what is shown now and the selected frame's level, for
        reinstate"""
        try:
            level = gdb.selected_frame().level()
        except gdb.error:
            level = None
        # (the unwind level belongs to the OS thread shown, it is saved with
        # it)
        return (self.unwinder.os_thread, self.unwinder.values,
                self.unwinder.level, level)

    def reinstate(self, saved):
        """shows again what saved() saw, and selects the frame of the same
        level (invalidating the frames selects frame #0) if it's there"""
        (self.unwinder.os_thread, self.unwinder.values, self.unwinder.level,
         level) = saved
        gdb.invalidate_cached_frames()
        if not level:
            return
        try:
            frame = gdb.newest_frame()
            for _ in range(level):
                frame = frame.older()
                if frame is None:
                    return
            frame.select()
        except gdb.error:
            pass

    def restore(self):
        if self.unwinder.values is None:
            return
        self.unwinder.values = None
        self.unwinder.os_thread = None
        self.unwinder.level = 0
        gdb.invalidate_cached_frames()


state = State()


# a name (also qualified, or a convenience variable), then members of it
_ID_NAME = re.compile(r"\$?[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*")
_ID_MEMBER = re.compile(r"(\.|->)([A-Za-z_]\w*)")


def parse_thread_id(arg):
    """A number, or a variable (or member, or convenience variable) holding
    the id. Only the name is looked up by gdb; the members are taken here,
    '->' only through a pointer: nothing of the program runs (no function,
    no overloaded operator, no assignment)."""
    arg = arg.strip()
    try:
        return int(arg, 0)
    except ValueError:
        pass
    refuse = gdb.GdbError(
        "give the id as a number or a variable (a.b, p->b, $v): %s" % arg)
    m = _ID_NAME.match(arg)
    if m is None:
        raise refuse
    try:
        value = gdb.parse_and_eval(m.group(0))
        pos = m.end()
        while pos < len(arg):
            member = _ID_MEMBER.match(arg, pos)
            if member is None:
                raise refuse
            if member.group(1) == "->":
                if value.type.strip_typedefs().code != gdb.TYPE_CODE_PTR:
                    raise refuse
                value = value.dereference()
            value = value[member.group(2)]
            pos = member.end()
        return int(value)
    except gdb.error as e:
        raise gdb.GdbError("not a thread id: %s (%s)" % (arg, e))


def check_has_stack(thread):
    """Whether thread has saved registers to show: it ran and switched away
    (suspended, or pending after a yield)."""
    st, _ = thread.state()
    if st == "active":
        gdb.write("HPX thread 0x%x is active: it runs on an OS thread now, its "
                  "saved registers are stale (see 'info threads' and 'thread "
                  "apply all bt')\n" % thread.addr)
        return False
    if st == "terminated":
        gdb.write("HPX thread 0x%x has terminated\n" % thread.addr)
        return False
    try:
        start, _ = thread.saved_context()
    except gdb.GdbError as e:
        gdb.write("%s\n" % e)
        return False
    if start == 0 or is_startup_context(thread):
        gdb.write("HPX thread 0x%x has not run yet: it has no stack to show\n"
                  % thread.addr)
        return False
    return True


def is_startup_context(thread):
    """Whether the thread's saved context is one set up for a task that hasn't
    run yet (a stackful thread reused for a new task gets one): its pc is
    where the context starts, in make_fcontext (Boost.Context's trampoline)
    or at the start of a function (HPX's own context), not a return address
    behind a context switch as for a thread that yielded."""
    start, layout = thread.saved_context()
    if layout is HPX_X86_64_CONTEXT or "pc" not in layout:
        pc_offset = HPX_X86_64_CONTEXT["pc"]
    else:
        pc_offset = layout["pc"]
    try:
        pc = read_word(start + pc_offset)
        symbol = gdb.execute("info symbol 0x%x" % pc, to_string=True)
    except gdb.error:
        return False
    # "<name> + <offset> in section <s>" or "<name> in section <s>"; the name
    # may contain spaces (a template's arguments, "(anonymous namespace)")
    m = re.match(r"(.+?)( \+ \d+)? in section ", symbol)
    if m is None:
        return False
    return m.group(1) == "make_fcontext" or m.group(2) is None


###############################################################################
# The commands


class Hpx(gdb.Command):
    """Commands for the HPX threads of the program, see 'help hpx list
threads', 'help hpx thread', 'help hpx bt'."""

    def __init__(self):
        super().__init__("hpx", gdb.COMMAND_USER, gdb.COMPLETE_NONE, True)


class HpxList(gdb.Command):
    """List the state of the HPX program: 'hpx list threads'."""

    def __init__(self):
        super().__init__("hpx list", gdb.COMMAND_USER, gdb.COMPLETE_NONE,
                         True)


class HpxListThreads(gdb.Command):
    """hpx list threads [text]: one line per HPX thread (its id, pool, state,
restart state, priority, parent thread, description and what it waits on); with
text only the threads whose line contains it."""

    def __init__(self):
        super().__init__("hpx list threads", gdb.COMMAND_USER,
                         gdb.COMPLETE_NONE)

    def invoke(self, arg, from_tty):
        text = arg.strip()
        count = 0
        gdb.write("%-18s %-10s %-11s %-9s %-8s %-18s %s\n" % (
            "thread", "pool", "state", "restart", "priority", "parent",
            "description / waits on"))
        for pool, addr in hpx_threads():
            # a thread that can't be read (e.g. missing from a core file)
            # doesn't stop the others
            try:
                t = HpxThread(addr)
                st, ex = t.state()
                line = "0x%-16x %-10s %-11s %-9s %-8s 0x%-16x %s / %s" % (
                    addr, pool[:10], st, ex, t.priority(), t.parent(),
                    t.description(), t.description("lco_description_"))
            except gdb.error as e:
                line = "0x%-16x %-10s can't be read: %s" % (addr, pool[:10], e)
            if text and text not in line:
                continue
            gdb.write(line + "\n")
            count += 1
        gdb.write("%d HPX threads\n" % count)


class HpxThreadCmd(gdb.Command):
    """hpx thread <id>: show the suspended HPX thread <id> (its thread_data
address) in the selected OS thread: frame #0 stays the OS thread's own frame,
from frame #1 on bt, frame, up, info locals and so on work on the HPX thread's
stack (from a later frame if frames are inlined into the OS thread's newest
one). 'hpx thread restore' shows the OS thread's own stack again (continuing
the program does that too)."""

    def __init__(self):
        super().__init__("hpx thread", gdb.COMMAND_USER, gdb.COMPLETE_NONE,
                         True)

    def invoke(self, arg, from_tty):
        argv = gdb.string_to_argv(arg)
        if len(argv) != 1:
            raise gdb.GdbError("usage: hpx thread <id> | restore | info <id>")
        if argv[0] == "restore":
            state.restore()
            return
        thread = HpxThread(parse_thread_id(argv[0]))
        if not check_has_stack(thread):
            return
        # everything that can fail before the overlay is shown, or inside
        # the rollback block
        # (read before the overlay is shown: a failure leaves the view as it
        # was)
        description = thread.description()
        os_thread = gdb.selected_thread().num
        saved = state.saved()
        try:
            state.load(thread)
            state.confirm(thread)
            top = state.top_level()
            # (hex, so that 'set input-radix' doesn't change it)
            frame = gdb.execute("frame 0x%x" % top, to_string=True)
        except BaseException:
            state.reinstate(saved)
            raise
        gdb.write("HPX thread 0x%x (%s) in OS thread %d from frame #%d on "
                  "(the frames before it are the OS thread's own), 'hpx "
                  "thread restore' to go back\n%s" % (
                      thread.addr, description, os_thread, top, frame))


class HpxThreadRestore(gdb.Command):
    """hpx thread restore: show the OS thread's own stack again."""

    def __init__(self):
        super().__init__("hpx thread restore", gdb.COMMAND_USER,
                         gdb.COMPLETE_NONE)

    def invoke(self, arg, from_tty):
        state.restore()


class HpxThreadInfo(gdb.Command):
    """hpx thread info <id>: the data of HPX thread <id>."""

    def __init__(self):
        super().__init__("hpx thread info", gdb.COMMAND_USER,
                         gdb.COMPLETE_NONE)

    def invoke(self, arg, from_tty):
        thread = HpxThread(parse_thread_id(arg.strip()))
        st, ex = thread.state()
        gdb.write("HPX thread 0x%x\n  state %s, restart state %s, priority %s,"
                  " parent 0x%x\n  description: %s\n  waits on: %s\n" % (
                      thread.addr, st, ex, thread.priority(), thread.parent(),
                      thread.description(),
                      thread.description("lco_description_")))
        gdb.write(str(thread.data) + "\n")


class HpxBt(gdb.Command):
    """hpx bt <id> [n]: the backtrace (n frames, 40 if not given) of the
suspended HPX thread <id>.
hpx bt all [state] [n]: the backtraces of all HPX threads (only those in state,
e.g. suspended or pending) that have a stack to show."""

    def __init__(self):
        super().__init__("hpx bt", gdb.COMMAND_USER, gdb.COMPLETE_NONE)

    @staticmethod
    def backtrace(thread, frames):
        # what 'hpx thread' shows, if anything, is shown again afterwards
        saved = state.saved()
        try:
            state.load(thread)
            state.confirm(thread)
            # frame #0 is the OS thread's own frame, the HPX thread's stack
            # starts at #1
            # no frame filter may hide frame #1, and the count is hex so
            # that 'set input-radix' doesn't change it
            top = state.top_level()
            out = gdb.execute("bt -no-filters 0x%x" % (frames + top),
                              to_string=True)
            lines = out.splitlines()
            start = next((i for i, line in enumerate(lines)
                          if line.startswith("#%d " % top)), None)
            if start is None:
                # gdb's own message, if any, follows frame #0
                gdb.write("no frame of HPX thread 0x%x found\n" % thread.addr)
                rest = [line for line in lines
                        if not re.match(r"#[0-9]+ ", line)]
                if rest:
                    gdb.write("\n".join(rest) + "\n")
            else:
                gdb.write("\n".join(lines[start:]) + "\n")
        finally:
            state.reinstate(saved)

    @staticmethod
    def frame_count(text):
        """A positive number of frames, or None if text is no number."""
        if not re.fullmatch(r"[+-]?[0-9]+", text):
            return None
        count = int(text)
        if count <= 0:
            raise gdb.GdbError("the number of frames must be positive: %s"
                               % text)
        # gdb's count is an int, and the OS thread's frame #0 adds one
        if count > 2**31 - 2:
            raise gdb.GdbError("the number of frames must be at most %d: %s"
                               % (2**31 - 2, text))
        return count

    def invoke(self, arg, from_tty):
        usage = "usage: hpx bt <id> [n] | all [state] [n]"
        argv = gdb.string_to_argv(arg)
        if not argv:
            raise gdb.GdbError(usage)
        frames = 40
        if argv[0] == "all":
            wanted, counted = None, False
            for a in argv[1:]:
                count = self.frame_count(a)
                if count is not None and not counted:
                    frames, counted = count, True
                elif count is None and a in SCHEDULE_STATES and wanted is None:
                    wanted = a
                else:
                    raise gdb.GdbError("%s (state: one of %s): %s" % (
                        usage, ", ".join(SCHEDULE_STATES[1:]), a))
            for pool, addr in hpx_threads():
                # a thread that can't be read (e.g. missing from a core file)
                # doesn't stop the others
                try:
                    thread = HpxThread(addr)
                    st, _ = thread.state()
                    if wanted is not None and st != wanted:
                        continue
                    gdb.write("\n== HPX thread 0x%x (%s, %s), %s / %s\n" % (
                        addr, pool, st, thread.description(),
                        thread.description("lco_description_")))
                    if check_has_stack(thread):
                        self.backtrace(thread, frames)
                except (gdb.error, gdb.GdbError) as e:
                    gdb.write("HPX thread 0x%x: %s\n" % (addr, e))
            return
        if len(argv) > 2:
            raise gdb.GdbError(usage)
        thread = HpxThread(parse_thread_id(argv[0]))
        if len(argv) == 2:
            frames = self.frame_count(argv[1])
            if frames is None:
                raise gdb.GdbError("%s: %s is no number" % (usage, argv[1]))
        if check_has_stack(thread):
            self.backtrace(thread, frames)


class HpxContinue(gdb.Command):
    """hpx continue: hpx thread restore, then continue the program."""

    def __init__(self):
        super().__init__("hpx continue", gdb.COMMAND_USER, gdb.COMPLETE_NONE)

    def invoke(self, arg, from_tty):
        state.restore()
        gdb.execute("continue " + arg)


Hpx()
HpxList()
HpxListThreads()
HpxThreadCmd()
HpxThreadRestore()
HpxThreadInfo()
HpxBt()
HpxContinue()


def _program_continues(event):
    # the HPX thread's saved registers are stale once the program ran
    state.restore()


gdb.events.cont.connect(_program_continues)


def _objfiles_cleared(event):
    # another program or core file: its jump_fcontext may differ
    _fcontext_layouts.clear()


gdb.events.clear_objfiles.connect(_objfiles_cleared)
