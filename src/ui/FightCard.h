#pragma once
// A fight as a picture to share: the Combat tab's Share > Copy/Save as infographic. Dark whatever
// the app's theme (it's read in Discord, mostly dark), laid out by a card::Layout (the builder
// changes it), and drawn at twice the size it's laid out at so it stays sharp when zoomed.

#include <QColor>
#include <QImage>
#include <QRect>
#include <QString>

#include <cstdint>
#include <vector>

#include "ui/CardLayout.h"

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
        bool you = false;  // you, or your pet with a row of its own
        QString who = {};  // whose row it is (a pet's owner); empty: the name's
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

// The fight's screenshot, and which part of it shows.
struct CardPicture {
    QImage image;
    double zoom = 1;        // 1: as much of it as fits the shape; up to 6
    double x = 0.5, y = 0.5;  // which part, 0 to 1 from the left and the top
    // What the builder last showed of it, in its block and behind the page (empty: not there). The
    // finished picture leaves out empty blocks, so its shapes can differ: it never shows more than this.
    bool seen = false;
    QRectF block = {}, page = {};
};
QRectF cropFor(const CardPicture& pic, const QSizeF& target);  // the part of the image that fills it
QRectF cropWithin(const QRectF& seen, const QSizeF& target);   // the same, from a part of it

// Which fight a screenshot was chosen for. Fights of two characters can start in the same second.
struct FightKey {
    int64_t log = 0, start = 0;
    uint64_t at = 0;  // where it begins in the log
    bool session = false;
    bool operator==(const FightKey&) const = default;
};
// The one screenshot that's remembered, given back for its own fight only.
class ChosenPicture {
public:
    void keep(const FightKey& key, const CardPicture& pic) { key_ = key, pic_ = pic; }
    CardPicture of(const FightKey& key) const { return key == key_ ? pic_ : CardPicture{}; }
    void clear() { *this = {}; }

private:
    FightKey key_;
    CardPicture pic_;
};

// The builder's view: every block is drawn, with a note in those that have nothing to show (they're
// left out of the finished picture), and `blocks` says where each one is.
struct CardPreview {
    double scale = 1;
    std::vector<QRect> blocks;
    QRectF pictureBlock, picturePage;  // the parts of the screenshot it shows (see CardPicture)
};
inline constexpr int kCardWidth = 1200;

QImage renderFightCard(const FightCard& card, const card::Layout& layout = card::standard(), const CardPicture& pic = {},
                       CardPreview* preview = nullptr);

}  // namespace eqb::ui
