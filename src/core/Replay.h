#pragma once
// The recent past of a log, to rebuild what's running now (buffs, spell and ability timers) when
// the app starts, and to learn from (how long your buffs last, your abilities' reuse times): the
// lines about spells, abilities, deaths, logins, kills and zones since a time, oldest first, as
// the live feed would have carried them.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/Engine.h"
#include "core/Parser.h"

namespace eqb {

struct ReplayOptions {
    std::string character;  // folds the logging character's name to "You"
    std::shared_ptr<const Parser::SpellMessages> spellMessages;
    int64_t since = 0;   // Unix seconds: lines before this are left out
    uint64_t upTo = 0;   // bytes of the file to read (0: all of it)
};

// Each line, oldest first, handed over as it's read: a week of a busy log is a hundred thousand
// of them, too many to hold at once for nothing. Returns how many.
size_t replayLog(const std::string& path, const ReplayOptions& opt, const std::function<void(const FeedItem&)>& each);
// The same, collected (small logs; tests).
std::vector<FeedItem> replayLog(const std::string& path, const ReplayOptions& opt);

// Where lines from `since` on begin in the file (a line start; 0 if the whole file is newer),
// found reading backwards from the end in large steps, so a week back in a big log is cheap.
uint64_t replayOffset(const std::string& path, int64_t since, uint64_t upTo = 0);

}  // namespace eqb
