#include "ui/FightCard.h"

#include <QApplication>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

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
const QColor kYou("#f2a600");
const QColor kGroup("#ee7fac");
const QColor kTaken("#4f9df0");
const QColor kOthers[] = {QColor("#e76624"), QColor("#ee7fac"), QColor("#0aac23"), QColor("#9887ef"), QColor("#eb6263"),
                          QColor("#00a888")};

constexpr int kWidth = 1200;
constexpr int kPad = 48;
constexpr int kRowH = 46;
constexpr int kMaxRows = 8;

QFont font(int px, int weight = QFont::Normal, double spacing = 0) {
    QFont f = QApplication::font();
    f.setPixelSize(px);
    f.setWeight(static_cast<QFont::Weight>(weight));
    if (spacing != 0) f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    return f;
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

QString perSecond(double v) { return compact(v); }

}  // namespace

QImage renderFightCard(const FightCard& c) {
    const QString unit = c.kind == FightCard::Kind::Healing ? QObject::tr("hps") : c.kind == FightCard::Kind::Taken ? QObject::tr("dtps") : QObject::tr("dps");
    const double secs = static_cast<double>(std::max<int64_t>(1, c.seconds));
    int64_t total = 0, yours = 0;
    int rank = 0, place = 0;
    for (const auto& r : c.rows) {
        total += r.total;
        ++rank;
        if (r.you) {
            yours += r.total;
            if (!place) place = rank;
        }
    }
    const size_t rows = std::min<size_t>(c.rows.size(), kMaxRows);
    const size_t abilities = std::min<size_t>(c.abilities.size(), kMaxRows);
    const bool chart = !c.you.empty();

    // Layout, top to bottom.
    const int headerH = 150, tilesH = 156, gap = 28;
    const int listsH = 40 + static_cast<int>(std::max<size_t>({rows, abilities, 1})) * kRowH + 16;
    const int chartH = chart ? 270 : 0;
    const int footerH = 72;
    const int height = kPad + headerH + tilesH + gap + listsH + (chart ? gap + chartH : 0) + gap + footerH;

    const qreal dpr = 2.0;
    QImage img(QSize(kWidth, height) * dpr, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);

    QLinearGradient bg(0, 0, 0, height);
    bg.setColorAt(0, kBgTop);
    bg.setColorAt(1, kBgBottom);
    p.fillRect(QRect(0, 0, kWidth, height), bg);
    // A gold edge along the top.
    QLinearGradient edge(0, 0, kWidth, 0);
    edge.setColorAt(0, kYou);
    edge.setColorAt(1, QColor(kYou.red(), kYou.green(), kYou.blue(), 40));
    p.fillRect(QRect(0, 0, kWidth, 6), edge);

    const int inner = kWidth - 2 * kPad;
    int y = kPad;

    // --- header -------------------------------------------------------------------------------
    {
        QString kicker = c.kind == FightCard::Kind::Healing ? QObject::tr("Healing report")
                         : c.kind == FightCard::Kind::Taken ? QObject::tr("Damage taken report")
                                                            : QObject::tr("Fight report");
        QStringList bits{kicker.toUpper()};
        if (!c.when.isEmpty()) bits << c.when;
        if (!c.zone.isEmpty()) bits << c.zone;
        p.setFont(font(14, QFont::DemiBold, 1.4));
        p.setPen(kYou);
        elided(p, QRect(kPad, y, inner - 220, 22), Qt::AlignLeft | Qt::AlignVCenter, bits.join("   ·   "));

        p.setFont(font(46, QFont::Bold));
        p.setPen(kText);
        elided(p, QRect(kPad, y + 30, inner - 220, 64), Qt::AlignLeft | Qt::AlignVCenter, c.title);
        p.setFont(font(19));
        p.setPen(kDim);
        QString sub = c.character.isEmpty() ? QString() : QObject::tr("Shared by %1").arg(c.character);
        if (c.mobs > 1) sub += (sub.isEmpty() ? "" : "   ·   ") + QObject::tr("%1 mobs").arg(c.mobs);
        p.drawText(QRect(kPad, y + 98, inner - 220, 28), Qt::AlignLeft | Qt::AlignVCenter, sub);

        // The fight's length, big, at the right.
        p.setFont(font(13, QFont::DemiBold, 1.6));
        p.drawText(QRect(kWidth - kPad - 220, y + 4, 220, 18), Qt::AlignRight | Qt::AlignVCenter, QObject::tr("DURATION"));
        p.setFont(font(46, QFont::Bold));
        p.setPen(kText);
        p.drawText(QRect(kWidth - kPad - 220, y + 30, 220, 64), Qt::AlignRight | Qt::AlignVCenter, duration(c.seconds));
        y += headerH;
    }

    // --- four numbers ---------------------------------------------------------------------------
    {
        struct Tile {
            QString label, value, sub;
            QColor colour;
        };
        int crits = 0, hits = 0;
        const FightCard::Ability* biggest = nullptr;
        for (const auto& a : c.abilities) {
            crits += a.crits;
            hits += a.hits;
            if (!biggest || a.max > biggest->max) biggest = &a;
        }
        const QString whose = c.kind == FightCard::Kind::Taken ? QObject::tr("Taken") : QObject::tr("Your");
        std::vector<Tile> tiles;
        tiles.push_back({QObject::tr("%1 %2").arg(whose, unit.toUpper()), perSecond(static_cast<double>(yours) / secs),
                         place ? QObject::tr("#%1 of %2  ·  %3 total").arg(place).arg(c.rows.size()).arg(compact(static_cast<double>(yours)))
                               : QObject::tr("%1 total").arg(compact(static_cast<double>(yours))),
                         kYou});
        tiles.push_back({QObject::tr("Your share"),
                         total > 0 ? QString::number(100.0 * static_cast<double>(yours) / static_cast<double>(total), 'f', 0) + "%" : "-",
                         c.rows.size() == 1 ? QObject::tr("of %1, all yours").arg(compact(static_cast<double>(total)))
                                            : QObject::tr("of %1, by %2 players").arg(compact(static_cast<double>(total)), QString::number(c.rows.size())),
                         kText});
        tiles.push_back({QObject::tr("Everyone"), perSecond(static_cast<double>(total) / secs), unit + QObject::tr(" together"), kGroup});
        if (biggest && biggest->max > 0)
            tiles.push_back({c.kind == FightCard::Kind::Taken ? QObject::tr("Hardest hit") : QObject::tr("Biggest hit"),
                             grouped(biggest->max), biggest->name, kText});
        else
            tiles.push_back({QObject::tr("Crit rate"), hits ? QString::number(100.0 * crits / hits, 'f', 0) + "%" : "-",
                             QObject::tr("%1 of %2 hits").arg(crits).arg(hits), kText});

        const int tw = (inner - 3 * 16) / 4;
        for (size_t i = 0; i < tiles.size(); ++i) {
            const QRect r(kPad + static_cast<int>(i) * (tw + 16), y, tw, tilesH - 20);
            QPainterPath path;
            path.addRoundedRect(r, 14, 14);
            p.fillPath(path, kPanel);
            if (i == 0) p.fillRect(QRect(r.left(), r.top() + 18, 4, r.height() - 36), kYou);
            p.setFont(font(12, QFont::DemiBold, 1.5));
            p.setPen(kDim);
            p.drawText(r.adjusted(22, 16, -16, 0), Qt::AlignLeft | Qt::AlignTop, tiles[i].label.toUpper());
            p.setFont(font(40, QFont::Bold));
            p.setPen(tiles[i].colour);
            p.drawText(r.adjusted(20, 36, -16, 0), Qt::AlignLeft | Qt::AlignTop, tiles[i].value);
            p.setFont(font(14));
            p.setPen(kDim);
            elided(p, r.adjusted(22, 0, -16, -14), Qt::AlignLeft | Qt::AlignBottom, tiles[i].sub);
        }
        y += tilesH + gap - 20;
    }

    // --- who did what, and with what --------------------------------------------------------------
    {
        const int colW = (inner - 40) / 2;
        auto bars = [&](int x, const QString& title, auto rowAt, size_t n, size_t of, int64_t top) {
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
                p.setPen(bold ? kYou : kText);
                elided(p, QRect(x, ry, colW - rightW, 24), Qt::AlignLeft | Qt::AlignVCenter, name);
                p.setFont(font(15));
                p.setPen(kDim);
                p.drawText(QRect(x + colW - rightW, ry, rightW, 24), Qt::AlignRight | Qt::AlignVCenter, right);
            }
            if (of > n) {
                p.setFont(font(14));
                p.setPen(kDim);
                p.drawText(x, y + 32 + static_cast<int>(n) * kRowH + 4, QObject::tr("+ %1 more").arg(of - n));
            }
        };
        struct BarRow {
            QString name;
            int64_t value;
            QString right;
            QColor colour;
            bool bold;
        };
        const QString side = c.kind == FightCard::Kind::Healing ? QObject::tr("Healing by player")
                             : c.kind == FightCard::Kind::Taken ? QObject::tr("Damage taken by player")
                                                                : QObject::tr("Damage by player");
        int other = 0;
        std::vector<QColor> colours;
        for (const auto& r : c.rows) colours.push_back(r.you ? kYou : kOthers[other++ % 6]);
        bars(kPad, side, [&](size_t i) {
            const auto& r = c.rows[i];
            QString right = QObject::tr("%1  ·  %2 %3").arg(compact(static_cast<double>(r.total)), perSecond(static_cast<double>(r.total) / secs), unit);
            if (total > 0) right += QObject::tr("  ·  %1%").arg(100.0 * static_cast<double>(r.total) / static_cast<double>(total), 0, 'f', 0);
            return BarRow{QStringLiteral("%1. %2").arg(i + 1).arg(r.name), r.total, right, colours[i], r.you};
        }, rows, c.rows.size(), c.rows.empty() ? 0 : c.rows.front().total);

        const QString mine = c.kind == FightCard::Kind::Healing ? QObject::tr("Your heals")
                             : c.kind == FightCard::Kind::Taken ? QObject::tr("What hit you")
                                                                : QObject::tr("Your abilities");
        int64_t mineTotal = 0;
        for (const auto& a : c.abilities) mineTotal += a.total;
        if (abilities > 0)
            bars(kPad + colW + 40, mine, [&](size_t i) {
                const auto& a = c.abilities[i];
                QString right = compact(static_cast<double>(a.total));
                if (mineTotal > 0) right += QObject::tr("  ·  %1%").arg(100.0 * static_cast<double>(a.total) / static_cast<double>(mineTotal), 0, 'f', 0);
                if (a.crits > 0 && c.kind != FightCard::Kind::Taken) right += QObject::tr("  ·  %1% crit").arg(100.0 * a.crits / a.hits, 0, 'f', 0);
                QColor col = kYou;
                col.setAlpha(static_cast<int>(255 - std::min<size_t>(i, 6) * 25));
                return BarRow{a.name, a.total, right, col, false};
            }, abilities, c.abilities.size(), c.abilities.front().total);
        y += listsH;
    }

    // --- over time ------------------------------------------------------------------------------
    if (chart) {
        y += gap;
        const QRect box(kPad, y, inner, chartH);
        QPainterPath bgp;
        bgp.addRoundedRect(box, 14, 14);
        p.fillPath(bgp, kPanel);
        heading(p, box.left() + 22, box.top() + 30, QObject::tr("DPS over time  ·  5-second average"));
        // Legend, right-aligned.
        {
            struct L {
                QString name;
                QColor colour;
            };
            std::vector<L> legend{{QObject::tr("You + pets"), kYou}};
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
            fill.setColorAt(0, QColor(kYou.red(), kYou.green(), kYou.blue(), 110));
            fill.setColorAt(1, QColor(kYou.red(), kYou.green(), kYou.blue(), 10));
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
        p.setPen(QPen(kYou, 3.0));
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
        y += chartH;
    }

    // --- footer ---------------------------------------------------------------------------------
    {
        y += gap;
        p.setPen(QPen(kLine, 1));
        p.drawLine(kPad, y, kWidth - kPad, y);
        const int fy = y + 22;
        const QImage icon(":/icons/cohort-eql.png");
        if (!icon.isNull()) p.drawImage(QRect(kPad, fy, 30, 30), icon);
        p.setFont(font(19, QFont::Bold));
        p.setPen(kText);
        const int nameW = QFontMetrics(p.font()).horizontalAdvance("Cohort");
        p.drawText(QRect(kPad + 42, fy, nameW + 4, 30), Qt::AlignLeft | Qt::AlignVCenter, "Cohort");
        p.setFont(font(15));
        p.setPen(kDim);
        p.drawText(QRect(kPad + 42 + nameW + 10, fy, 500, 30), Qt::AlignLeft | Qt::AlignVCenter,
                   QObject::tr("the free EverQuest Legends log parser"));
        p.drawText(QRect(kWidth - kPad - 420, fy, 420, 30), Qt::AlignRight | Qt::AlignVCenter, "lwmatysik.github.io/cohort-eql");
    }
    p.end();
    return img;
}

}  // namespace eqb::ui
