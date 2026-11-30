// The engine end to end: a log file in, the feed the alerts read out.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include "check.h"
#include "core/Engine.h"

namespace fs = std::filesystem;
using namespace eqb;

TEST(engine_feed_carries_spell_targets_and_your_skills) {
    const fs::path dir = fs::temp_directory_path() / "eqb_test_engine";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path log = dir / ("eqlog_" + check::me() + "_test.txt");
    {
        std::ofstream f(log);
        f << "[Sun Nov 29 17:24:58 2026] You begin casting Vampiric Curse VI.\n"
             "[Sun Nov 29 17:25:01 2026] A Knight of Innoruuk pales.\n"
             "[Sun Nov 29 17:25:01 2026] You feel your life force drain away.\n"
             "[Sun Nov 29 17:25:02 2026] A Knight of Innoruuk has taken 1224 damage from your Harm Touch X. (Critical)\n"
             "[Sun Nov 29 17:26:19 2026] You can use the ability Harm Touch again in 14 minute(s) 35 seconds.\n"
             "[Sun Nov 29 17:27:40 2026] You have slain a Knight of Innoruuk!\n";
    }
    Engine::Options opt;
    opt.dbPath = (dir / "test.sqlite").string();
    opt.autoFollow = false;
    opt.spellMessages = Parser::SpellMessages::build({
        {"Your blood runs cold.", "Someone pales.", "", "Vampiric Curse"},
        {"You feel your life force drain away.", "Someone staggers.", "", "Spirit Tap"},
    });
    std::vector<FeedItem> feed;
    {
        Engine engine(opt);
        std::string err;
        CHECK(engine.start(&err));
        engine.openLog(log.string());
        for (int i = 0; i < 200 && feed.size() < 6; ++i) {  // up to two seconds
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            feed.clear();
            engine.feedSince(0, feed, 100);
        }
        engine.stop();
    }
    fs::remove_all(dir);
    CHECK_EQ(feed.size(), size_t(6));
    if (feed.size() != 6) return;
    // Landing on someone else: the spell (one says that line), and who.
    CHECK(feed[1].kind == Kind::SpellEmote);
    CHECK_EQ(feed[1].subject, "Vampiric Curse");
    CHECK_EQ(feed[1].target, "A Knight of Innoruuk");
    CHECK_EQ(feed[1].value, 0);
    // Landing on you: no target, value 1.
    CHECK(feed[2].kind == Kind::SpellEmote);
    CHECK_EQ(feed[2].subject, "Spirit Tap");
    CHECK_EQ(feed[2].target, "");
    CHECK_EQ(feed[2].value, 1);
    // Your damage names the skill (an ability's use, for the ability timers).
    CHECK(feed[3].kind == Kind::Damage);
    CHECK_EQ(feed[3].subject, "Harm Touch X");
    CHECK_EQ(feed[3].value, 1);  // a spell's, not melee
    CHECK_EQ(feed[3].target, "A Knight of Innoruuk");
    // The cooldown message: the ability and its seconds.
    CHECK(feed[4].kind == Kind::System);
    CHECK_EQ(feed[4].subject, "Harm Touch");
    CHECK_EQ(feed[4].value, 14 * 60 + 35);
    // The kill: who died.
    CHECK(feed[5].kind == Kind::Kill);
    CHECK_EQ(feed[5].subject, "a Knight of Innoruuk");
}
