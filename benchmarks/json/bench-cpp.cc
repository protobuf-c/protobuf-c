// Benchmark of the JSON conversion of Google's C++ protobuf, in the same
// format as bench-c.c, for the same JSONL file:
//
//   bench-cpp [-n ITERATIONS] FILE.jsonl
//
// The C++ library parses a string at a time, so the file is split into lines.
//   read-line    JsonStringToMessage() of each line into a fresh message
//   read-reuse   the same, into one message that is Clear()ed in between
//   write        MessageToJsonString() of every message (compact)
#include <time.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <google/protobuf/util/json_util.h>
#include "bench/bench.pb.h"

namespace gpb = google::protobuf;

static double Now() {
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void Report(const char* test, size_t bytes, size_t msgs, double secs) {
  std::printf("google-protobuf-cpp\t%s\t%zu\t%zu\t%.6f\t%.1f\t%.0f\n", test, bytes, msgs,
              secs, bytes / secs / 1e6, msgs / secs);
  std::fflush(stdout);
}

[[noreturn]] static void Die(const std::string& what) {
  std::fprintf(stderr, "bench-cpp: %s\n", what.c_str());
  std::exit(1);
}

int main(int argc, char** argv) {
  int iters = 5, ai = 1;
  if (argc > 2 && !std::strcmp(argv[1], "-n")) { iters = std::atoi(argv[2]); ai = 3; }
  if (argc != ai + 1 || iters < 1) {
    std::fprintf(stderr, "usage: bench-cpp [-n ITERATIONS] FILE.jsonl\n");
    return 2;
  }
  std::ifstream in(argv[ai], std::ios::binary);
  if (!in) Die(std::string("cannot open ") + argv[ai]);
  std::stringstream ss;
  ss << in.rdbuf();
  const std::string data = ss.str();

  // Line boundaries, which are not part of the timing.
  std::vector<std::pair<size_t, size_t>> lines;
  for (size_t pos = 0; pos < data.size();) {
    size_t nl = data.find('\n', pos);
    if (nl == std::string::npos) nl = data.size();
    if (nl > pos) lines.emplace_back(pos, nl - pos);
    pos = nl + 1;
  }

  for (int reuse = 0; reuse < 2; reuse++) {
    double best = 1e30;
    for (int it = 0; it < iters; it++) {
      bench::Record shared;
      double t0 = Now();
      for (auto& l : lines) {
        absl::string_view sv(data.data() + l.first, l.second);
        if (reuse) {
          shared.Clear();
          if (!gpb::util::JsonStringToMessage(sv, &shared).ok()) Die("parse failed");
        } else {
          bench::Record m;
          if (!gpb::util::JsonStringToMessage(sv, &m).ok()) Die("parse failed");
        }
      }
      double dt = Now() - t0;
      if (dt < best) best = dt;
    }
    Report(reuse ? "read-reuse" : "read-line", data.size(), lines.size(), best);
  }

  std::vector<bench::Record> recs(lines.size());
  for (size_t i = 0; i < lines.size(); i++) {
    absl::string_view sv(data.data() + lines[i].first, lines[i].second);
    if (!gpb::util::JsonStringToMessage(sv, &recs[i]).ok()) Die("parse failed");
  }
  double best = 1e30;
  size_t outbytes = 0;
  for (int it = 0; it < iters; it++) {
    size_t total = 0;
    std::string out;
    double t0 = Now();
    for (auto& r : recs) {
      out.clear();
      if (!gpb::util::MessageToJsonString(r, &out).ok()) Die("write failed");
      total += out.size() + 1;
    }
    double dt = Now() - t0;
    if (dt < best) best = dt;
    outbytes = total;
  }
  Report("write", outbytes, recs.size(), best);
  return 0;
}
