#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace eqb {

// Follows a growing log file by byte offset. Only complete lines (ending in '\n') are emitted;
// a trailing partial line is held until the game finishes writing it. CRLF is handled.
//
// The file is re-opened on every poll, which is cheap at a few polls per second and makes the
// tailer immune to the game (or the user) deleting, truncating or replacing the log.
class Tailer {
public:
    struct PollResult {
        uint64_t bytesRead = 0;
        uint64_t lines = 0;
        uint64_t fileSize = 0;
        bool truncated = false;  // file changed: the next poll starts at 0
        bool missing = false;
    };

    void open(std::string path, uint64_t offset, std::string signature = {});
    uint64_t position() const { return offset_; }
    const std::string& signature() const { return signature_; }
    const std::string& path() const { return path_; }
    // What a file starts with, as signature() puts it; empty if it can't be read.
    static std::string signatureOf(const std::string& path);
    static std::string signatureOf(std::string_view text);  // the same, of a file that starts so
    // Whether the file still starts with what that signature was taken from (it may have grown since).
    static bool startsAs(const std::string& path, const std::string& signature);

    // Byte offset just past the last complete line handed out. Safe to persist and resume from.
    uint64_t checkpoint() const { return offset_ - carry_.size(); }

    // Read up to `budget` bytes of new data and call `onLine` for each complete line, with the
    // byte offset just past that line's newline (where the next line starts). During recovery
    // minimumSize is the committed offset, even though we're reading earlier in the file.
    using LineFn = std::function<void(std::string_view line, uint64_t endOffset)>;
    PollResult poll(uint64_t budget, const LineFn& onLine, uint64_t minimumSize = 0);

private:
    std::string path_, signature_;
    uint64_t offset_ = 0;  // bytes consumed from the file (including the carried partial line)
    std::string carry_;
    std::string buf_;
};

}  // namespace eqb
