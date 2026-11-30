// Replaying a log's recent past: the lines the buff and timer logic needs, from a given time.
#include <filesystem>
#include <fstream>

#include "check.h"
#include "core/Replay.h"
#include "core/Timestamp.h"

namespace fs = std::filesystem;
using namespace eqb;

namespace {
fs::path writeLog(const std::string& name, const std::string& text) {
    const fs::path p = fs::temp_directory_path() / name;
    std::ofstream(p, std::ios::binary) << text;
    return p;
}
int64_t at(const char* stamp) {
    TimestampParser ts;
    return ts.parse(stamp);
}
}  // namespace

TEST(replay_keeps_what_buffs_and_timers_need) {
    // CRLF, as the game writes it: a session, a logout, a login, a death.
    const std::string me = check::me();
    const fs::path log = writeLog("eqb_test_replay.txt",
        "[Sun Nov 29 16:48:20 2026] Welcome to EverQuest Legends!\r\n"
        "[Sun Nov 29 16:50:00 2026] You activate Quick Buff.\r\n"
        "[Sun Nov 29 16:50:03 2026] You feel stronger.\r\n"
        "[Sun Nov 29 16:50:04 2026] You slash a gnoll for 40 points of damage.\r\n"          // melee: not needed
        "[Sun Nov 29 16:50:05 2026] Soandso tells General:1, 'hi'\r\n"                       // chat: not needed
        "[Sun Nov 29 16:51:00 2026] A Knight of Innoruuk has taken 28 damage from your Vampiric Curse VI.\r\n"
        "[Sun Nov 29 16:51:00 2026] You can use the ability Harm Touch again in 14 minute(s) 35 seconds.\r\n"
        "[Sun Nov 29 16:52:00 2026] You have finished memorizing Deftness.\r\n"
        "[Sun Nov 29 16:52:30 2026] Jeker says, 'As you wish, oh great one.'\r\n"
        "[Sun Nov 29 20:59:50 2026] LOADING, PLEASE WAIT...\r\n"
        "[Sun Nov 29 21:00:00 2026] Welcome to EverQuest Legends!\r\n"
        "[Sun Nov 29 21:05:56 2026] You died.\r\n"
        "[Sun Nov 29 21:06:00 2026] Your strength fades.\r\n");
    ReplayOptions opt;
    opt.character = me;
    opt.spellMessages = Parser::SpellMessages::build({
        {"You feel stronger.", "Someone looks stronger.", "Your strength fades.", "Furious Strength"},
        {"You feel stronger.", "Someone looks stronger.", "Your strength fades.", "Strengthen"},
    });
    const auto items = replayLog(log.string(), opt);
    CHECK_EQ(items.size(), size_t(10));  // the Quick Buff activation, melee and chat left out
    if (items.size() == 10) {
        CHECK(items[0].kind == Kind::Login);
        CHECK(items[1].kind == Kind::SpellEmote);  // a shared line: no spell, on you
        CHECK_EQ(items[1].value, 1);
        CHECK_EQ(items[1].text, "You feel stronger.");  // no CR
        CHECK(items[2].kind == Kind::Damage);
        CHECK_EQ(items[2].subject, "Vampiric Curse VI");
        CHECK(items[3].kind == Kind::System);
        CHECK_EQ(items[3].subject, "Harm Touch");
        CHECK_EQ(items[3].value, 14 * 60 + 35);
        CHECK_EQ(items[4].subject, "Deftness");
        CHECK(items[5].kind == Kind::Chat);  // your pet sent away: its spells go
        CHECK_EQ(items[5].subject, "Jeker");
        CHECK_EQ(items[5].value, 2);
        CHECK(items[6].kind == Kind::System);  // the loading screen: buff timers stop
        CHECK_EQ(items[6].value, -1);
        CHECK(items[7].kind == Kind::Login);
        CHECK_EQ(items[7].ts, at("Sun Nov 29 21:00:00 2026"));
        CHECK_EQ(items[7].value, at("Sun Nov 29 21:00:00 2026") - at("Sun Nov 29 20:59:50 2026"));  // since the line before
        CHECK(items[8].kind == Kind::Death);
        CHECK(items[9].kind == Kind::BuffFade);
    }
    // From a time on: the same, minus what came before.
    opt.since = at("Sun Nov 29 21:00:00 2026");
    const auto later = replayLog(log.string(), opt);
    CHECK_EQ(later.size(), size_t(3));
    if (!later.empty()) CHECK(later.front().kind == Kind::Login);
    fs::remove(log);
}

TEST(replay_offset_in_a_big_log) {
    // Several megabytes, so the search steps back more than once.
    std::string text;
    const std::string filler = "] You slash a gnoll for 40 points of damage.\n";
    TimestampParser ts;
    int64_t first = 0, mark = 0;
    std::string markLine;
    for (int i = 0; i < 120000; ++i) {
        char stamp[64];
        const int sec = i / 2;  // two lines a second, from 05:00 on, in order
        const int h = 5 + sec / 3600, m = sec / 60 % 60, s = sec % 60;
        std::snprintf(stamp, sizeof stamp, "[Sun Nov 29 %02d:%02d:%02d 2026", h, m, s);
        if (i == 0) first = ts.parse(stamp + 1);
        if (i == 100000) {
            mark = ts.parse(stamp + 1);
            markLine = std::string(stamp) + filler;
        }
        text += stamp;
        text += filler;
    }
    const fs::path log = writeLog("eqb_test_replay_big.txt", text);
    CHECK(fs::file_size(log) > 4 * (1 << 20));
    const uint64_t off = replayOffset(log.string(), mark);
    // Lands on a line start at or before the first line from `mark` on, within one step.
    CHECK(off <= text.find(markLine));
    CHECK(text.find(markLine) - off < (2u << 20));
    CHECK(off == 0 || text[off - 1] == '\n');
    CHECK_EQ(replayOffset(log.string(), first - 10), uint64_t(0));  // all of it is newer
    fs::remove(log);
}
