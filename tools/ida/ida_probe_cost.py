"""Before exporting a whole IDA database: measure what an export would cost.
Opens <db.i64> (no auto-analysis), counts functions by size, decompiles a stratified random sample with timings,
and prints an estimate for decompiling everything. Read-only (the database is not saved).

usage: python ida_probe_cost.py <db.i64> [sample=300]
"""
import random
import sys
import time

t0 = time.time()
import idapro  # must come first (idalib)

dbp = sys.argv[1]
nsample = int(sys.argv[2]) if len(sys.argv) > 2 else 300
idapro.open_database(dbp, run_auto_analysis=False)
t_open = time.time() - t0
print(f"open {t_open:.1f}s", flush=True)

import ida_funcs  # noqa: E402
import ida_hexrays  # noqa: E402
import ida_loader  # noqa: E402
import idautils  # noqa: E402
import idc  # noqa: E402

t1 = time.time()
funcs = []
for ea in idautils.Functions():
    f = ida_funcs.get_func(ea)
    if f:
        funcs.append((ea, f.end_ea - f.start_ea, f.flags))
print(f"functions {len(funcs)} (listed in {time.time() - t1:.1f}s)", flush=True)
bins = [0x20, 0x80, 0x200, 0x800, 0x2000, 0x8000, 1 << 40]
cnt = [0] * len(bins)
tot = [0] * len(bins)
thunk = lib = named = 0
for ea, sz, fl in funcs:
    if fl & ida_funcs.FUNC_THUNK:
        thunk += 1
    if fl & ida_funcs.FUNC_LIB:
        lib += 1
    if not idc.get_func_name(ea).startswith("sub_"):
        named += 1
    for i, b in enumerate(bins):
        if sz < b:
            cnt[i] += 1
            tot[i] += sz
            break
print(f"thunks {thunk} lib {lib} named {named}")
lo = 0
for i, b in enumerate(bins):
    print(f"  size [{lo:#x}, {b if b < 1 << 39 else 'inf'}): {cnt[i]} funcs, {tot[i] / 1e6:.1f} MB code")
    lo = b

ida_hexrays.init_hexrays_plugin()
random.seed(1)
# stratified sample: equal share per size bin, then scale by the bin's count
per = max(1, nsample // len(bins))
est = 0.0
worst = []
lo = 0
for i, b in enumerate(bins):
    pool = [(ea, sz) for ea, sz, fl in funcs if lo <= sz < b and not (fl & ida_funcs.FUNC_THUNK)]
    lo = b
    if not pool:
        continue
    pick = random.sample(pool, min(per, len(pool)))
    ts = []
    fails = 0
    chars = 0
    for ea, sz in pick:
        s = time.time()
        try:
            cf = ida_hexrays.decompile(ea)
            chars += len(str(cf)) if cf else 0
        except Exception:  # noqa: BLE001
            fails += 1
        dt = time.time() - s
        ts.append(dt)
        worst.append((dt, ea, sz))
    mean = sum(ts) / len(ts)
    est += mean * len(pool)
    print(f"  bin {i}: sample {len(ts)} mean {mean * 1000:.0f} ms max {max(ts) * 1000:.0f} ms fails {fails} "
          f"text {chars / max(1, len(ts)) / 1024:.1f} KB/func -> bin total {mean * len(pool) / 60:.1f} min", flush=True)
worst.sort(reverse=True)
print("slowest:", ", ".join(f"{ea:#x} ({sz:#x}) {dt:.2f}s" for dt, ea, sz in worst[:8]))
print(f"ESTIMATE decompile all: {est / 3600:.2f} h", flush=True)
idapro.close_database(save=False)
