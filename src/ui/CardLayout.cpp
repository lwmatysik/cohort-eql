#include "ui/CardLayout.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <climits>
#include <cmath>
#include <utility>

namespace eqb::ui::card {

namespace {
QString tr(const char* s) { return QCoreApplication::translate("card", s); }

constexpr const char* kIds[kTypes] = {"title", "number", "players", "abilities", "graph", "picture", "text", "credit"};

// Control and direction-changing characters out; line breaks stay.
QString plain(const QString& s, int most) {
    QString out;
    for (const QChar c : s) {
        if (out.size() >= most) break;
        if (c == '\n' || (c.category() != QChar::Other_Control && c.category() != QChar::Other_Format)) out += c;
    }
    if (!out.isEmpty() && out.back().isHighSurrogate()) out.chop(1);
    return out;
}

QString known(const QList<QPair<QString, QString>>& choices, const QString& id) {
    for (const auto& c : choices)
        if (c.first == id) return id;
    return choices.isEmpty() ? QString() : choices.front().first;
}
}  // namespace

QString typeName(Type t) {
    switch (t) {
        case Type::Title: return tr("Title");
        case Type::Number: return tr("Number");
        case Type::Players: return tr("Players");
        case Type::Abilities: return tr("Abilities");
        case Type::Graph: return tr("Graph");
        case Type::Picture: return tr("Screenshot");
        case Type::Text: return tr("Text");
        case Type::Credit: return tr("Cohort line");
    }
    return {};
}

QString typeHelp(Type t) {
    switch (t) {
        case Type::Title: return tr("Who you fought, where, when and for how long.");
        case Type::Number: return tr("One big number from the fight.");
        case Type::Players: return tr("Everyone on your side, biggest first.");
        case Type::Abilities: return tr("Your abilities, biggest first (or your heals, or what hit you).");
        case Type::Graph: return tr("Damage per second over the fight. A whole session has none.");
        case Type::Picture: return tr("A picture of the battle: paste one, drop it in, or choose it. It belongs to this fight: the next one starts without.");
        case Type::Text: return tr("Your own words, like your guild's name. They stay for every fight.");
        case Type::Credit: return tr("Says the picture was made with Cohort, and where to get it.");
    }
    return {};
}

QList<QPair<QString, QString>> modes(Type t) {
    switch (t) {
        case Type::Number:
            return {{"rate", tr("Your DPS")},          {"share", tr("Your share")},   {"everyone", tr("Everyone's DPS")},
                    {"biggest", tr("Biggest hit")},    {"total", tr("Your total")},   {"crit", tr("Crit rate")},
                    {"place", tr("Your place")},       {"length", tr("Fight length")}, {"mobs", tr("Mobs fought")}};
        case Type::Picture:
            return {{"wide", tr("Wide (16:9)")}, {"strip", tr("Banner (3:1)")}, {"photo", tr("Photo (4:3)")}, {"square", tr("Square")}};
        case Type::Text: return {{"normal", tr("Normal")}, {"large", tr("Large")}};
        default: return {};
    }
}

QList<QPair<QString, QString>> backdrops() {
    return {{"night", tr("Night blue")}, {"black", tr("Black")}, {"picture", tr("The screenshot, darkened")}};
}

QList<int> spans(Type t) {
    switch (t) {
        case Type::Title:
        case Type::Graph:
        case Type::Credit: return {6, 8, 9, 12};
        case Type::Players:
        case Type::Abilities: return {4, 6, 8, 12};
        default: return {3, 4, 6, 8, 9, 12};
    }
}

QString spanName(int span) {
    switch (span) {
        case 3: return tr("A quarter");
        case 4: return tr("A third");
        case 6: return tr("Half");
        case 8: return tr("Two thirds");
        case 9: return tr("Three quarters");
        default: return tr("Full width");
    }
}

int nearestSpan(Type t, double columns) {
    int best = kColumns;
    for (int s : spans(t))
        if (std::abs(s - columns) < std::abs(best - columns)) best = s;
    return best;
}

Block defaultBlock(Type t) {
    Block b;
    b.type = t;
    b.span = t == Type::Number ? 3 : t == Type::Players || t == Type::Abilities ? 6 : kColumns;
    if (const auto m = modes(t); !m.isEmpty()) b.mode = m.front().first;
    if (t == Type::Text) b.text = tr("Your text here");
    return b;
}

Layout standard() {
    Layout l;
    l.accent = QColor("#f2a600");
    l.backdrop = "night";
    l.blocks << defaultBlock(Type::Title);
    for (const char* m : {"rate", "share", "everyone", "biggest"}) {
        Block b = defaultBlock(Type::Number);
        b.mode = m;
        l.blocks << b;
    }
    for (Type t : {Type::Players, Type::Abilities, Type::Graph, Type::Credit}) l.blocks << defaultBlock(t);
    return l;
}

Layout clean(Layout l) {
    QList<Block> out;
    bool picture = false;
    for (Block b : std::as_const(l.blocks)) {
        if (out.size() >= kMaxBlocks) break;
        if (b.type == Type::Picture && std::exchange(picture, true)) continue;  // a fight has one screenshot
        b.span = nearestSpan(b.type, std::clamp(b.span, 1, kColumns));
        b.mode = known(modes(b.type), b.mode);
        if (b.rows != kAllRows) b.rows = std::clamp(b.rows, 1, 20);
        b.text = b.type == Type::Text ? plain(b.text, kMaxText) : QString();
        out << b;
    }
    l.blocks = out;
    if (!l.accent.isValid()) l.accent = standard().accent;
    l.accent.setAlpha(255);
    // Always on a dark page: a colour too dark to read there is lightened.
    for (int i = 0; i < 20 && qGray(l.accent.rgb()) < 90; ++i) {
        const QColor c = l.accent;
        l.accent = QColor(c.red() + (255 - c.red()) / 8, c.green() + (255 - c.green()) / 8, c.blue() + (255 - c.blue()) / 8);
    }
    l.backdrop = known(backdrops(), l.backdrop);
    return l;
}

QByteArray save(const Layout& l) {
    QJsonArray blocks;
    for (const Block& b : l.blocks) {
        QJsonObject o{{"type", kIds[static_cast<int>(b.type)]}, {"span", b.span}};
        if (!b.mode.isEmpty()) o["mode"] = b.mode;
        if (b.type == Type::Players || b.type == Type::Abilities) o["rows"] = b.rows;
        if (b.type == Type::Text) o["text"] = b.text;
        blocks << o;
    }
    const QJsonObject o{{"blocks", blocks}, {"accent", l.accent.name()}, {"backdrop", l.backdrop}, {"hideNames", l.hideNames}};
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

Layout load(const QByteArray& json) {
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    Layout l;
    for (const auto& v : o["blocks"].toArray()) {
        const QJsonObject b = v.toObject();
        const auto* id = std::find(std::begin(kIds), std::end(kIds), b["type"].toString());
        if (id == std::end(kIds)) continue;
        Block block = defaultBlock(static_cast<Type>(id - std::begin(kIds)));
        block.span = b["span"].toInt(block.span);
        block.mode = b["mode"].toString();
        block.rows = b["rows"].toInt(block.rows);
        block.text = b["text"].toString();
        l.blocks << block;
    }
    l.accent = QColor::fromString(o["accent"].toString());
    l.backdrop = o["backdrop"].toString();
    l.hideNames = o["hideNames"].toBool();
    l = clean(l);
    // Without blocks it starts over, but keeps the rest: names you hid stay hidden.
    if (l.blocks.isEmpty()) l.blocks = standard().blocks;
    return l;
}

std::vector<Cell> flow(const std::vector<int>& spans) {
    std::vector<Cell> out;
    int row = 0, col = 0;
    for (int s : spans) {
        if (col > 0 && col + s > kColumns) {
            ++row;
            col = 0;
        }
        out.push_back({row, col});
        col += s;
    }
    return out;
}

Drop dropAt(const std::vector<QRect>& blocks, const QList<Block>& layout, const QPoint& at) {
    const int n = static_cast<int>(std::min<qsizetype>(static_cast<qsizetype>(blocks.size()), layout.size()));
    if (n == 0) return {0, {}};
    std::vector<int> widths;
    for (int i = 0; i < n; ++i) widths.push_back(layout[i].span);
    const auto cells = flow(widths);
    // The row nearest the pointer.
    int row = 0, away = INT_MAX;
    std::vector<QRect> rows(static_cast<size_t>(cells.back().row) + 1);
    for (int i = 0; i < n; ++i) rows[static_cast<size_t>(cells[static_cast<size_t>(i)].row)] |= blocks[static_cast<size_t>(i)];
    for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
        const QRect& b = rows[static_cast<size_t>(r)];
        const int d = at.y() < b.top() ? b.top() - at.y() : at.y() > b.bottom() ? at.y() - b.bottom() : 0;
        if (d < away) {
            away = d;
            row = r;
        }
    }
    const QRect& box = rows[static_cast<size_t>(row)];
    int first = 0;
    while (cells[static_cast<size_t>(first)].row != row) ++first;
    int last = first;
    while (last + 1 < n && cells[static_cast<size_t>(last) + 1].row == row) ++last;
    if (first == last && layout[first].span == kColumns) {  // a full-width block: above it or below it
        const bool above = at.y() < box.center().y();
        return {above ? first : first + 1, QRect(box.left(), above ? box.top() - 16 : box.bottom() + 12, box.width(), 5)};
    }
    for (int i = first; i <= last; ++i) {
        const QRect& b = blocks[static_cast<size_t>(i)];
        if (at.x() < b.center().x()) return {i, QRect(b.left() - 11, box.top(), 5, box.height())};
    }
    return {last + 1, QRect(blocks[static_cast<size_t>(last)].right() + 6, box.top(), 5, box.height())};
}

}  // namespace eqb::ui::card
