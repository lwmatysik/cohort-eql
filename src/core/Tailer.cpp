#include "core/Tailer.h"
#include "core/Paths.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace eqb {

namespace fs = std::filesystem;

void Tailer::open(std::string path, uint64_t offset, std::string signature) {
    signature_ = std::move(signature);
    path_ = std::move(path);
    offset_ = offset;
    carry_.clear();
}

namespace {
std::string fingerprint(const char* head, size_t n) {
    // FNV-1a over whatever we got; length included so a short file can't collide with a longer one.
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= static_cast<unsigned char>(head[i]);
        h *= 1099511628211ull;
    }
    char out[40];
    std::snprintf(out, sizeof(out), "%016llx:%d", static_cast<unsigned long long>(h), static_cast<int>(n));
    return out;
}

// A short log's signature covers only the bytes it had before the append.
bool prefixChanged(const std::string& previous, const char* head, size_t n) {
    const size_t colon = previous.find(':');
    if (colon == std::string::npos) return false;
    size_t length = 0;
    const char* end = previous.data() + previous.size();
    const auto parsed = std::from_chars(previous.data() + colon + 1, end, length);
    return parsed.ec == std::errc{} && parsed.ptr == end &&
           (length > n || fingerprint(head, length) != previous);
}

std::string headOf(const std::string& path) {
    std::ifstream in(toPath(path), std::ios::binary);
    std::string head(256, '\0');
    in.read(head.data(), static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<size_t>(std::max<std::streamsize>(0, in.gcount())));
    return head;
}
}  // namespace

std::string Tailer::signatureOf(const std::string& path) {
    return signatureOf(std::string_view(headOf(path)));
}

std::string Tailer::signatureOf(std::string_view text) {
    return text.empty() ? std::string() : fingerprint(text.data(), std::min<size_t>(text.size(), 256));
}

bool Tailer::startsAs(const std::string& path, const std::string& signature) {
    const std::string head = headOf(path);
    return !head.empty() && signature.find(':') != std::string::npos && !prefixChanged(signature, head.data(), head.size());
}

Tailer::PollResult Tailer::poll(uint64_t budget, const LineFn& onLine, uint64_t minimumSize) {
    PollResult r;
    std::error_code ec;
    auto p = toPath(path_);
    uint64_t size = fs::file_size(p, ec);
    if (ec) {
        r.missing = true;
        return r;
    }
    r.fileSize = size;
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        r.missing = true;
        return r;
    }

    // Check and read through the same handle. A replacement can be as large as the old log.
    char head[256];
    const size_t nHead = static_cast<size_t>(std::min<uint64_t>(size, sizeof(head)));
    if (!in.read(head, static_cast<std::streamsize>(nHead))) {
        r.missing = true;  // changed between stat and read: try again without moving the checkpoint
        return r;
    }
    const auto sig = fingerprint(head, nHead);
    if (size < std::max(offset_, minimumSize) || (sig != signature_ && prefixChanged(signature_, head, nHead))) {
        offset_ = 0;
        carry_.clear();
        r.truncated = true;
    }
    signature_ = sig;
    if (r.truncated || size == offset_) return r;
    in.seekg(static_cast<std::streamoff>(offset_));

    constexpr size_t kChunk = 1 << 20;
    uint64_t want = std::min<uint64_t>(size - offset_, budget);
    buf_.resize(kChunk);
    while (want > 0) {
        size_t n = static_cast<size_t>(std::min<uint64_t>(want, kChunk));
        in.read(buf_.data(), static_cast<std::streamsize>(n));
        size_t got = static_cast<size_t>(in.gcount());
        if (got == 0) break;
        const uint64_t base = offset_;  // file offset of buf_[0]
        offset_ += got;
        r.bytesRead += got;
        want -= got;

        const char* data = buf_.data();
        size_t start = 0;
        while (start < got) {
            const void* nl = std::memchr(data + start, '\n', got - start);
            if (!nl) {
                carry_.append(data + start, got - start);
                break;
            }
            size_t end = static_cast<size_t>(static_cast<const char*>(nl) - data);
            std::string_view line;
            if (!carry_.empty()) {
                carry_.append(data + start, end - start);
                line = carry_;
            } else {
                line = std::string_view(data + start, end - start);
            }
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            if (!line.empty()) {
                onLine(line, base + end + 1);
                ++r.lines;
            }
            carry_.clear();
            start = end + 1;
        }
        if (got < n) break;
    }
    return r;
}

}  // namespace eqb
