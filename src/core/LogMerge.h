#pragma once
// Two logs of one character - from the laptop and the desktop, say - as one, in time order.
// Lines are interleaved second by second; where both logs have the same stretch (one began as a
// copy of the other), it's there once: within each second, a line is kept as many times as the
// log with more of it has it (so a line really said twice stays twice). Lines keep their own
// bytes (CRLF and all); a line without a time stamp stays with the line before it.
#include <cstdint>
#include <functional>
#include <string>

namespace eqb {

struct MergeStats {
    uint64_t fromA = 0, fromB = 0;  // lines written from each
    uint64_t duplicates = 0;        // lines in both, written once
    int64_t first = 0, last = 0;    // the merged log's span (Unix seconds)
    std::string error;              // empty when it worked
};

// Writes the merge of `a` and `b` to `out` (which may be neither). `progress` gets 0..1.
MergeStats mergeLogs(const std::string& a, const std::string& b, const std::string& out,
                     const std::function<void(double)>& progress = {});

}  // namespace eqb
