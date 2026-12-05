#pragma once
// A fight as a picture to share: the Combat tab's Share > Copy/Save as infographic. One fixed
// dark design whatever the app's theme (it's read in Discord, mostly dark), drawn at twice the
// size it's laid out at so it stays sharp when zoomed.

#include <QColor>
#include <QImage>
#include <QString>

#include <cstdint>
#include <vector>

namespace eqb::ui {

struct FightCard {
    enum class Kind { Damage, Healing, Taken };
    Kind kind = Kind::Damage;
    QString title;      // "a greater kobold", "This session (12 fights)"
    QString zone;       // may be empty
    QString when;       // "Sat 5 Dec 2026 · 02:01"
    QString character;  // the player sharing it
    int64_t seconds = 1;
    int mobs = 0;       // how many mobs were in it

    struct Row {
        QString name;
        int64_t total = 0;
        bool you = false;
    };
    std::vector<Row> rows;  // everyone on your side, biggest first

    struct Ability {
        QString name;
        int64_t total = 0, max = 0;
        int hits = 0, crits = 0;
    };
    std::vector<Ability> abilities;  // yours, biggest first

    // Per second, 5-second averaged; empty for a whole session.
    std::vector<double> you, group, taken;
};

QImage renderFightCard(const FightCard& card);

}  // namespace eqb::ui
