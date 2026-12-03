"""A small sampling profiler for the port's executables on Windows (no admin rights, no engine change).

Starts the program, then every few milliseconds (Windows' sleep granularity) suspends each of its threads, reads the
instruction pointer and resumes it; the samples are mapped to functions with the executable's own symbols (nm -C)
and printed per thread, most samples first. Inlined code counts for the function it was inlined into; --raw NAME lists
the sampled addresses inside the functions whose names contain NAME (to read with objdump -d).

    PATH="/c/msys64/ucrt64/bin:$PATH" EYETOY_MOVIES=skip python tools/sample_profile.py --top 30 -- \\
        build/bozo/eyetoy-headless.exe --frames 2400 --pad-script tools/pads/hub_walk.txt --quiet

(The program needs the MSYS2 runtime DLLs on PATH, as scripts/common.sh sets it.)
"""
import argparse
import bisect
import collections
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
psapi = ctypes.WinDLL("psapi", use_last_error=True)

TH32CS_SNAPTHREAD = 0x4
THREAD_ACCESS = 0x0002 | 0x0008 | 0x0040  # suspend/resume, get context, query information
CONTEXT_CONTROL = 0x100001
CONTEXT_SIZE = 1232
RIP_OFFSET = 0xF8
FLAGS_OFFSET = 0x30


class THREADENTRY32(ctypes.Structure):
    _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD), ("th32ThreadID", wt.DWORD),
                ("th32OwnerProcessID", wt.DWORD), ("tpBasePri", wt.LONG), ("tpDeltaPri", wt.LONG),
                ("dwFlags", wt.DWORD)]


k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
k32.OpenThread.restype = wt.HANDLE
k32.OpenProcess.restype = wt.HANDLE


def threads(pid):
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
    entry = THREADENTRY32()
    entry.dwSize = ctypes.sizeof(entry)
    out = []
    ok = k32.Thread32First(snap, ctypes.byref(entry))
    while ok:
        if entry.th32OwnerProcessID == pid:
            out.append(entry.th32ThreadID)
        ok = k32.Thread32Next(snap, ctypes.byref(entry))
    k32.CloseHandle(snap)
    return out


def image_base(pid):
    process = k32.OpenProcess(0x0410, False, pid)  # query information, read memory
    modules = (wt.HMODULE * 1)()
    needed = wt.DWORD()
    deadline = time.monotonic() + 5.0  # the loader may not have listed the exe yet
    while time.monotonic() < deadline:
        if psapi.EnumProcessModulesEx(process, modules, ctypes.sizeof(modules), ctypes.byref(needed), 3) and modules[0]:
            break
        time.sleep(0.01)
    k32.CloseHandle(process)
    return modules[0] or 0


def symbols(nm, exe):
    text = subprocess.run([nm, "-C", "--defined-only", exe], capture_output=True, text=True, errors="replace").stdout
    table = []
    for line in text.splitlines():
        parts = line.split(" ", 2)
        if len(parts) == 3 and parts[1].lower() == "t":
            try:
                table.append((int(parts[0], 16), parts[2]))
            except ValueError:
                pass
    table.sort()
    return [a for a, _ in table], [n for _, n in table]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--top", type=int, default=40)
    ap.add_argument("--nm", default="C:/msys64/ucrt64/bin/nm.exe")
    ap.add_argument("--preferred-base", type=lambda s: int(s, 0), default=0x140000000)
    ap.add_argument("--raw", action="append", help="also list the sampled addresses inside functions whose name contains this")
    ap.add_argument("command", nargs=argparse.REMAINDER)
    args = ap.parse_args()
    command = args.command[1:] if args.command and args.command[0] == "--" else args.command
    command[0] = os.path.abspath(command[0])
    addresses, names = symbols(args.nm, command[0])
    ctypes.WinDLL("winmm").timeBeginPeriod(1)  # 1 ms sleeps (Windows' default is about 15 ms)
    proc = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    base = image_base(proc.pid)
    slide = base - args.preferred_base if base else 0
    print(f"image base {base:#x}, slide {slide:#x}", flush=True)
    buffer = ctypes.create_string_buffer(CONTEXT_SIZE + 16)
    aligned = (ctypes.addressof(buffer) + 15) & ~15
    samples = collections.defaultdict(collections.Counter)
    handles = {}
    raw = collections.Counter()
    count = 0
    while proc.poll() is None:
        for tid in threads(proc.pid):
            h = handles.get(tid)
            if h is None:
                h = handles[tid] = k32.OpenThread(THREAD_ACCESS, False, tid)
            if not h or k32.SuspendThread(wt.HANDLE(h)) == 0xFFFFFFFF:
                continue
            ctypes.c_uint32.from_address(aligned + FLAGS_OFFSET).value = CONTEXT_CONTROL
            if k32.GetThreadContext(wt.HANDLE(h), ctypes.c_void_p(aligned)):
                rip = ctypes.c_uint64.from_address(aligned + RIP_OFFSET).value - slide
                i = bisect.bisect_right(addresses, rip) - 1
                name = names[i] if i >= 0 and rip - addresses[i] < 0x100000 else "(outside the exe)"
                samples[tid][name] += 1
                if args.raw and any(r in name for r in args.raw):
                    raw[rip] += 1
            k32.ResumeThread(wt.HANDLE(h))
        count += 1
        time.sleep(0.001)
    for h in handles.values():
        if h:
            k32.CloseHandle(wt.HANDLE(h))
    print(f"{count} sampling rounds, exit code {proc.returncode}")
    for rip, n in raw.most_common(20):
        print(f"  {rip:#x}: {n}")
    for tid, counter in sorted(samples.items(), key=lambda kv: -sum(kv[1].values())):
        total = sum(counter.values())
        if total < count // 20:
            continue
        busy = total - counter.get("(outside the exe)", 0)
        print(f"\nthread {tid}: {total} samples, {busy} in the exe")
        for name, n in counter.most_common(args.top):
            print(f"  {100.0 * n / total:5.1f}%  {name[:150]}")


if __name__ == "__main__":
    main()
