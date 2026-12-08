#!/usr/bin/env python3
"""Write a JSONL file of bench.Record messages in the canonical proto3 JSON
mapping, to standard output. Deterministic for a given seed.

  gen-data.py [--profile mixed|numbers|strings|nested] [--count N] [--seed S]

Profiles (each line is one message):
  mixed    a bit of everything (about 600 bytes a line)
  numbers  mostly repeated doubles and ints (number parsing)
  strings  long strings with escapes and non-ASCII (string scanning, UTF-8)
  nested   many nested Address messages and map entries (allocation, lookups)
"""
import argparse, base64, json, random, sys

WORDS = ("alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu "
         "nu xi omicron pi rho sigma tau upsilon phi chi psi omega").split()
KINDS = ["KIND_UNSPECIFIED", "KIND_A", "KIND_B", "KIND_C"]

def words(r, n):
    return " ".join(r.choice(WORDS) for _ in range(n))

def address(r):
    return {"street": "%d %s street" % (r.randrange(1, 9999), r.choice(WORDS)),
            "city": r.choice(WORDS).title(), "country": r.choice(["US", "DE", "JP", "BR"]),
            "postalCode": r.randrange(10000, 99999),
            "latitude": round(r.uniform(-90, 90), 6),
            "longitude": round(r.uniform(-180, 180), 6)}

def record(r, i, profile):
    m = {"id": str(1000000000000 + i), "name": words(r, 2).title(),
         "email": "user%d@example.com" % i, "active": r.random() < 0.5,
         "score": round(r.uniform(0, 1000), 4), "kind": r.choice(KINDS),
         "createdMicros": str(r.randrange(1 << 50, 1 << 53))}
    if profile == "mixed":
        m["blob"] = base64.b64encode(r.randbytes(24)).decode()
        m["address"] = address(r)
        m["tags"] = [r.choice(WORDS) for _ in range(r.randrange(0, 6))]
        m["samples"] = [round(r.gauss(0, 100), 5) for _ in range(r.randrange(0, 12))]
        m["ints"] = [r.randrange(-1000000, 1000000) for _ in range(r.randrange(0, 12))]
        m["previousAddresses"] = [address(r) for _ in range(r.randrange(0, 2))]
        m["counts"] = {r.choice(WORDS) + str(k): r.randrange(0, 1000) for k in range(r.randrange(0, 5))}
        m["notes"] = words(r, 12)
    elif profile == "numbers":
        m["samples"] = [round(r.gauss(0, 1e3), r.randrange(0, 12)) for _ in range(150)]
        m["ints"] = [r.randrange(-(1 << 31), 1 << 31) for _ in range(150)]
    elif profile == "strings":
        s = words(r, 120) + ' "quoted" back\\slash\ttab éè 日本語 \U0001f600'
        m["notes"] = s
        m["tags"] = [words(r, 8) + " ü\n" for _ in range(20)]
        m["blob"] = base64.b64encode(r.randbytes(2000)).decode()
    elif profile == "nested":
        m["address"] = address(r)
        m["previousAddresses"] = [address(r) for _ in range(12)]
        m["counts"] = {r.choice(WORDS) + str(k): r.randrange(0, 1000) for k in range(40)}
    return m

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--profile", default="mixed", choices=["mixed", "numbers", "strings", "nested"])
    p.add_argument("--count", type=int, default=20000)
    p.add_argument("--seed", type=int, default=1)
    a = p.parse_args()
    r = random.Random(a.seed)
    out = sys.stdout
    for i in range(a.count):
        out.write(json.dumps(record(r, i, a.profile), separators=(",", ":"), ensure_ascii=False))
        out.write("\n")

main()
