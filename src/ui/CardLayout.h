#pragma once
// How the fight infographic is laid out: which blocks it has, in what order and how wide, on a
// twelve-column page. Blocks flow left to right and wrap, so they can't overlap however long a
// fight's lists are. Saved in the settings as JSON; what's read back is checked and cleaned.
// Qt Core and QColor only.
#include <QByteArray>
#include <QColor>
#include <QList>
#include <QRect>
#include <QString>

#include <vector>

namespace eqb::ui::card {

enum class Type {
    Title,      // the fight's name, where and when, who's sharing, how long
    Number,     // one big number (see metrics)
    Players,    // everyone on your side, as bars
    Abilities,  // your abilities (or heals, or what hit you), as bars
    Graph,      // DPS over time
    Picture,    // a screenshot of the fight
    Text,       // your own words
    Credit,     // Cohort's line at the bottom
};
inline constexpr int kTypes = 8;
inline constexpr int kColumns = 12;
inline constexpr int kMaxBlocks = 24;
inline constexpr int kMaxText = 300;
inline constexpr int kAllRows = 0;

struct Block {
    Type type = Type::Number;
    int span = 3;    // columns, one of spans(type)
    QString mode;    // Number: which one; Picture: its shape; Text: its size. Empty: the first
    int rows = 8;    // Players, Abilities: at most this many; kAllRows: everyone, everything
    QString text;    // Text
    bool operator==(const Block&) const = default;
};

struct Layout {
    QList<Block> blocks;
    QColor accent;         // you, and the edge along the top
    QString backdrop;      // "night", "black" or "picture" (the screenshot, darkened)
    bool hideNames = false;  // other players as "Player 2"
    bool operator==(const Layout&) const = default;
};

QString typeName(Type t);
QString typeHelp(Type t);
QList<QPair<QString, QString>> modes(Type t);  // {id, name}; empty if it has none
QList<int> spans(Type t);                      // the widths it can have, narrowest first
QString spanName(int span);                    // "Half"
QList<QPair<QString, QString>> backdrops();

Block defaultBlock(Type t);
Layout standard();        // the infographic as it comes
Layout clean(Layout l);   // clamped: what the drawing can rely on
QByteArray save(const Layout& l);
Layout load(const QByteArray& json);  // anything unreadable: the standard one

// The blocks' places: rows from the top, each block's first column.
struct Cell {
    int row = 0, col = 0;
};
std::vector<Cell> flow(const std::vector<int>& spans);

// Where a block let go at `at` would land, given where the blocks are drawn: in front of block
// `index` (the count: at the end), and the line to show there.
struct Drop {
    int index = 0;
    QRect marker;
};
Drop dropAt(const std::vector<QRect>& blocks, const QList<Block>& layout, const QPoint& at);

int nearestSpan(Type t, double columns);  // the width it can have closest to that many columns

}  // namespace eqb::ui::card
