#include "ui/FightCard.h"

#include <QApplication>
#include <QFontMetrics>
#include <QKeySequence>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <map>

#include "ui/Util.h"

namespace eqb::ui {

namespace {

// The site's night blue, and the chart colours of the app's dark theme.
const QColor kBgTop("#15173a");
const QColor kBgBottom("#0b0c1f");
const QColor kPanel(255, 255, 255, 14);
const QColor kLine(255, 255, 255, 26);
const QColor kText("#f1f2f8");
const QColor kDim("#9a9cb8");
const QColor kGroup("#ee7fac");
const QColor kTaken("#4f9df0");
const QColor kOthers[] = {QColor("#e76624"), QColor("#ee7fac"), QColor("#0aac23"), QColor("#9887ef"), QColor("#eb6263"),
                          QColor("#00a888")};

constexpr int kWidth = kCardWidth;
constexpr int kPad = 48;
constexpr int kGap = 28;     // between rows
constexpr int kColGap = 16;  // between blocks side by side
constexpr int kRowH = 46;

QFont font(int px, int weight = QFont::Normal, double spacing = 0) {
    QFont f = QApplication::font();
    f.setPixelSize(px);
    f.setWeight(static_cast<QFont::Weight>(weight));
    if (spacing != 0) f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    return f;
}

// The part of the screenshot that fills r. Shrunk by averaging: the painter's own scaling skips
// pixels past half size, which leaves a game's small text and icons jagged.
void drawPicture(QPainter& p, const QRect& r, const CardPicture& pic, const QRectF& crop) {
    const QRect part = crop.toAlignedRect() & pic.image.rect();
    const QSize device = (QSizeF(r.size()) * p.device()->devicePixelRatioF()).toSize();
    if (part.width() <= device.width()) {
        p.drawImage(QRectF(r), pic.image, crop);
        return;
    }
    p.drawImage(QRectF(r), pic.image.copy(part).scaled(device, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
}

// Small caps headings: "DAMAGE BY PLAYER".
void heading(QPainter& p, int x, int y, const QString& text) {
    p.setFont(font(13, QFont::DemiBold, 1.6));
    p.setPen(kDim);
    p.drawText(x, y, text.toUpper());
}

void elided(QPainter& p, const QRect& r, int flags, const QString& text) {
    p.drawText(r, flags, QFontMetrics(p.font()).elidedText(text, Qt::ElideRight, r.width()));
}

constexpr int kTitleH = 122, kNumberH = 136, kGraphH = 270, kCreditH = 92;

// One fight being drawn: its sums, and a function for each kind of block. Each draws at x, y in a
// width of w and keeps to the height() it said.
struct Drawing {
    QPainter& p;
    const FightCard& c;
    const CardPicture& pic;
    const QColor accent;
    const bool hideNames;
    const bool preview;
    QString unit;
    double secs = 1;
    int64_t total = 0, yours = 0;
    int place = 0;     // yours among the players
    int players_ = 0;  // how many there were

    Drawing(QPainter& painter, const FightCard& card, const card::Layout& l, const CardPicture& picture, bool forPreview)
        : p(painter), c(card), pic(picture), accent(l.accent), hideNames(l.hideNames), preview(forPreview) {
        unit = c.kind == FightCard::Kind::Healing ? QObject::tr("hps") : c.kind == FightCard::Kind::Taken ? QObject::tr("dtps") : QObject::tr("dps");
        secs = static_cast<double>(std::max<int64_t>(1, c.seconds));
        // Players, not rows: a pet with a row of its own counts with its owner.
        std::map<QString, int64_t> others;
        bool here = false;
        for (const auto& r : c.rows) {
            total += r.total;
            if (r.you) {
                here = true;
                yours += r.total;
            } else {
                others[r.who.isEmpty() ? r.name : r.who] += r.total;
            }
        }
        players_ = static_cast<int>(others.size()) + (here ? 1 : 0);
        if (here) place = 1 + static_cast<int>(std::count_if(others.begin(), others.end(), [&](const auto& o) { return o.second > yours; }));
    }

    // Whether the block has anything to show for this fight.
    bool has(const card::Block& b) const {
        switch (b.type) {
            case card::Type::Abilities: return !c.abilities.empty();
            case card::Type::Graph: return !c.you.empty();
            case card::Type::Picture: return !pic.image.isNull() && (preview || !pic.seen || !pic.block.isEmpty());
            case card::Type::Text: return !b.text.trimmed().isEmpty();
            default: return true;
        }
    }

    // How many of a list's rows are drawn. (200: a picture has to end somewhere.)
    static size_t shown(size_t have, int most) { return std::min<size_t>(have, most == card::kAllRows ? 200 : static_cast<size_t>(most)); }
    static int listH(size_t have, int most) {
        return 40 + static_cast<int>(std::max<size_t>(1, shown(have, most))) * kRowH + 16;
    }
    static QFont textFont(const card::Block& b) { return b.mode == "large" ? font(34, QFont::Bold) : font(19); }

    int height(const card::Block& b, int w) const {
        switch (b.type) {
            case card::Type::Title: return kTitleH;
            case card::Type::Number: return kNumberH;
            case card::Type::Players: return listH(c.rows.size(), b.rows);
            case card::Type::Abilities: return listH(c.abilities.size(), b.rows);
            case card::Type::Graph: return kGraphH;
            case card::Type::Picture:
                if (!preview && pic.seen && !pic.block.isEmpty())  // the shape it was seen in
                    return static_cast<int>(std::lround(w * pic.block.height() / pic.block.width()));
                return b.mode == "strip" ? w / 3 : b.mode == "photo" ? w * 3 / 4 : b.mode == "square" ? w : w * 9 / 16;
            case card::Type::Text:
                return std::max(30, QFontMetrics(textFont(b)).boundingRect(QRect(0, 0, w, 4000), kTextWrap, b.text).height() + 4);
            case card::Type::Credit: return kCreditH;
        }
        return 0;
    }
    static constexpr int kTextWrap = Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap;

    void panel(const QRect& r) {
        QPainterPath path;
        path.addRoundedRect(r, 14, 14);
        p.fillPath(path, kPanel);
    }

    void draw(const card::Block& b, const QRect& r) {
        if (!has(b)) {  // the builder's view only
            panel(r);
            p.setPen(QPen(kLine, 2, Qt::DashLine));
            p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 14, 14);
            p.setFont(font(18));
            p.setPen(kDim);
            const QString why = b.type == card::Type::Picture ? QObject::tr("Paste a screenshot (%1), or drop one here").arg(QKeySequence(QKeySequence::Paste).toString(QKeySequence::NativeText))
                                : b.type == card::Type::Text  ? QObject::tr("Your text")
                                                              : QObject::tr("Nothing to show for this one");
            p.drawText(r.adjusted(12, 4, -12, -4), Qt::AlignCenter | Qt::TextWordWrap, card::typeName(b.type) + "\n" + why);
            return;
        }
        switch (b.type) {
            case card::Type::Title: return title(r.x(), r.y(), r.width());
            case card::Type::Number: return number(b, r);
            // The lists sit in a little from the block beside them.
            case card::Type::Players: return players(b, inset(r));
            case card::Type::Abilities: return abilities(b, inset(r));
            case card::Type::Graph: return graph(QRect(r.topLeft(), QSize(r.width(), kGraphH)));
            case card::Type::Picture: return picture(r);
            case card::Type::Text:
                p.setFont(textFont(b));
                p.setPen(b.mode == "large" ? kText : kDim);
                p.drawText(r, kTextWrap, b.text);
                return;
            case card::Type::Credit: return credit(r.x(), r.y(), r.width());
        }
    }

    static QRect inset(const QRect& r) {
        return r.adjusted(r.left() > kPad ? 12 : 0, 0, r.left() + r.width() < kWidth - kPad ? -12 : 0, 0);
    }

    void title(int x, int y, int w) {
        QString kicker = c.kind == FightCard::Kind::Healing ? QObject::tr("Healing report")
                         : c.kind == FightCard::Kind::Taken ? QObject::tr("Damage taken report")
                                                            : QObject::tr("Fight report");
        QStringList bits{kicker.toUpper()};
        if (!c.when.isEmpty()) bits << c.when;
        if (!c.zone.isEmpty()) bits << c.zone;
        p.setFont(font(14, QFont::DemiBold, 1.4));
        p.setPen(accent);
        elided(p, QRect(x, y, w - 220, 22), Qt::AlignLeft | Qt::AlignVCenter, bits.join("   ·   "));

        p.setFont(font(46, QFont::Bold));
        p.setPen(kText);
        elided(p, QRect(x, y + 30, w - 220, 64), Qt::AlignLeft | Qt::AlignVCenter, c.title);
        p.setFont(font(19));
        p.setPen(kDim);
        QString sub = c.character.isEmpty() ? QString() : QObject::tr("Shared by %1").arg(c.character);
        if (c.mobs > 1) sub += (sub.isEmpty() ? "" : "   ·   ") + QObject::tr("%1 mobs").arg(c.mobs);
        p.drawText(QRect(x, y + 98, w - 220, 28), Qt::AlignLeft | Qt::AlignVCenter, sub);

        // The fight's length, big, at the right.
        p.setFont(font(13, QFont::DemiBold, 1.6));
        p.drawText(QRect(x + w - 220, y + 4, 220, 18), Qt::AlignRight | Qt::AlignVCenter, QObject::tr("DURATION"));
        p.setFont(font(46, QFont::Bold));
        p.setPen(kText);
        p.drawText(QRect(x + w - 220, y + 30, 220, 64), Qt::AlignRight | Qt::AlignVCenter, duration(c.seconds));
    }

    void number(const card::Block& b, const QRect& r) {
        int crits = 0, hits = 0;
        const FightCard::Ability* biggest = nullptr;
        for (const auto& a : c.abilities) {
            crits += a.crits;
            hits += a.hits;
            if (!biggest || a.max > biggest->max) biggest = &a;
        }
        const bool taken = c.kind == FightCard::Kind::Taken;
        const QString whose = taken ? QObject::tr("Taken") : QObject::tr("Your");
        const QString yourTotal = compact(static_cast<double>(yours)), allTotal = compact(static_cast<double>(total));
        const bool first = b.mode == "rate";
        QString label, value, sub;
        QColor colour = kText;
        if (first) {
            label = QObject::tr("%1 %2").arg(whose, unit.toUpper());
            value = compact(static_cast<double>(yours) / secs);
            sub = place ? QObject::tr("#%1 of %2  ·  %3 total").arg(place).arg(players_).arg(yourTotal) : QObject::tr("%1 total").arg(yourTotal);
            colour = accent;
        } else if (b.mode == "share") {
            label = QObject::tr("Your share");
            value = total > 0 ? QString::number(100.0 * static_cast<double>(yours) / static_cast<double>(total), 'f', 0) + "%" : "-";
            sub = players_ == 1 && place ? QObject::tr("of %1, all yours").arg(allTotal)
                                     : QObject::tr("of %1, by %2 players").arg(allTotal, QString::number(players_));
        } else if (b.mode == "everyone") {
            label = QObject::tr("Everyone");
            value = compact(static_cast<double>(total) / secs);
            sub = unit + QObject::tr(" together");
            colour = kGroup;
        } else if (b.mode == "biggest" && biggest && biggest->max > 0) {
            label = taken ? QObject::tr("Hardest hit") : QObject::tr("Biggest hit");
            value = grouped(biggest->max);
            sub = biggest->name;
        } else if (b.mode == "total") {
            label = taken ? QObject::tr("Damage taken") : c.kind == FightCard::Kind::Healing ? QObject::tr("Your healing") : QObject::tr("Your damage");
            value = yourTotal;
            sub = QObject::tr("of %1").arg(allTotal);
        } else if (b.mode == "place") {
            label = QObject::tr("Your place");
            value = place ? QObject::tr("#%1").arg(place) : "-";
            sub = players_ == 1 && place ? QObject::tr("on your own") : QObject::tr("of %1 players").arg(players_);
        } else if (b.mode == "length") {
            label = QObject::tr("Fight length");
            value = duration(c.seconds);
            sub = c.zone;
        } else if (b.mode == "mobs") {
            label = QObject::tr("Mobs fought");
            value = c.mobs > 0 ? QString::number(c.mobs) : "-";
            sub = c.zone;
        } else {  // the crit rate, and what stands in for a biggest hit there isn't
            label = QObject::tr("Crit rate");
            value = hits ? QString::number(100.0 * crits / hits, 'f', 0) + "%" : "-";
            sub = QObject::tr("%1 of %2 hits").arg(crits).arg(hits);
        }
        panel(r);
        if (first) p.fillRect(QRect(r.left(), r.top() + 18, 4, r.height() - 36), accent);
        p.setFont(font(12, QFont::DemiBold, 1.5));
        p.setPen(kDim);
        p.drawText(r.adjusted(22, 16, -16, 0), Qt::AlignLeft | Qt::AlignTop, label.toUpper());
        p.setFont(font(40, QFont::Bold));
        p.setPen(colour);
        p.drawText(r.adjusted(20, 36, -16, 0), Qt::AlignLeft | Qt::AlignTop, value);
        p.setFont(font(14));
        p.setPen(kDim);
        elided(p, r.adjusted(22, 0, -16, -14), Qt::AlignLeft | Qt::AlignBottom, sub);
    }

    struct BarRow {
        QString name;
        int64_t value;
        QString right;
        QColor colour;
        bool bold;
    };
    template <class RowAt>
    void bars(const QRect& r, const QString& title, RowAt rowAt, size_t n, size_t of, int64_t top) {
        const int x = r.x(), y = r.y(), colW = r.width();
        heading(p, x, y + 14, title);
        for (size_t i = 0; i < n; ++i) {
            const auto [name, value, right, colour, bold] = rowAt(i);
            const int ry = y + 32 + static_cast<int>(i) * kRowH;
            const QRect track(x, ry + 26, colW, 8);
            QPainterPath t;
            t.addRoundedRect(track, 4, 4);
            p.fillPath(t, kLine);
            const double frac = top > 0 ? static_cast<double>(value) / static_cast<double>(top) : 0;
            if (frac > 0) {
                QPainterPath b;
                b.addRoundedRect(QRectF(track.left(), track.top(), std::max(8.0, frac * track.width()), track.height()), 4, 4);
                p.fillPath(b, colour);
            }
            const int rightW = QFontMetrics(font(15)).horizontalAdvance(right) + 12;
            p.setFont(font(17, bold ? QFont::Bold : QFont::Normal));
            p.setPen(bold ? accent : kText);
            elided(p, QRect(x, ry, colW - rightW, 24), Qt::AlignLeft | Qt::AlignVCenter, name);
            p.setFont(font(15));
            p.setPen(kDim);
            p.drawText(QRect(x + colW - rightW, ry, rightW, 24), Qt::AlignRight | Qt::AlignVCenter, right);
        }
        if (of > n) {
            p.setFont(font(14));
            p.setPen(kDim);
            p.drawText(x, y + 32 + static_cast<int>(n) * kRowH + 14, QObject::tr("+ %1 more").arg(of - n));
        }
    }

    void players(const card::Block& b, const QRect& r) {
        const QString side = c.kind == FightCard::Kind::Healing ? QObject::tr("Healing by player")
                             : c.kind == FightCard::Kind::Taken ? QObject::tr("Damage taken by player")
                                                                : QObject::tr("Damage by player");
        int other = 0;
        std::vector<QColor> colours;
        for (const auto& row : c.rows) colours.push_back(row.you ? accent : kOthers[other++ % 6]);
        bars(r, side, [&](size_t i) {
            const auto& row = c.rows[i];
            QString right = QObject::tr("%1  ·  %2 %3").arg(compact(static_cast<double>(row.total)), compact(static_cast<double>(row.total) / secs), unit);
            if (total > 0) right += QObject::tr("  ·  %1%").arg(100.0 * static_cast<double>(row.total) / static_cast<double>(total), 0, 'f', 0);
            const QString name = hideNames && !row.you ? QObject::tr("Player %1").arg(i + 1) : QStringLiteral("%1. %2").arg(i + 1).arg(row.name);
            return BarRow{name, row.total, right, colours[i], row.you};
        }, shown(c.rows.size(), b.rows), c.rows.size(), c.rows.empty() ? 0 : c.rows.front().total);
    }

    void abilities(const card::Block& b, const QRect& r) {
        const QString mine = c.kind == FightCard::Kind::Healing ? QObject::tr("Your heals")
                             : c.kind == FightCard::Kind::Taken ? QObject::tr("What hit you")
                                                                : QObject::tr("Your abilities");
        int64_t mineTotal = 0;
        for (const auto& a : c.abilities) mineTotal += a.total;
        bars(r, mine, [&](size_t i) {
            const auto& a = c.abilities[i];
            QString right = compact(static_cast<double>(a.total));
            if (mineTotal > 0) right += QObject::tr("  ·  %1%").arg(100.0 * static_cast<double>(a.total) / static_cast<double>(mineTotal), 0, 'f', 0);
            if (a.crits > 0 && c.kind != FightCard::Kind::Taken) right += QObject::tr("  ·  %1% crit").arg(100.0 * a.crits / a.hits, 0, 'f', 0);
            QColor col = accent;
            col.setAlpha(static_cast<int>(255 - std::min<size_t>(i, 6) * 25));
            return BarRow{a.name, a.total, right, col, false};
        }, shown(c.abilities.size(), b.rows), c.abilities.size(), c.abilities.front().total);
    }

    void picture(const QRect& r) {
        QPainterPath path;
        path.addRoundedRect(r, 14, 14);
        p.save();
        p.setClipPath(path);
        drawPicture(p, r, pic, preview || !pic.seen ? cropFor(pic, r.size()) : cropWithin(pic.block, r.size()));
        p.restore();
    }

    void graph(const QRect& box) {
        QPainterPath bgp;
        bgp.addRoundedRect(box, 14, 14);
        p.fillPath(bgp, kPanel);
        heading(p, box.left() + 22, box.top() + 30, box.width() < 800 ? QObject::tr("DPS over time") : QObject::tr("DPS over time  ·  5-second average"));
        // Legend, right-aligned.
        {
            struct L {
                QString name;
                QColor colour;
            };
            std::vector<L> legend{{QObject::tr("You + pets"), accent}};
            if (std::any_of(c.group.begin(), c.group.end(), [](double v) { return v > 0; })) legend.push_back({QObject::tr("Group"), kGroup});
            if (std::any_of(c.taken.begin(), c.taken.end(), [](double v) { return v > 0; })) legend.push_back({QObject::tr("Incoming"), kTaken});
            p.setFont(font(14));
            int lx = box.right() - 22;
            for (auto it = legend.rbegin(); it != legend.rend(); ++it) {
                const int w = QFontMetrics(p.font()).horizontalAdvance(it->name);
                lx -= w;
                p.setPen(kDim);
                p.drawText(lx, box.top() + 30, it->name);
                lx -= 22;
                p.fillRect(QRect(lx, box.top() + 23, 14, 4), it->colour);
                lx -= 20;
            }
        }
        const QRect plot(box.left() + 70, box.top() + 56, box.width() - 70 - 28, box.height() - 56 - 44);
        double top = 1;
        for (const auto* s : {&c.you, &c.group, &c.taken})
            for (double v : *s) top = std::max(top, v);
        // A round number above the peak.
        const double mag = std::pow(10.0, std::floor(std::log10(top)));
        double step = mag;
        for (double m : {1.0, 2.0, 2.5, 5.0, 10.0})
            if (top / (m * mag) <= 4) {
                step = m * mag;
                break;
            }
        const double ceilv = std::ceil(top / step) * step;
        p.setFont(font(13));
        for (double v = 0; v <= ceilv + 1e-9; v += step) {
            const int gy = plot.bottom() - static_cast<int>(v / ceilv * plot.height());
            p.setPen(QPen(kLine, 1));
            p.drawLine(plot.left(), gy, plot.right(), gy);
            p.setPen(kDim);
            p.drawText(QRect(box.left() + 8, gy - 10, 52, 20), Qt::AlignRight | Qt::AlignVCenter, compact(v));
        }
        const size_t n = c.you.size();
        auto at = [&](size_t i, double v) {
            const double x = plot.left() + (n > 1 ? static_cast<double>(i) / static_cast<double>(n - 1) : 0) * plot.width();
            return QPointF(x, plot.bottom() - std::clamp(v / ceilv, 0.0, 1.0) * plot.height());
        };
        auto line = [&](const std::vector<double>& s) {
            QPainterPath path;
            for (size_t i = 0; i < s.size(); ++i) i ? path.lineTo(at(i, s[i])) : path.moveTo(at(i, s[i]));
            return path;
        };
        // You: a filled area under a strong line; the rest as lines.
        {
            QPainterPath area = line(c.you);
            area.lineTo(at(n - 1, 0));
            area.lineTo(at(0, 0));
            area.closeSubpath();
            QLinearGradient fill(0, plot.top(), 0, plot.bottom());
            fill.setColorAt(0, QColor(accent.red(), accent.green(), accent.blue(), 110));
            fill.setColorAt(1, QColor(accent.red(), accent.green(), accent.blue(), 10));
            p.fillPath(area, fill);
        }
        p.setBrush(Qt::NoBrush);
        if (!c.taken.empty()) {
            p.setPen(QPen(kTaken, 2.0));
            p.drawPath(line(c.taken));
        }
        if (!c.group.empty() && std::any_of(c.group.begin(), c.group.end(), [](double v) { return v > 0; })) {
            p.setPen(QPen(kGroup, 2.2));
            p.drawPath(line(c.group));
        }
        p.setPen(QPen(accent, 3.0));
        p.drawPath(line(c.you));
        // Time along the bottom.
        p.setFont(font(13));
        p.setPen(kDim);
        for (int k = 0; k <= 4; ++k) {
            const int64_t s = static_cast<int64_t>(std::llround(static_cast<double>(c.seconds - 1) * k / 4.0));
            const int x = plot.left() + plot.width() * k / 4;
            const int align = k == 0 ? Qt::AlignLeft : k == 4 ? Qt::AlignRight : Qt::AlignHCenter;
            const QRect r = k == 0 ? QRect(x, plot.bottom() + 10, 80, 20) : k == 4 ? QRect(x - 80, plot.bottom() + 10, 80, 20)
                                                                              : QRect(x - 40, plot.bottom() + 10, 80, 20);
            p.drawText(r, align | Qt::AlignVCenter, duration(s));
        }
    }

    void credit(int x, int y, int w) {
        p.setPen(QPen(kLine, 1));
        p.drawLine(x, y, x + w, y);
        const int fy = y + 22;
        static const QImage icon(":/icons/cohort-eql.png");
        if (!icon.isNull()) p.drawImage(QRect(x, fy, 30, 30), icon);
        p.setFont(font(19, QFont::Bold));
        p.setPen(kText);
        const int nameW = QFontMetrics(p.font()).horizontalAdvance("Cohort");
        p.drawText(QRect(x + 42, fy, nameW + 4, 30), Qt::AlignLeft | Qt::AlignVCenter, "Cohort");
        p.setFont(font(15));
        p.setPen(kDim);
        if (w >= 800)
            p.drawText(QRect(x + 42 + nameW + 10, fy, 500, 30), Qt::AlignLeft | Qt::AlignVCenter,
                       QObject::tr("the free EverQuest Legends log parser"));
        const int linkW = std::min(420, w - 42 - nameW - 20);
        p.drawText(QRect(x + w - linkW, fy, linkW, 30), Qt::AlignRight | Qt::AlignVCenter, "lwmatysik.github.io/cohort-eql");
    }
};

}  // namespace

QRectF cropFor(const CardPicture& pic, const QSizeF& target) {
    const QSizeF full = pic.image.size();
    if (full.isEmpty() || target.isEmpty()) return {};
    const QSizeF part = target.scaled(full, Qt::KeepAspectRatio) / std::clamp(pic.zoom, 1.0, 6.0);
    return {QPointF((full.width() - part.width()) * std::clamp(pic.x, 0.0, 1.0), (full.height() - part.height()) * std::clamp(pic.y, 0.0, 1.0)), part};
}

QRectF cropWithin(const QRectF& seen, const QSizeF& target) {
    if (seen.isEmpty() || target.isEmpty()) return {};
    QRectF part({}, target.scaled(seen.size(), Qt::KeepAspectRatio));
    part.moveCenter(seen.center());
    return part & seen;
}

QImage renderFightCard(const FightCard& c, const card::Layout& layout, const CardPicture& pic, CardPreview* preview) {
    // Measured first (text needs a font, not a painter), then drawn on a picture of that height.
    QImage none(1, 1, QImage::Format_ARGB32_Premultiplied);
    QPainter p(&none);
    Drawing measure(p, c, layout, pic, preview != nullptr);
    std::vector<const card::Block*> blocks;
    std::vector<int> spans;
    for (const auto& b : layout.blocks)
        if (preview || measure.has(b)) {
            blocks.push_back(&b);
            spans.push_back(b.span);
        }
    const auto cells = card::flow(spans);
    std::vector<QRect> at;
    std::vector<int> rowH(cells.empty() ? 0 : static_cast<size_t>(cells.back().row) + 1);
    const double column = static_cast<double>(kWidth - 2 * kPad + kColGap) / card::kColumns;
    for (size_t i = 0; i < blocks.size(); ++i) {
        const int left = static_cast<int>(std::lround(cells[i].col * column)), right = static_cast<int>(std::lround((cells[i].col + spans[i]) * column));
        const int w = right - left - kColGap, h = measure.height(*blocks[i], w);
        at.emplace_back(kPad + left, 0, w, h);
        rowH[static_cast<size_t>(cells[i].row)] = std::max(rowH[static_cast<size_t>(cells[i].row)], h);
    }
    int y = kPad;
    std::vector<int> rowY;
    for (size_t r = 0; r < rowH.size(); ++r) {
        rowY.push_back(y);
        // Rows of numbers sit as close to each other as the numbers in them.
        const auto numbers = [&](size_t row) {
            for (size_t i = 0; i < blocks.size(); ++i)
                if (static_cast<size_t>(cells[i].row) == row && blocks[i]->type != card::Type::Number) return false;
            return true;
        };
        y += rowH[r] + (r + 1 == rowH.size() ? 0 : numbers(r) && numbers(r + 1) ? kColGap : kGap);
    }
    for (size_t i = 0; i < blocks.size(); ++i) {
        const auto row = static_cast<size_t>(cells[i].row);
        at[i].moveTop(rowY[row]);
        if (blocks[i]->type == card::Type::Picture) at[i].setHeight(rowH[row]);  // as tall as what it's beside
    }
    // Cohort's line has its own space under it.
    const int height = blocks.empty() ? 2 * kPad + kNumberH : y + (blocks.back()->type == card::Type::Credit ? 0 : kPad);
    p.end();

    const qreal dpr = preview ? std::clamp(preview->scale, 0.1, 3.0) : 2.0;
    QImage img((QSizeF(kWidth, height) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    p.begin(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);

    const QRect page(0, 0, kWidth, height);
    const bool behind = layout.backdrop == "picture" && !pic.image.isNull();
    if (behind && (preview || !pic.seen || !pic.page.isEmpty())) {
        drawPicture(p, page, pic, preview || !pic.seen ? cropFor(pic, page.size()) : cropWithin(pic.page, page.size()));
        p.fillRect(page, QColor(11, 12, 31, 205));
    } else if (layout.backdrop == "black") {
        p.fillRect(page, QColor("#08080a"));
    } else {
        QLinearGradient bg(0, 0, 0, height);
        bg.setColorAt(0, kBgTop);
        bg.setColorAt(1, kBgBottom);
        p.fillRect(page, bg);
    }
    // An edge along the top, in your colour.
    QLinearGradient edge(0, 0, kWidth, 0);
    edge.setColorAt(0, layout.accent);
    edge.setColorAt(1, QColor(layout.accent.red(), layout.accent.green(), layout.accent.blue(), 40));
    p.fillRect(QRect(0, 0, kWidth, 6), edge);

    Drawing drawing(p, c, layout, pic, preview != nullptr);
    for (size_t i = 0; i < blocks.size(); ++i) drawing.draw(*blocks[i], at[i]);
    p.end();
    if (preview) {
        preview->picturePage = behind ? cropFor(pic, page.size()) : QRectF();
        preview->pictureBlock = {};
        for (size_t i = 0; i < blocks.size(); ++i)
            if (blocks[i]->type == card::Type::Picture) preview->pictureBlock = cropFor(pic, at[i].size());
        preview->blocks = std::move(at);
    }
    return img;
}

}  // namespace eqb::ui
