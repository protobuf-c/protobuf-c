#!/usr/bin/env python3
"""Reference numbers of Python's json module, in the same output format as
bench-c. It is *untyped* (no schema, no protobuf message is built), so it shows
what a dynamic-language parser does, not an equal task.

  bench-python.py [-n ITERATIONS] FILE.jsonl
"""
import json, sys, time

def main():
    args = sys.argv[1:]
    iters = 5
    if args[:1] == ["-n"]:
        iters = int(args[1]); args = args[2:]
    if len(args) != 1:
        sys.exit("usage: bench-python.py [-n ITERATIONS] FILE.jsonl")
    data = open(args[0], "rb").read()
    lines = [l for l in data.split(b"\n") if l]
    def best_of(fn):
        b = 1e30
        for _ in range(iters):
            t = time.perf_counter(); r = fn(); b = min(b, time.perf_counter() - t)
        return b, r
    def rep(test, nbytes, secs):
        print("python-json (untyped)\t%s\t%d\t%d\t%.6f\t%.1f\t%.0f"
              % (test, nbytes, len(lines), secs, nbytes / secs / 1e6, len(lines) / secs))
    secs, _ = best_of(lambda: [json.loads(l) for l in lines])
    rep("read-line", len(data), secs)
    objs = [json.loads(l) for l in lines]
    secs, out = best_of(lambda: [json.dumps(o, separators=(",", ":")) for o in objs])
    rep("write", sum(len(s) + 1 for s in out), secs)
main()
