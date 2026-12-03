#include "core/Replay.h"

#include <algorithm>
#include <fstream>

#include "core/Text.h"
#include "core/Timestamp.h"

namespace eqb {

namespace {
constexpr uint64_t kStep = 1 << 20;  // read backwards a megabyte at a time

// "[Sun Nov 29 18:05:56 2026] ..." -> its time (0 if the line has no stamp).
int64_t stampOf(sv line, TimestampParser& ts) {
    if (line.size() < 27 || line[0] != '[') return 0;
    const size_t close = line.find(']');
    return close == sv::npos ? 0 : ts.parse(line.substr(1, close - 1));
}

// The lines the buff and timer logic reads; the rest (melee, chat, loot...) it doesn't.
bool wanted(const Event& ev) {
    switch (ev.kind) {
        case Kind::CastBegin:
        case Kind::CastFizzle:
        case Kind::CastInterrupt:
        case Kind::Resist:
        case Kind::BuffFade:
        case Kind::SpellEmote:
        case Kind::Kill:
        case Kind::Zone:
        case Kind::Login:
        case Kind::Death: return true;
        case Kind::System: return ev.extra == "cooldown" || ev.extra == "memorized" || ev.extra == "scribed" || ev.extra == "loading" || ev.extra == "blocked";
        case Kind::Status: return ev.extra == "awakened";  // a mez broken
        case Kind::Damage: return ev.actor == "You" && ev.dtype != DmgType::Melee;  // your spells and abilities
        case Kind::Chat: return ev.skill == kPetLeaves;  // a pet sent away
        default: return false;
    }
}
}  // namespace

uint64_t replayOffset(const std::string& path, int64_t since, uint64_t upTo) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return 0;
    f.seekg(0, std::ios::end);
    uint64_t end = static_cast<uint64_t>(f.tellg());
    if (upTo && upTo < end) end = upTo;
    TimestampParser ts;
    std::string buf;
    for (uint64_t pos = end; pos > 0;) {
        const uint64_t from = pos > kStep ? pos - kStep : 0;
        buf.resize(static_cast<size_t>(std::min<uint64_t>(end - from, kStep + 4096)));
        f.clear();
        f.seekg(static_cast<std::streamoff>(from));
        f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        buf.resize(static_cast<size_t>(f.gcount()));
        // The first whole line in this step: older than `since`? Then the start is in here.
        size_t at = 0;
        if (from > 0) {
            const size_t nl = buf.find('\n');
            if (nl == std::string::npos) {
                pos = from;
                continue;
            }
            at = nl + 1;
        }
        const size_t eol = buf.find('\n', at);
        const int64_t t = stampOf(sv(buf).substr(at, eol == std::string::npos ? sv::npos : eol - at), ts);
        if (from == 0 || (t > 0 && t < since)) return from + at;
        pos = from;
    }
    return 0;
}

std::vector<FeedItem> replayLog(const std::string& path, const ReplayOptions& opt) {
    std::vector<FeedItem> out;
    replayLog(path, opt, [&](const FeedItem& item) { out.push_back(item); });
    return out;
}

size_t replayLog(const std::string& path, const ReplayOptions& opt, const std::function<void(const FeedItem&)>& each) {
    size_t count = 0;
    std::ifstream f(path, std::ios::binary);
    if (!f) return count;
    f.seekg(0, std::ios::end);
    uint64_t end = static_cast<uint64_t>(f.tellg());
    if (opt.upTo && opt.upTo < end) end = opt.upTo;
    const uint64_t start = opt.since > 0 ? replayOffset(path, opt.since, end) : 0;
    Parser parser(opt.character);
    if (opt.spellMessages) parser.setSpellMessages(opt.spellMessages);
    Event ev;
    FeedItem item;  // one, reused: its strings keep their buffers from line to line
    int64_t lastTs = 0;  // the previous line's time, any line (a login says how long since)
    std::string chunk, carry;
    f.clear();
    f.seekg(static_cast<std::streamoff>(start));
    for (uint64_t pos = start; pos < end;) {
        chunk.resize(static_cast<size_t>(std::min<uint64_t>(end - pos, kStep)));  // a megabyte at a time: small, and as fast
        f.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        const size_t got = static_cast<size_t>(f.gcount());
        if (got == 0) break;
        pos += got;
        carry.append(chunk, 0, got);
        size_t at = 0;
        for (size_t nl; (nl = carry.find('\n', at)) != std::string::npos; at = nl + 1) {
            sv line = sv(carry).substr(at, nl - at);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            if (!parser.parse(line, ev)) continue;
            const int64_t prev = lastTs;
            lastTs = ev.ts;
            if (ev.ts < opt.since || !wanted(ev)) continue;
            fillFeedItem(ev, item);  // copies: `ev` points into `carry`
            if (ev.kind == Kind::Login) item.value = prev > 0 && ev.ts > prev ? ev.ts - prev : 0;
            each(item);
            ++count;
        }
        carry.erase(0, at);
    }
    return count;
}

}  // namespace eqb
