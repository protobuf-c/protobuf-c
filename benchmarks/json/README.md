# Benchmarks

Compares the JSON parser and printer of this library with other implementations
on the same data: JSONL files (one `bench.Record` message per line, see
`bench.proto`). JSONL exercises a streaming parser and a string-at-a-time parser
alike: the parser here is fed the whole file, 64 KiB or 4 KiB pieces, or one line
at a time; the others are given one line at a time.

| program | what it measures |
| --- | --- |
| `bench-c` | this library: `read-whole`, `read-64k`, `read-4k`, `read-line`, `read-secure` (wipes its memory), `write` |
| `bench-cpp` | Google's C++ protobuf, `JsonStringToMessage` (`read-line`, `read-reuse` = into one message that is `Clear()`ed) and `MessageToJsonString` (`write`) |
| `bench-yyjson` | [yyjson](https://github.com/ibireme/yyjson) with a converter between `ProtobufCMessage` and yyjson values (`protobuf-c-yyjson.[ch]`: `protobuf_c_to_yyjson()`, `protobuf_c_from_yyjson()`, `protobuf_c_message_free_yyjson()`): `read-parse-only` (yyjson alone), `read-line`, `write` (mutable document), `write-imut` (immutable document). Built with `-DYYJSON_DIR=<dir with yyjson.c and yyjson.h>`. Before timing, its messages are checked against this library's parser. Not done by the converter: well-known types, binary-data fields. |
| `bench-simdjson` | [simdjson](https://github.com/simdjson/simdjson) (DOM API, C++) with the reading half of the same converter (`bench-simdjson.cc`): `read-parse-only` (simdjson alone) and `read-line`. Built when `simdjson.h` and the library are found (`-DSIMDJSON_DIR=<prefix>`, or Homebrew). Before timing, its messages are checked against this library's parser. |
| `bench-python.py` | Python's `json` module, as a point of reference. **Untyped**: it builds no protobuf message, so it does less work than the others. |

Data (`gen-data.py`, deterministic) comes in four profiles: `mixed` (a bit of
everything), `numbers` (long arrays of doubles and ints), `strings` (escapes and
non-ASCII text, base64 `bytes`) and `nested` (many nested messages and map entries).

## Running

```sh
# not part of protobuf-c's build: against an installed protobuf-c
cmake -S benchmarks/json -B build-bench -DCMAKE_BUILD_TYPE=Release
cmake --build build-bench
python3 benchmarks/json/run.py --build-dir build-bench [--count 20000] [--iterations 5] [--profiles mixed,numbers]
```

`bench-cpp` is built when `pkg-config protobuf` finds Google's C++ protobuf (its
`protoc` must be the one first in `PATH`, as it generates the C++ code). Each program also runs
by itself: `build-bench/bench-c -n 5 data.jsonl`, with output lines
`implementation, test, bytes, messages, seconds, MB/s, msgs/s` separated by tabs. Times are the best of
`-n` runs. Write throughput counts the bytes written, read throughput the bytes read.

To add another implementation, make a program that prints such lines for the same file
(the `.jsonl` can be made with `gen-data.py`) and add it to the list in `run.py`.

## Reading the numbers

* Use a Release build and a quiet machine; the figures vary by 5-10% between runs.
* The C library's parser is a byte-at-a-time state machine, so its speed does not
  depend on how the input is split (the `read-*` rows agree); the cost of `read-secure` is
  the wiping.
* The tests read from memory: file or socket speed is not measured.
* Messages are built as full protobuf messages in all three programs except Python's.
