#!/usr/bin/env python3
"""Run the benchmarks on generated data and print a table.

  run.py --build-dir DIR [--count N] [--iterations K] [--profiles a,b] [--keep]

DIR is a CMake build directory configured with -DBUILD_BENCHMARKS=ON. The
programs that were not built (bench-cpp needs Google's C++ protobuf) are
skipped.
"""
import argparse, collections, os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--build-dir", required=True)
    p.add_argument("--count", type=int, default=20000, help="messages per profile")
    p.add_argument("--iterations", type=int, default=5)
    p.add_argument("--profiles", default="mixed,numbers,strings,nested")
    p.add_argument("--keep", action="store_true", help="keep the generated files")
    a = p.parse_args()

    progs = []
    for exe in ("bench-c", "bench-cpp", "bench-yyjson"):
        path = os.path.join(a.build_dir, exe)
        if os.path.exists(path):
            progs.append([path, "-n", str(a.iterations)])
        else:
            print("(skipping %s: not built)" % exe, file=sys.stderr)
    progs.append([sys.executable, os.path.join(HERE, "bench-python.py"), "-n", str(a.iterations)])

    tmp = tempfile.mkdtemp(prefix="jsonl-bench-")
    for profile in a.profiles.split(","):
        path = os.path.join(tmp, profile + ".jsonl")
        with open(path, "w") as f:
            subprocess.check_call([sys.executable, os.path.join(HERE, "gen-data.py"), "--profile", profile,
                                   "--count", str(a.count)], stdout=f)
        size = os.path.getsize(path)
        rows = []
        for prog in progs:
            r = subprocess.run(prog + [path], capture_output=True, text=True)
            if r.returncode:
                print("%s failed:\n%s" % (prog[0], r.stderr), file=sys.stderr)
                continue
            rows += [l.split("\t") for l in r.stdout.splitlines()]
        print("\n== %s: %d messages, %.1f MB ==" % (profile, a.count, size / 1e6))
        print("%-26s %-12s %9s %12s" % ("implementation", "test", "MB/s", "msgs/s"))
        order = collections.OrderedDict()
        for impl, test, nbytes, msgs, secs, mbs, mps in rows:
            order.setdefault(test.split("-")[0], []).append((impl, test, float(mbs), float(mps)))
        for group in ("read", "write", "text"):
            for impl, test, mbs, mps in order.get(group, []):
                print("%-26s %-12s %9.1f %12.0f" % (impl, test, mbs, mps))
    if a.keep:
        print("\ndata files are in", tmp)
    else:
        for f in os.listdir(tmp): os.remove(os.path.join(tmp, f))
        os.rmdir(tmp)

main()
