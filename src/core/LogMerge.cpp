#include "core/LogMerge.h"

#include <filesystem>
#include <fstream>
#include <optional>
#include <unordered_map>
#include <vector>

#include "core/Text.h"
#include "core/Timestamp.h"

namespace eqb {

namespace {

// One log, a second at a time: the lines stamped with one time (and any unstamped ones after them).
class Seconds {
public:
    explicit Seconds(const std::string& path) : in_(path, std::ios::binary) {}
    bool ok() const { return static_cast<bool>(in_); }
    uint64_t read() const { return read_; }

    struct Second {
        int64_t ts = 0;
        std::vector<std::string> lines;  // each with its own line ending
    };
    std::optional<Second> next() {
        if (!pending_ && !fill()) return std::nullopt;
        Second s;
        s.ts = pendingTs_;
        s.lines.push_back(std::move(pendingLine_));
        pending_ = false;
        while (fill()) {
            if (pendingTs_ != s.ts && pendingTs_ != kNone) break;  // the next second
            s.lines.push_back(std::move(pendingLine_));               // same second, or unstamped
            pending_ = false;
        }
        return s;
    }

private:
    static constexpr int64_t kNone = -1;
    // The next line into pendingLine_/pendingTs_ (kNone: no stamp of its own).
    bool fill() {
        if (pending_) return true;
        std::string line;
        if (!std::getline(in_, line)) return false;
        read_ += line.size() + 1;
        const bool crlf = !line.empty() && line.back() == '\r';
        sv text = line;
        if (crlf) text.remove_suffix(1);
        int64_t ts = kNone;
        if (text.size() > 27 && text[0] == '[') {
            const size_t close = text.find(']');
            if (close != sv::npos) {
                const int64_t t = stamps_.parse(text.substr(1, close - 1));
                if (t > 0) ts = t;
            }
        }
        line += '\n';  // its own ending back (a CR stays); also ends a last line that had none
        if (ts == kNone && !seenStamp_) ts = 0;  // lines before any stamp: a second of their own
        if (ts != kNone) seenStamp_ = true;
        pendingLine_ = std::move(line);
        pendingTs_ = ts;
        pending_ = true;
        return true;
    }

    std::ifstream in_;
    TimestampParser stamps_;
    std::string pendingLine_;
    int64_t pendingTs_ = 0;
    bool pending_ = false, seenStamp_ = false;
    uint64_t read_ = 0;
};

// A line as compared between the logs: without its line ending.
std::string key(const std::string& line) {
    sv s = line;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.remove_suffix(1);
    return std::string(s);
}

}  // namespace

MergeStats mergeLogs(const std::string& a, const std::string& b, const std::string& out,
                     const std::function<void(double)>& progress) {
    namespace fs = std::filesystem;
    MergeStats st;
    std::error_code ec;
    if (fs::equivalent(a, b, ec)) {
        st.error = "both are the same file";
        return st;
    }
    if (fs::exists(out, ec) && (fs::equivalent(out, a, ec) || fs::equivalent(out, b, ec))) {
        st.error = "the merged log can't be written over either log";
        return st;
    }
    Seconds la(a), lb(b);
    if (!la.ok() || !lb.ok()) {
        st.error = "couldn't read " + (la.ok() ? b : a);
        return st;
    }
    std::ofstream o(out, std::ios::binary | std::ios::trunc);
    if (!o) {
        st.error = "couldn't write " + out;
        return st;
    }
    const double total = static_cast<double>(fs::file_size(a, ec) + fs::file_size(b, ec)) + 1;
    auto write = [&](const Seconds::Second& s, uint64_t& count) {
        for (const std::string& l : s.lines) o << l;
        count += s.lines.size();
        if (s.ts > 0) {
            if (st.first == 0 || s.ts < st.first) st.first = s.ts;
            if (s.ts > st.last) st.last = s.ts;
        }
    };
    auto ga = la.next(), gb = lb.next();
    uint64_t seconds = 0;
    while (ga || gb) {
        if (!gb || (ga && ga->ts < gb->ts)) {
            write(*ga, st.fromA);
            ga = la.next();
        } else if (!ga || gb->ts < ga->ts) {
            write(*gb, st.fromB);
            gb = lb.next();
        } else {  // the same second in both: A's lines, then whatever of B's A doesn't have
            write(*ga, st.fromA);
            std::unordered_map<std::string, int> have;
            for (const std::string& l : ga->lines) ++have[key(l)];
            for (std::string& l : gb->lines) {
                int& n = have[key(l)];
                if (n > 0) {
                    --n;
                    ++st.duplicates;
                } else {
                    o << l;
                    ++st.fromB;
                }
            }
            ga = la.next();
            gb = lb.next();
        }
        if (progress && ++seconds % 4096 == 0) progress(static_cast<double>(la.read() + lb.read()) / total);
    }
    o.flush();
    if (!o) st.error = "couldn't finish writing " + out;
    if (progress) progress(1.0);
    return st;
}

}  // namespace eqb
