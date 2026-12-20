"""Export an analysed IDA database to plain text once, to read with Grep/Read instead of asking IDA each time.

usage:
  python ida_export.py index <db.i64> <out_dir>
      functions.tsv  ea  size  flags  name  demangled
      calls.tsv      caller_ea  callee_ea ...        (direct code calls)
      vtables.txt    every *vftable* symbol and its slots (until a slot is not code)
      strings.tsv    str_ea  function_eas_that_use_it  text
  python ida_export.py decompile <db.i64> <out_dir> <shard> <nshards>
      dec_<shard>_<nnn>.c   functions i with i % nshards == shard, in address order, CHUNK per file;
                            each starts with a line "//@ <ea> <size> <demangled name>"
      progress_<shard>.log  one line per chunk (count, seconds, slowest)
A shard needs its own copy of the database (idalib keeps the database open exclusively).
Why chunks and cache clearing: one file per function (120 k files) and the decompiler's growing cache are the likely
causes of an earlier export that took very long (tools/ida/README.md).
"""
import os
import sys
import time

import idapro  # must come first (idalib)

mode, dbp, out = sys.argv[1], sys.argv[2], sys.argv[3]
os.makedirs(out, exist_ok=True)
idapro.open_database(dbp, run_auto_analysis=False)

import ida_bytes  # noqa: E402
import ida_funcs  # noqa: E402
import ida_hexrays  # noqa: E402
import ida_name  # noqa: E402
import idautils  # noqa: E402
import idc  # noqa: E402

CHUNK = 2000


def demangle(n):
    return idc.demangle_name(n, idc.get_inf_attr(idc.INF_SHORT_DN)) or n


def clean(s):
    return s.replace("\t", " ").replace("\n", " ").replace("\r", " ")


funcs = []
for ea in idautils.Functions():
    f = ida_funcs.get_func(ea)
    if f:
        funcs.append(f)

if mode == "index":
    t0 = time.time()
    with open(os.path.join(out, "functions.tsv"), "w", encoding="utf-8") as fh:
        for f in funcs:
            n = ida_name.get_name(f.start_ea) or f"sub_{f.start_ea:X}"
            fh.write(f"{f.start_ea:X}\t{f.end_ea - f.start_ea}\t{f.flags:X}\t{clean(n)}\t{clean(demangle(n))}\n")
    with open(os.path.join(out, "calls.tsv"), "w", encoding="utf-8") as fh:
        for f in funcs:
            cs = []
            for item in idautils.FuncItems(f.start_ea):
                for x in idautils.CodeRefsFrom(item, 0):
                    g = ida_funcs.get_func(x)
                    if g and g.start_ea == x and x != f.start_ea and x not in cs:
                        cs.append(x)
            if cs:
                fh.write(f"{f.start_ea:X}\t" + " ".join(f"{c:X}" for c in cs) + "\n")
    with open(os.path.join(out, "vtables.txt"), "w", encoding="utf-8") as fh:
        for ea, n in idautils.Names():
            d = demangle(n)
            if "vftable" not in d:
                continue
            fh.write(f"VT {ea:X} {clean(d)}\n")
            for i in range(4096):
                p = ida_bytes.get_qword(ea + 8 * i)
                if i and ida_name.get_name(ea + 8 * i):  # the next symbol starts here
                    break
                if not ida_bytes.is_code(ida_bytes.get_flags(p)):
                    break
                fh.write(f"  [{i}] +{8 * i} {p:X} {clean(demangle(ida_name.get_name(p) or f'sub_{p:X}'))}\n")
    with open(os.path.join(out, "strings.tsv"), "w", encoding="utf-8") as fh:
        for s in idautils.Strings():
            users = sorted({ida_funcs.get_func(x).start_ea for x in idautils.DataRefsTo(s.ea) if ida_funcs.get_func(x)})
            fh.write(f"{s.ea:X}\t{' '.join(f'{u:X}' for u in users)}\t{clean(str(s))[:400]}\n")
    print(f"index done in {time.time() - t0:.0f}s, {len(funcs)} functions", flush=True)

elif mode == "decompile":
    shard, nshards = int(sys.argv[4]), int(sys.argv[5])
    ida_hexrays.init_hexrays_plugin()
    mine = [f for i, f in enumerate(funcs) if i % nshards == shard]
    plog = open(os.path.join(out, f"progress_{shard}.log"), "w", encoding="utf-8")
    t_all = time.time()
    for c0 in range(0, len(mine), CHUNK):
        part = mine[c0:c0 + CHUNK]
        t0 = time.time()
        slow = (0.0, 0)
        with open(os.path.join(out, f"dec_{shard}_{c0 // CHUNK:03d}.c"), "w", encoding="utf-8") as fh:
            for f in part:
                ea = f.start_ea
                n = ida_name.get_name(ea) or f"sub_{ea:X}"
                s = time.time()
                if f.flags & ida_funcs.FUNC_THUNK:
                    text = f"// thunk -> {clean(demangle(ida_name.get_name(idc.get_operand_value(ea, 0)) or ''))}\n"
                else:
                    try:
                        cf = ida_hexrays.decompile(ea)
                        text = (str(cf) if cf else "// (no decompilation)") + "\n"
                    except Exception as e:  # noqa: BLE001
                        text = f"// decompile failed: {clean(str(e))}\n"
                dt = time.time() - s
                if dt > slow[0]:
                    slow = (dt, ea)
                fh.write(f"//@ {ea:X} {f.end_ea - f.start_ea} {clean(demangle(n))}\n{text}\n")
        ida_hexrays.clear_cached_cfuncs()
        plog.write(f"chunk {c0 // CHUNK:03d}: {len(part)} funcs {time.time() - t0:.1f}s slowest {slow[1]:X} {slow[0]:.1f}s "
                   f"total {time.time() - t_all:.0f}s done {c0 + len(part)}/{len(mine)}\n")
        plog.flush()
    plog.write("finished\n")
    plog.close()
idapro.close_database(save=False)
