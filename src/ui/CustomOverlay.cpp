#include "ui/CustomOverlay.h"

#include <QApplication>
#include <QClipboard>
#include <QDate>
#include <QDateTime>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

#include "core/DropRate.h"
#include "core/Knowledge.h"
#include "ui/Actors.h"
#include "ui/Alerts.h"
#include "ui/Charts.h"
#include "ui/Gear.h"
#include "ui/LevelingPage.h"
#include "ui/OverlayEditor.h"
#include "ui/RaidsPage.h"
#include "ui/TodoOverlay.h"
#include "ui/Util.h"
#include "ui/WidgetData.h"

namespace eqb::ui {

using widgets::Type;
using widgets::Widget;

namespace {
// The overlays are always dark (they sit over the game), so their colours are fixed.
const QColor kText(225, 228, 234), kDim(150, 156, 168), kFaint(255, 255, 255, 28);
const QColor kTimer(120, 150, 230), kBad(220, 60, 61), kGood(46, 158, 106);
constexpr int kPad = 10, kGap = 8;

QFont scaled(const QFont& base, double by, bool bold) {
    QFont f = base;
    f.setPointSizeF(f.pointSizeF() * by);
    f.setBold(bold);
    return f;
}

// A thin rounded bar, `frac` of it filled.
void bar(QPainter& p, const QRectF& r, double frac, const QColor& c) {
    p.setPen(Qt::NoPen);
    p.setBrush(kFaint);
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    if (frac <= 0) return;
    p.setBrush(c);
    p.drawRoundedRect(QRectF(r.left(), r.top(), std::max(r.height(), r.width() * std::clamp(frac, 0.0, 1.0)), r.height()),
                      r.height() / 2, r.height() / 2);
}

void text(QPainter& p, const QRect& r, const QString& s, const QColor& c, int align = Qt::AlignVCenter | Qt::AlignLeft) {
    p.setPen(c);
    p.drawText(r, align, p.fontMetrics().elidedText(s, Qt::ElideRight, r.width()));
}

// Left and right on one line: the right side whole, the left cut to fit.
void pair(QPainter& p, const QRect& r, const QString& left, const QString& right, const QColor& lc, const QColor& rc) {
    const int rw = p.fontMetrics().horizontalAdvance(right);
    text(p, r.adjusted(0, 0, -(rw + 8), 0), left, lc);
    p.setPen(rc);
    p.drawText(r, Qt::AlignVCenter | Qt::AlignRight, right);
}

}  // namespace

// ---- CustomOverlay ----

CustomOverlay::CustomOverlay(const widgets::Overlay& spec, AlertCenter& alerts, CustomOverlays& owner)
    : FloatingPanel("CustomOverlay-" + spec.id, tr("Cohort - %1").arg(spec.name), QSize(300, 260), QPoint(120, 160)),
      alerts_(alerts), owner_(owner) {
    frame_.setInterval(250);
    connect(&frame_, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    setSpec(spec);
}

void CustomOverlay::setSpec(const widgets::Overlay& spec) {
    spec_ = spec;
    setWindowTitle(tr("Cohort - %1").arg(spec_.name));
    setHeader(spec_.name, QString(), false);
    counts_.resize(static_cast<size_t>(spec_.widgets.size()));
    maps_.assign(counts_.size(), {});
    for (size_t i = 0; i < counts_.size(); ++i) {
        const Widget& w = spec_.widgets[static_cast<qsizetype>(i)];
        if (w.type != Type::Counter || counts_[i].text != w.text) counts_[i] = Count{w.text, 0, 0};
    }
    if (ticks()) frame_.start();
    else frame_.stop();
    update();
}

bool CustomOverlay::ticks() const {
    return std::any_of(spec_.widgets.begin(), spec_.widgets.end(),
                       [](const Widget& w) { return w.type == Type::Timers || w.type == Type::Buffs || w.type == Type::Clock || w.type == Type::Named; });
}

void CustomOverlay::setData(const WidgetData* d) {
    data_ = d;
    if (d) {
        const bool live = d->live;
        QString right;
        if (live && d->fight) right = duration(d->fight->duration());
        setHeader(spec_.name, right, live);
    }
    update();
}

void CustomOverlay::countLines(const std::vector<FeedItem>& items) {
    for (size_t i = 0; i < counts_.size(); ++i) {
        Count& c = counts_[i];
        if (c.text.isEmpty() || spec_.widgets[static_cast<qsizetype>(i)].type != Type::Counter) continue;
        const std::string needle = S(c.text);
        for (const FeedItem& f : items) {
            // Case-insensitive "contains", plainly: no patterns in someone else's overlay code.
            const auto hit = std::search(f.text.begin(), f.text.end(), needle.begin(), needle.end(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
            });
            if (hit == f.text.end()) continue;
            ++c.n;
            c.last = f.ts * 1000;
        }
    }
}

int CustomOverlay::shownRows(const Widget& w) const {
    int n = 0;
    switch (w.type) {
        case Type::Meter:
            if (data_ && data_->fight) {
                const auto mode = w.mode == "taken" ? MeterMode::Taken : w.mode == "heals" ? MeterMode::Heals : MeterMode::Dealt;
                n = static_cast<int>(buildActors(*data_->fight, mode, true, data_->snap.pets, data_->snap.status.character).size());
            }
            break;
        case Type::Timers:
            for (const auto& c : alerts_.countdowns()) n += timerWanted(c, w.mode);
            break;
        case Type::Buffs:
            for (const auto& b : alerts_.buffs()) n += w.mode == "all" || (w.mode == "bad") == b.bad;
            break;
        case Type::Loot: n = data_ ? static_cast<int>(data_->loot.size()) : 0; break;
        case Type::Drops: n = data_ ? static_cast<int>(data_->drops.size()) : 0; break;
        case Type::Abilities:
        case Type::Procs:
        case Type::Fights:
        case Type::Death:
        case Type::Named:
        case Type::Crawl:
        case Type::Raids:
        case Type::Hunt:
        case Type::Todo:
        case Type::Factions:
            n = data_ ? static_cast<int>(widgetList(w, *data_).rows.size()) : 0;
            if (!n) return 0;  // (its one line says so)
            break;
        case Type::Currency:
            if (data_)
                if (const auto it = data_->haul.find(w.mode); it != data_->haul.end()) n = static_cast<int>(moteTiers(it->second).size());
            return std::max(n, 1);
        default: return w.rows;
    }
    return std::clamp(n, 1, w.rows);  // nothing: one line saying so
}

int CustomOverlay::heightOf(const Widget& w, int width, bool full) const {
    const QFontMetrics fm(font());
    const int line = fm.height() + 4;
    const QFontMetrics big(scaled(font(), 1.7, true));
    const int rows = full ? w.rows : shownRows(w);
    switch (w.type) {
        case Type::Stats: return big.height() + fm.height();
        case Type::Meter: return rows * (line + 2);
        case Type::Xp: return 10 + 2 * line;
        case Type::Timers:
        case Type::Buffs:
        case Type::Loot: return rows * line;
        case Type::Target: return 2 * line;
        case Type::Graph: return 56;
        case Type::Clock: return big.height() + (w.mode == "both" ? fm.height() : 0);
        case Type::Location: return 2 * line;
        case Type::Counter: return line + fm.height();
        case Type::Currency: return big.height() + line + (full ? std::max(shownRows(w), 6) : shownRows(w)) * line;
        case Type::Drops: return line + rows * line;
        case Type::Abilities:
        case Type::Procs:
        case Type::Fights:
        case Type::Death:
        case Type::Named:
        case Type::Crawl:
        case Type::Raids:
        case Type::Hunt:
        case Type::Todo:
        case Type::Factions:
            return line + (data_ && !widgetList(w, *data_).sub.isEmpty() ? line : 0) + rows * (line + 2);
        case Type::Map: return line + 220;
        case Type::Note: {
            const QRect b = fm.boundingRect(QRect(0, 0, std::max(40, width), 10000), Qt::TextWordWrap, w.text);
            return (w.label.isEmpty() ? 0 : line) + b.height();
        }
    }
    return line;
}

int CustomOverlay::fitHeight() const {
    const int w = width() - 2 * kPad;
    int h = headerHeight() + 8;
    for (const Widget& wd : spec_.widgets) h += heightOf(wd, w, true) + kGap;
    return std::max(h + 4, headerHeight() + 40);
}

void CustomOverlay::paintEvent(QPaintEvent* e) {
    FloatingPanel::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int left = kPad, w = width() - 2 * kPad;
    int y = headerHeight() + 8;
    if (spec_.widgets.isEmpty()) {
        p.setPen(kDim);
        p.drawText(QRect(left, y, w, height() - y - 8), Qt::AlignTop | Qt::TextWordWrap,
                   tr("No widgets yet: right-click and choose Edit to add some."));
        return;
    }
    for (qsizetype i = 0; i < spec_.widgets.size(); ++i) {
        const Widget& wd = spec_.widgets[i];
        const int h = heightOf(wd, w, false);  // lists as long as what's in them: the rest packs up
        if (y >= height() - 6) break;
        if (i > 0) {  // a hairline between widgets
            p.setPen(QColor(255, 255, 255, 18));
            p.drawLine(QPointF(left, y - kGap / 2.0), QPointF(left + w, y - kGap / 2.0));
        }
        p.save();
        p.setClipRect(QRect(left - 2, y - 2, w + 4, std::min(h + 4, height() - y - 2)));
        paintWidget(p, wd, static_cast<size_t>(i), QRect(left, y, w, h));
        p.restore();
        y += h + kGap;
    }
}

void CustomOverlay::paintWidget(QPainter& p, const Widget& w, size_t index, QRect r) {
    const QFontMetrics fm(font());
    const int line = fm.height() + 4;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    p.setFont(font());
    auto waiting = [&](const QString& s) { text(p, QRect(r.left(), r.top(), r.width(), line), s, kDim); };
    if (!data_ && w.type != Type::Clock && w.type != Type::Note && w.type != Type::Timers && w.type != Type::Buffs) {
        waiting(tr("Waiting for the log..."));
        return;
    }
    const WidgetData* d = data_;
    switch (w.type) {
        case Type::Stats: {
            const int n = static_cast<int>(w.metrics.size());
            const int cell = n ? r.width() / n : r.width();
            const QFont small = scaled(font(), 0.85, false);
            const QFontMetrics bm(scaled(font(), 1.7, true));
            for (int k = 0; k < n; ++k) {
                const QRect c(r.left() + k * cell, r.top(), cell - 10, r.height());
                const QString value = metricValue(w.metrics[k], *d);
                // Large, and smaller where a long value ("7h 17m" in a row of four) wouldn't fit.
                double by = 1.7;
                while (by > 1.0 && QFontMetrics(scaled(font(), by, true)).horizontalAdvance(value) > c.width()) by -= 0.1;
                p.setFont(scaled(font(), by, true));
                text(p, QRect(c.left(), c.top(), c.width(), bm.height()), value, kText, Qt::AlignBottom | Qt::AlignLeft);
                p.setFont(small);
                text(p, QRect(c.left(), c.top() + bm.height() - 2, c.width(), fm.height()), widgets::metricShort(w.metrics[k]), kDim);
            }
            p.setFont(font());
            break;
        }
        case Type::Meter: {
            if (!d->fight) return waiting(tr("Waiting for a fight"));
            const auto mode = w.mode == "taken" ? MeterMode::Taken : w.mode == "heals" ? MeterMode::Heals : MeterMode::Dealt;
            const auto actors = buildActors(*d->fight, mode, true, d->snap.pets, d->snap.status.character);
            if (actors.empty()) return waiting(tr("Nothing yet this fight"));
            int64_t total = 0, top = 0;
            for (const auto& a : actors) {
                total += a.total;
                top = std::max(top, a.total);
            }
            const double dur = static_cast<double>(d->fight->duration());
            int y = r.top(), rank = 0;
            for (const auto& a : actors) {
                if (rank >= w.rows) break;
                const QRect row(r.left(), y, r.width(), line);
                QColor c = actorColour(a.key, a.you, true);
                c.setAlpha(a.you ? 150 : 110);
                p.setPen(Qt::NoPen);
                p.setBrush(c);
                p.drawRoundedRect(QRectF(row.left(), row.top() + 1, std::max(4.0, row.width() * static_cast<double>(a.total) / std::max<int64_t>(1, top)), row.height() - 2), 3, 3);
                const double share = total ? 100.0 * static_cast<double>(a.total) / static_cast<double>(total) : 0;
                const QString right = mode == MeterMode::Taken ? QString("%1  %2%").arg(compact(static_cast<double>(a.total))).arg(share, 0, 'f', 0)
                                                               : QString("%1/s  %2%").arg(compact(static_cast<double>(a.total) / dur)).arg(share, 0, 'f', 0);
                pair(p, row.adjusted(5, 0, -5, 0), QString("%1. %2").arg(++rank).arg(a.label), right, kText, kText);
                y += line + 2;
            }
            break;
        }
        case Type::Xp: {
            if (!d->level || d->level->level <= 0) return waiting(tr("Gain some experience and it shows here"));
            const auto& n = *d->level;
            const double into = n.capped ? n.aaPctInto : n.pctInto;
            bar(p, QRectF(r.left(), r.top() + 1, r.width(), 6), into / 100.0, colours::xp());
            int y = r.top() + 10;
            const QString where = n.capped ? tr("Level %1 · AA %2").arg(n.level).arg(into >= 0 ? percent(into, 0) : QStringLiteral("—"))
                                           : tr("Level %1 · %2").arg(n.level).arg(into >= 0 ? percent(into, 1) : QStringLiteral("—"));
            const QString pace = n.capped ? tr("%1 AA/hr").arg(aaRate(n.aaPerHour)) : n.rate60 > 0 ? tr("%1/hr").arg(percent(n.rate60, 0)) : QString();
            pair(p, QRect(r.left(), y, r.width(), line), where, pace, kText, kText);
            y += line;
            const auto& eta = n.capped ? n.aaEtaSecs : n.etaSecs;
            QString go = eta ? (n.capped ? tr("Next AA in about %1").arg(hoursMinutes(*eta)) : tr("Level %1 in %2").arg(n.level + 1).arg(hoursMinutes(*eta)))
                             : QString();
            if (!n.capped && n.killsToLevel) go += (go.isEmpty() ? QString() : QStringLiteral("  ·  ")) + tr("%1 kills").arg(*n.killsToLevel);
            text(p, QRect(r.left(), y, r.width(), line), go.isEmpty() ? tr("Pace after a few kills") : go, n.bonus ? colours::xp() : kDim);
            break;
        }
        case Type::Timers: {
            int y = r.top(), shown = 0;
            for (const auto& c : alerts_.countdowns()) {
                if (!timerWanted(c, w.mode)) continue;
                if (shown++ >= w.rows) break;
                const QRect row(r.left(), y, r.width(), line);
                int x = row.left();
                if (!c.spell.isEmpty()) {
                    p.drawPixmap(QRect(x, row.top() + 2, line - 6, line - 6), abilityIcon(c.spell));
                    x += line - 2;
                }
                const double total = std::max<qint64>(1, c.end - c.start);
                const double left01 = std::clamp((c.end - nowMs) / total, 0.0, 1.0);
                bar(p, QRectF(x, row.bottom() - 2, (row.right() - x) * left01, 2), 1.0, c.done ? kBad : kTimer);
                const QString remain = c.done ? tr("up!") : duration((c.end - nowMs + 999) / 1000);
                pair(p, QRect(x, row.top(), row.right() - x, row.height() - 2), c.label, remain, c.done ? QColor(240, 120, 120) : kText,
                     c.done ? QColor(240, 120, 120) : kText);
                y += line;
            }
            if (!shown) {
                const QString what = w.mode == "mez"         ? tr("No mezzes running")
                                     : w.mode == "respawns"  ? tr("No respawns counting down")
                                     : w.mode == "abilities" ? tr("No abilities coming back")
                                                             : tr("No timers running");
                waiting(what);
            }
            break;
        }
        case Type::Buffs: {
            std::vector<const AlertCenter::Buff*> list;
            for (const auto& b : alerts_.buffs())
                if (w.mode == "all" || (w.mode == "bad") == b.bad) list.push_back(&b);
            std::sort(list.begin(), list.end(), [](const auto* a, const auto* b) {
                if ((a->end == 0) != (b->end == 0)) return b->end == 0;
                return a->end < b->end;
            });
            if (list.empty()) return waiting(w.mode == "bad" ? tr("Nothing bad on you") : tr("No spells on you"));
            int y = r.top(), shown = 0;
            for (const auto* b : list) {
                if (shown++ >= w.rows) break;
                const QRect row(r.left(), y, r.width(), line);
                p.drawPixmap(QRect(row.left(), row.top() + 2, line - 6, line - 6), abilityIcon(b->candidates.isEmpty() ? b->spell : b->candidates.front()));
                const int x = row.left() + line - 2;
                const bool over = AlertCenter::overdue(*b, nowMs);  // lasting longer than learned: on till it fades
                const QString remain = b->end > 0 && !over ? duration((b->end - nowMs + 999) / 1000) : QStringLiteral("?");
                const bool soon = b->end > 0 && !over && b->end - nowMs < 30000;
                pair(p, QRect(x, row.top(), row.right() - x, row.height()), b->spell, remain, b->bad ? QColor(240, 140, 140) : kText,
                     soon ? QColor(255, 210, 120) : kDim);
                y += line;
            }
            break;
        }
        case Type::Target: {
            if (!d->fight) return waiting(tr("Waiting for a fight"));
            const Encounter& f = *d->fight;
            QFont bold = font();
            bold.setBold(true);
            p.setFont(bold);
            pair(p, QRect(r.left(), r.top(), r.width(), line), (d->live ? QStringLiteral("● ") : QString()) + U(f.title()),
                 duration(f.duration()), d->live ? kText : kDim, kDim);
            p.setFont(font());
            const int64_t mine = f.dealtBy("You", true);
            const double share = f.totalDealt ? 100.0 * static_cast<double>(mine) / static_cast<double>(f.totalDealt) : 0;
            text(p, QRect(r.left(), r.top() + line, r.width(), line),
                 tr("You %1 (%2/s) · %3% of the damage · took %4")
                     .arg(compact(static_cast<double>(mine)), compact(static_cast<double>(mine) / static_cast<double>(f.duration())))
                     .arg(share, 0, 'f', 0)
                     .arg(compact(static_cast<double>(f.totalTaken))),
                 kDim);
            break;
        }
        case Type::Graph: {
            if (!d->fight) return waiting(tr("Waiting for a fight"));
            const Encounter& f = *d->fight;
            std::vector<double> a = smooth(w.mode == "taken" ? f.tlTaken : f.tlYou), b;
            if (w.mode == "group") {
                std::vector<int32_t> sum(std::max(f.tlYou.size(), f.tlGroup.size()), 0);
                for (size_t i = 0; i < f.tlYou.size(); ++i) sum[i] += f.tlYou[i];
                for (size_t i = 0; i < f.tlGroup.size(); ++i) sum[i] += f.tlGroup[i];
                b = smooth(sum);
            }
            double peak = 1;
            for (double v : a) peak = std::max(peak, v);
            for (double v : b) peak = std::max(peak, v);
            const size_t n = std::max(a.size(), b.size());
            if (n < 2) return waiting(tr("A few seconds in, the line starts"));
            const QRectF area(r.left(), r.top() + fm.height(), r.width(), r.height() - fm.height() - 2);
            auto path = [&](const std::vector<double>& v, bool fill) {
                QPainterPath pp;
                for (size_t i = 0; i < v.size(); ++i) {
                    const QPointF pt(area.left() + area.width() * static_cast<double>(i) / static_cast<double>(n - 1),
                                     area.bottom() - area.height() * v[i] / peak);
                    if (i == 0) pp.moveTo(pt);
                    else pp.lineTo(pt);
                }
                if (fill && !v.empty()) {
                    pp.lineTo(area.left() + area.width() * static_cast<double>(v.size() - 1) / static_cast<double>(n - 1), area.bottom());
                    pp.lineTo(area.left(), area.bottom());
                    pp.closeSubpath();
                }
                return pp;
            };
            const QColor main = w.mode == "taken" ? colours::taken() : colours::you();
            if (!b.empty()) {
                p.setPen(QPen(colours::group(), 1.5));
                p.setBrush(Qt::NoBrush);
                p.drawPath(path(b, false));
            }
            QColor fill = main;
            fill.setAlpha(50);
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawPath(path(a, true));
            p.setPen(QPen(main, 2));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path(a, false));
            p.setFont(scaled(font(), 0.85, false));
            const QString label = w.mode == "taken" ? tr("taken, 5 s average") : w.mode == "group" ? tr("you and group, 5 s average") : tr("your dps, 5 s average");
            pair(p, QRect(r.left(), r.top(), r.width(), fm.height()), label, tr("peak %1").arg(compact(peak)), kDim, kDim);
            p.setFont(font());
            break;
        }
        case Type::Clock: {
            const QFont big = scaled(font(), 1.7, true);
            const QFontMetrics bm(big);
            const QString now = QLocale().toString(QTime::currentTime(), QLocale::ShortFormat);
            const int64_t played = d ? playedSecs(d->snap.session) : 0;
            p.setFont(big);
            if (w.mode == "played") {
                text(p, QRect(r.left(), r.top(), r.width(), bm.height()), hoursMinutes(played), kText);
                p.setFont(font());
                pair(p, QRect(r.left(), r.top(), r.width(), bm.height()), QString(), tr("played"), kDim, kDim);
            } else {
                text(p, QRect(r.left(), r.top(), r.width(), bm.height()), now, kText);
                p.setFont(font());
                if (w.mode == "both")
                    text(p, QRect(r.left(), r.top() + bm.height() - 2, r.width(), fm.height()),
                         played ? tr("Played %1 this session").arg(hoursMinutes(played)) : tr("Played: —"), kDim);
            }
            break;
        }
        case Type::Location: {
            const SessionStats& s = d->snap.session;
            QFont bold = font();
            bold.setBold(true);
            p.setFont(bold);
            text(p, QRect(r.left(), r.top(), r.width(), line), s.zone.empty() ? tr("Zone unknown") : U(s.zone), kText);
            p.setFont(font());
            QString loc = tr("Type /loc and it shows here");
            if (s.loc.ts && s.loc.zone == s.zone)
                loc = tr("/loc %1, %2, %3 · %4")
                          .arg(std::lround(s.loc.x))
                          .arg(std::lround(s.loc.y))
                          .arg(std::lround(s.loc.z))
                          .arg(ago(std::max<int64_t>(0, QDateTime::currentSecsSinceEpoch() - s.loc.ts)));
            text(p, QRect(r.left(), r.top() + line, r.width(), line), loc, kDim);
            break;
        }
        case Type::Counter: {
            const Count& c = counts_[index];
            const QString title = w.label.isEmpty() ? QStringLiteral("“%1”").arg(w.text) : w.label;
            QFont big = scaled(font(), 1.3, true);
            p.setFont(big);
            const QString n = QString::number(c.n);
            const int nw = QFontMetrics(big).horizontalAdvance(n);
            p.setPen(kText);
            p.drawText(QRect(r.right() - nw, r.top(), nw, line), Qt::AlignVCenter | Qt::AlignRight, n);
            p.setFont(font());
            text(p, QRect(r.left(), r.top(), r.width() - nw - 8, line), title, kText);
            text(p, QRect(r.left(), r.top() + line - 2, r.width(), fm.height()),
                 c.last ? tr("last %1").arg(ago(std::max<qint64>(0, nowMs - c.last) / 1000)) : tr("not seen since you started counting"), kDim);
            break;
        }
        case Type::Loot: {
            if (d->loot.empty()) return waiting(tr("Nothing looted yet"));
            int y = r.top(), shown = 0;
            const int64_t now = QDateTime::currentSecsSinceEpoch();
            for (const auto& l : d->loot) {
                if (shown++ >= w.rows) break;
                const QRect row(r.left(), y, r.width(), line);
                p.drawPixmap(QRect(row.left(), row.top() + 2, line - 6, line - 6), itemIcon(l.item));
                const int x = row.left() + line - 2;
                QString name = U(l.item);
                if (l.qty > 1) name += QStringLiteral(" ×%1").arg(l.qty);
                pair(p, QRect(x, row.top(), row.right() - x, row.height()), name, hoursMinutes(std::max<int64_t>(0, now - l.ts)), kText, kDim);
                y += line;
            }
            break;
        }
        case Type::Drops: {
            if (d->target.empty()) return waiting(tr("Fight or /consider a mob to see what it drops"));
            QFont bold = font();
            bold.setBold(true);
            p.setFont(bold);
            const QString kills = d->targetKills == 1 ? tr("1 kill seen") : d->targetKills ? tr("%1 kills seen").arg(d->targetKills) : tr("no kills seen");
            pair(p, QRect(r.left(), r.top(), r.width(), line), U(d->target), d->targetConsidered ? tr("considered · %1").arg(kills) : kills, kText, kDim);
            p.setFont(font());
            int y = r.top() + line;
            if (d->drops.empty()) {
                text(p, QRect(r.left(), y, r.width(), line), tr("Nothing looted from it yet, and the wiki lists no drops"), kDim);
                break;
            }
            int shown = 0;
            for (const auto& row : d->drops) {
                if (shown++ >= w.rows) break;
                const MobDrop& m = row.d;
                const QRect rr(r.left(), y, r.width(), line);
                p.drawPixmap(QRect(rr.left(), rr.top() + 2, line - 6, line - 6), itemIcon(m.item));
                const int x = rr.left() + line - 2;
                QString name = U(m.item);
                if (row.hunt) name = QString::fromUtf8("⚑ ") + name;
                else if (row.upgrade) name = QString::fromUtf8("▲ ") + name;
                QString rate;
                if (m.wikiOnly) rate = tr("wiki");
                else if (d->targetKills > 0 && m.drops <= d->targetKills) {
                    const DropRate dr = dropRate(m.drops, d->targetKills);
                    rate = dr.rate > 0 ? tr("1 in %1").arg(std::max<int64_t>(1, std::llround(1.0 / dr.rate))) : QString();
                } else rate = QStringLiteral("×%1").arg(m.qty);
                const bool dim = m.wikiOnly || (m.qty > 0 && m.sold == m.qty);  // never had, or always sold
                const QColor colour = row.hunt ? QColor(255, 206, 84) : row.upgrade ? QColor(120, 214, 120) : dim ? kDim : kText;
                pair(p, QRect(x, rr.top(), rr.right() - x, rr.height()), name, rate, colour, kDim);
                y += line;
            }
            break;
        }
        case Type::Abilities:
        case Type::Procs:
        case Type::Fights:
        case Type::Death:
        case Type::Named:
        case Type::Crawl:
        case Type::Raids:
        case Type::Hunt:
        case Type::Todo:
        case Type::Factions: {
            const WidgetList list = widgetList(w, *d);
            if (!list.empty.isEmpty()) return waiting(list.empty);
            QFont bold = font();
            bold.setBold(true);
            p.setFont(bold);
            pair(p, QRect(r.left(), r.top(), r.width(), line), list.title, list.note, kText, kDim);
            p.setFont(font());
            int y = r.top() + line;
            if (!list.sub.isEmpty()) text(p, QRect(r.left(), y, r.width(), line), list.sub, kDim), y += line;
            for (const auto& x : list.rows) {
                const QRect row(r.left(), y, r.width(), line);
                if (x.fill >= 0) {
                    QColor c = list.colour;
                    c.setAlpha(120);
                    p.setPen(Qt::NoPen);
                    p.setBrush(c);
                    p.drawRoundedRect(QRectF(row.left(), row.top() + 1, std::max(4.0, row.width() * x.fill), row.height() - 2), 3, 3);
                    pair(p, row.adjusted(5, 0, -5, 0), x.left, x.right, kText, kText);
                } else {
                    const QColor colour = x.tone == WidgetList::Hunt ? QColor(255, 206, 84) : x.tone == WidgetList::Up ? QColor(120, 214, 120)
                                          : x.tone == WidgetList::Bad ? QColor(240, 140, 140) : x.tone == WidgetList::Dim ? kDim : kText;
                    const QString right = !x.end ? x.right : x.end > nowMs ? duration((x.end - nowMs + 999) / 1000) : tr("up!");
                    pair(p, row, x.left, right, colour, kDim);
                    if (x.end > x.start && x.end > nowMs)
                        bar(p, QRectF(row.left(), row.bottom(), row.width(), 2), static_cast<double>(x.end - nowMs) / static_cast<double>(x.end - x.start), kTimer);
                }
                y += line + 2;
            }
            break;
        }
        case Type::Map: {
            if (!d->map) return waiting(d->snap.session.zone.empty() ? tr("Zone unknown") : tr("No map of %1").arg(U(d->snap.session.zone)));
            const bool lost = w.mode == "near" && !d->you;
            pair(p, QRect(r.left(), r.top(), r.width(), line), d->map->name,
                 d->you ? ago(std::max<int64_t>(0, QDateTime::currentSecsSinceEpoch() - d->you->ts)) : lost ? tr("type /loc") : QString(), kText, kDim);
            paintZoneMap(p, QRect(r.left(), r.top() + line, r.width(), r.height() - line), *d->map, d->you, w.mode == "near", maps_[index]);
            break;
        }
        case Type::Currency: {
            const auto it = d->haul.find(w.mode);
            if (it == d->haul.end()) return waiting(w.mode == "session" ? tr("Waiting for a session to start") : tr("Waiting for the log..."));
            const WidgetData::Haul& h = it->second;
            const QFont big = scaled(font(), 1.7, true);
            const QFontMetrics bm(big);
            p.setFont(big);
            text(p, QRect(r.left(), r.top(), r.width(), bm.height()), plat(h.copper), kText, Qt::AlignBottom | Qt::AlignLeft);
            p.setFont(font());
            QString pace = w.mode == "today" ? tr("today") : tr("this session");
            if (w.mode == "session") {
                const int64_t played = playedSecs(d->snap.session);
                if (played >= 300) pace = tr("%1/hr").arg(plat(std::llround(static_cast<double>(h.copper) * 3600.0 / static_cast<double>(played))));
            }
            pair(p, QRect(r.left(), r.top(), r.width(), bm.height() - 4), QString(), pace, kDim, kDim);
            int y = r.top() + bm.height();
            QStringList from;
            for (const auto& [src, cp] : h.coin)
                if (cp > 0 && from.size() < 3) from << QStringLiteral("%1 %2").arg(sourceName(src), plat(cp));
            p.setFont(scaled(font(), 0.9, false));
            text(p, QRect(r.left(), y, r.width(), line), from.isEmpty() ? tr("No coin yet") : from.join(QStringLiteral("  ·  ")), kDim);
            p.setFont(font());
            y += line;
            const auto tiers = moteTiers(h);
            if (tiers.empty()) {
                text(p, QRect(r.left(), y, r.width(), line), w.mode == "today" ? tr("No motes yet today") : tr("No motes yet this session"), kDim);
                break;
            }
            for (const auto& t : tiers) {
                const QRect row(r.left(), y, r.width(), line);
                p.drawPixmap(QRect(row.left(), row.top() + 2, line - 6, line - 6), itemIcon(t.mote));
                const int x = row.left() + line - 2;
                const QString name = t.tier.isEmpty() ? tr("Mote of Potential") : tr("%1 motes").arg(t.tier);
                QString count = QString::number(t.motes);
                if (t.fragments == 1) count += tr("  + 1 fragment");
                else if (t.fragments > 1) count += tr("  + %1 fragments").arg(t.fragments);
                pair(p, QRect(x, row.top(), row.right() - x, row.height()), name, count, kText, t.motes ? kText : kDim);
                y += line;
            }
            break;
        }
        case Type::Note: {
            int y = r.top();
            if (!w.label.isEmpty()) {
                QFont bold = font();
                bold.setBold(true);
                p.setFont(bold);
                text(p, QRect(r.left(), y, r.width(), line), w.label, kText);
                p.setFont(font());
                y += line;
            }
            p.setPen(kText);
            p.drawText(QRect(r.left(), y, r.width(), r.bottom() - y + 1), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, w.text);
            break;
        }
    }
}

void CustomOverlay::addMenuItems(QMenu& menu, const QPoint&) {
    const QString id = spec_.id;
    CustomOverlays* owner = &owner_;
    menu.addAction(tr("Edit This Overlay..."), this, [owner, id] { owner->edit(id); });
    menu.addAction(tr("Fit to Its Widgets"), this, [owner, id] { owner->fit(id); });
    if (std::any_of(spec_.widgets.begin(), spec_.widgets.end(), [](const Widget& w) { return w.type == Type::Counter; }))
        menu.addAction(tr("Start Counting Again"), this, [this] {
            for (auto& c : counts_) c.n = 0, c.last = 0;
            update();
        });
    menu.addAction(tr("Copy Share Code"), this, [this] { QApplication::clipboard()->setText(widgets::shareCode(spec_)); });
    menu.addSeparator();
}

// ---- CustomOverlays ----

CustomOverlays::CustomOverlays(Engine& engine, Store& db, AlertCenter& alerts, QWidget* window)
    : QObject(window), engine_(engine), db_(db), alerts_(alerts), window_(window) {
    const auto list = widgets::loadAll(settings().value("CustomOverlays/List").toByteArray());
    const QStringList wereShown = settings().value("CustomOverlays/Shown").toStringList();  // (setAll saves)
    connect(&alerts.gear(), &Gear::changed, this, [this] { namedStale_ = huntStale_ = true; });  // your hunt, what you wear
    setAll(list);
    // Shown ones come back on the next start (not in screenshot runs).
    if (!std::getenv("EQB_SCREENSHOT"))
        for (const QString& id : wereShown) setShown(id, true);
}

CustomOverlays::~CustomOverlays() {
    for (auto* o : overlays_) delete o;
}

QList<widgets::Overlay> CustomOverlays::all() const {
    QList<widgets::Overlay> out;
    for (const auto* o : overlays_) out << o->spec();
    return out;
}

void CustomOverlays::setAll(const QList<widgets::Overlay>& list) {
    std::vector<CustomOverlay*> keep;
    for (const auto& spec : list) {
        auto it = std::find_if(overlays_.begin(), overlays_.end(), [&](CustomOverlay* o) { return o->spec().id == spec.id; });
        if (it != overlays_.end()) {
            (*it)->setSpec(spec);
            keep.push_back(*it);
            overlays_.erase(it);
        } else {
            auto* o = new CustomOverlay(spec, alerts_, *this);
            connect(o, &FloatingPanel::hidden, this, [this, id = spec.id] { setShown(id, false); });
            keep.push_back(o);
        }
    }
    for (auto* gone : overlays_) {  // deleted: where it sat goes too
        gone->hide();
        settings().remove("CustomOverlay-" + gone->spec().id);
        gone->deleteLater();
    }
    overlays_ = std::move(keep);
    save();
    refeed();
}

bool CustomOverlays::shown(const QString& id) const {
    for (const auto* o : overlays_)
        if (o->spec().id == id) return o->isVisible();
    return false;
}

void CustomOverlays::setShown(const QString& id, bool on) {
    for (auto* o : overlays_) {
        if (o->spec().id != id) continue;
        if (on && !o->isVisible()) {
            o->show();
            refeed();
        } else if (!on && o->isVisible()) {
            o->saveGeometry();
            o->hide();
        }
    }
    save();
}

void CustomOverlays::saveGeometry() {
    for (auto* o : overlays_)
        if (o->isVisible()) o->saveGeometry();
}

void CustomOverlays::closeAll() {
    save(false);  // the overlays themselves; which are shown was saved as you showed and hid them
    saveGeometry();
    for (auto* o : overlays_) o->hide();
    if (editor_) editor_->close();
}

void CustomOverlays::fit(const QString& id) {
    for (auto* o : overlays_)
        if (o->spec().id == id) {
            o->resize(o->width(), o->fitHeight());
            o->saveGeometry();
        }
}

void CustomOverlays::save(bool shownToo) {
    // Screenshot runs show the starters: not kept (run after run, they'd fill the list up to the limit).
    if (std::getenv("EQB_SCREENSHOT")) return;
    QSettings& cfg = settings();
    cfg.setValue("CustomOverlays/List", widgets::saveAll(all()));
    if (!shownToo) return;
    QStringList on;
    for (const auto* o : overlays_)
        if (o->isVisible()) on << o->spec().id;
    cfg.setValue("CustomOverlays/Shown", on);
}

void CustomOverlays::add(widgets::Overlay o, bool show) {
    auto list = all();
    if (list.size() >= widgets::kMaxOverlays) {
        QMessageBox::information(window_, tr("Custom overlays"), tr("That's the most custom overlays there can be (%1): delete one first.").arg(widgets::kMaxOverlays));
        return;
    }
    list << o;
    setAll(list);
    if (show) {
        setShown(o.id, true);
        fit(o.id);
    }
}

void CustomOverlays::fillMenu(QMenu* menu) {
    menu->clear();
    for (const auto* o : overlays_) {
        QAction* a = menu->addAction(o->spec().name);
        a->setCheckable(true);
        a->setChecked(o->isVisible());
        connect(a, &QAction::toggled, this, [this, id = o->spec().id](bool on) { setShown(id, on); });
    }
    if (!overlays_.empty()) menu->addSeparator();
    QMenu* starters = menu->addMenu(tr("&New Overlay"));
    for (const auto& s : widgets::starters()) {
        QStringList kinds;
        for (const auto& w : s.widgets) kinds << widgets::typeName(w.type).toLower();
        QAction* a = starters->addAction(s.name, this, [this, s] {
            widgets::Overlay o = s;
            o.id = widgets::newId();
            add(o, true);
        });
        a->setToolTip(kinds.join(", "));
    }
    starters->addSeparator();
    starters->addAction(tr("Empty"), this, [this] {
        add(widgets::Overlay{widgets::newId(), tr("My overlay"), {}}, false);
        edit(overlays_.back()->spec().id);
    });
    starters->addAction(tr("From a Share Code..."), this, [this] {
        const QString code = QInputDialog::getText(window_, tr("Add an overlay"), tr("Overlay share code (starts with COHO1:)"));
        if (code.trimmed().isEmpty()) return;
        QString err;
        auto o = widgets::fromShareCode(code, &err);
        if (!o) {
            QMessageBox::warning(window_, tr("Add an overlay"), err);
            return;
        }
        add(*o, true);
    });
    starters->setToolTipsVisible(true);
    menu->addAction(tr("&Edit Overlays..."), this, [this] { edit(); });
}

void CustomOverlays::edit(const QString& id) {
    if (!editor_) {
        editor_ = new OverlayEditor(*this, window_);
        editor_->setAttribute(Qt::WA_DeleteOnClose);
    }
    editor_->reload(id);
    editor_->show();
    editor_->raise();
    editor_->activateWindow();
}

void CustomOverlays::setExtraWidgets(const QList<Widget>& list) {
    extra_ = list;
    refeed();
}

void CustomOverlays::refeed() {
    if (haveLast_) update(last_, true);
}

void CustomOverlays::update(const Snapshot& s, bool dbChanged) {
    last_ = s;
    haveLast_ = true;
    std::vector<CustomOverlay*> visible;
    for (auto* o : overlays_)
        if (o->isVisible()) visible.push_back(o);
    // The counters read the log's new lines: start from now, not the history.
    std::vector<FeedItem> items;
    if (!feedStarted_) {
        feedSeq_ = engine_.feedSince(UINT64_MAX - 1, items, 1);
        items.clear();
        feedStarted_ = true;
    } else {
        feedSeq_ = engine_.feedSince(feedSeq_, items, 2000);
    }
    if (visible.empty() && extra_.isEmpty()) return;
    for (auto* o : visible) o->countLines(items);
    feed(s, dbChanged, visible);
}

void CustomOverlays::feed(const Snapshot& s, bool dbChanged, const std::vector<CustomOverlay*>& to) {
    bool level = false, loot = false, drops = false;
    QStringList hauls;
    std::array<bool, widgets::kTypes> wants{};
    const auto needs = [&](const QList<Widget>& list) {
        for (const auto& w : list) {
            level = level || wantsLevel(w);
            wants[static_cast<size_t>(w.type)] = true;
            loot = loot || w.type == Type::Loot;
            drops = drops || w.type == Type::Drops;
            if (const QString h = wantsHaul(w); !h.isEmpty() && !hauls.contains(h)) hauls << h;
        }
    };
    for (auto* o : to) needs(o->spec().widgets);
    needs(extra_);
    data_.snap = s;
    data_.live = static_cast<bool>(s.active);
    data_.fight = s.active ? s.active : (s.recent.empty() ? nullptr : s.recent.front());
    const int64_t logId = s.status.logId;
    // The whole log's experience is read: when something's been saved, at most every 10 seconds.
    if (level && logId && (logId != levelLog_ || (dbChanged && s.session.lastTs - levelBuiltAt_ >= 10) || !data_.level)) {
        levelLog_ = logId;
        levelBuiltAt_ = s.session.lastTs;
        data_.level = levelStats(db_.levelInput(logId), s.session.lastTs).now;
    }
    if (loot && logId && (dbChanged || data_.loot.empty())) data_.loot = db_.loot(logId, "", 10);
    if (logId != haulLog_) data_.haul.clear();
    haulLog_ = logId;
    for (const QString& mode : hauls) {
        // This session (none yet: nothing to count), or since midnight here.
        const int64_t since = mode == "today" ? QDate::currentDate().startOfDay().toSecsSinceEpoch() : s.session.start;
        if (!logId || since <= 0) {
            data_.haul.erase(mode);
            continue;
        }
        auto it = data_.haul.find(mode);
        if (it != data_.haul.end() && it->second.since == since && !dbChanged) continue;
        WidgetData::Haul h;
        h.since = since;
        h.coin = db_.coinBySource(logId, since);
        for (const auto& [src, cp] : h.coin) h.copper += cp;
        h.motes = db_.lootCounts(logId, since, "Mote of %Potential");
        for (auto& f : db_.lootCounts(logId, since, "Fragment of %Potential")) h.motes.push_back(std::move(f));
        data_.haul[mode] = std::move(h);
    }
    if (drops) {
        // Your target: the fight's main mob (the most damage done to it), unless you've considered
        // another since the fight's last blow - the log never says what you have targeted.
        std::string mob;
        int64_t fightTs = 0;
        bool considered = false;
        if (data_.fight) {
            const TargetStat* top = nullptr;
            for (const auto& t : data_.fight->targets)
                if (!top || t.damage > top->damage) top = &t;
            if (top) mob = top->name, fightTs = data_.fight->end;
        }
        if (const auto con = engine_.lastConsider(); con && (mob.empty() || con->second.ts > fightTs)) {
            mob = con->first;
            considered = true;
        }
        if (mob != data_.target || logId != targetLog_ || dbChanged) {
            data_.target = mob;
            targetLog_ = logId;
            data_.targetKills = logId && !mob.empty() ? db_.killsOf(logId, mob) : 0;
            data_.drops.clear();
            const Gear& gear = alerts_.gear();
            for (auto& d : mobDrops(db_, knowledge(), logId, mob)) {
                WidgetData::Drop row;
                row.hunt = gear.huntEntry(d.item) != nullptr;
                row.upgrade = gear.beatsWorn(d.item);
                row.d = std::move(d);
                data_.drops.push_back(std::move(row));
            }
        }
        data_.targetConsidered = considered;
    }
    const auto wanted = [&](Type t) { return wants[static_cast<size_t>(t)]; };
    const std::string& zone = s.session.zone;
    const bool moved = dbChanged || logId != zoneLog_;
    zoneLog_ = logId;
    if (wanted(Type::Death) && moved) data_.death = logId ? db_.lastDeath(logId) : std::nullopt;
    if (wanted(Type::Named) && (dbChanged || namedStale_ || zone != namedZone_ || logId != namedLog_)) feedNamed(zone, logId);
    if (wanted(Type::Crawl) && crawl_) data_.crawl = crawl_->here();
    if (const int64_t now = QDateTime::currentSecsSinceEpoch(); wanted(Type::Raids) && (moved || !data_.week || now >= data_.weekReset || now - weekAt_ >= 60)) {
        std::vector<raids::Kill> kills;
        std::vector<raids::TaskEvent> tasks;
        if (logId) {
            auto ev = db_.raidEvents(logId);
            for (auto& k : ev.kills) kills.push_back({k.ts, std::move(k.zone), std::move(k.mob)});
            for (auto& t : ev.tasks) tasks.push_back({t.ts, std::move(t.task), std::move(t.event)});
        }
        const int64_t start = RaidsPage::weekStart(now);
        data_.week = raids::week(kills, tasks, start);
        // The next Tuesday's: a clock change in between moves it by an hour.
        data_.weekReset = RaidsPage::weekStart(start + 8 * 86400);
        weekAt_ = now;
    }
    if (wanted(Type::Hunt) && (huntStale_ || zone != huntZone_)) feedHunt(zone);
    if (wanted(Type::Factions) && (moved || s.session.start != factionsFrom_)) {
        factionsFrom_ = s.session.start;
        data_.factions = logId && s.session.start ? db_.factions(logId, s.session.start) : std::vector<Store::FactionRow>{};
        std::erase_if(data_.factions, [](const Store::FactionRow& f) { return f.sinceHits == 0; });
        std::stable_sort(data_.factions.begin(), data_.factions.end(),
                         [](const Store::FactionRow& a, const Store::FactionRow& b) { return std::abs(a.sinceNet) > std::abs(b.sinceNet); });
    }
    if (wanted(Type::Map)) {
        if (zone != mapZone_) {
            mapZone_ = zone;
            data_.map = zone.empty() || !zoneMap ? nullptr : zoneMap(zone, s.status.path);
        }
        data_.you.reset();
        if (const auto& l = s.session.loc; l.ts && l.zone == zone)  // a /loc of "Y, X, Z" is drawn at (-X, -Y)
            data_.you = ZoneYou{static_cast<float>(-l.x), static_cast<float>(-l.y), static_cast<float>(l.z), l.ts};
    }
    for (auto* o : to) o->setData(&data_);
}

void CustomOverlays::feedNamed(const std::string& zone, int64_t logId) {
    const Gear& gear = alerts_.gear();
    auto& list = data_.named;
    if (namedStale_ || zone != namedZone_) {  // who they are, and whether you want what they drop
        list.clear();
        if (!zone.empty() && knowledge().isOpen())
            for (const int64_t id : knowledge().zonesFor(zone))
                for (const auto& m : knowledge().mobsIn(id)) {
                    if (!m.rare || std::any_of(list.begin(), list.end(), [&](const auto& x) { return x.name == m.name; })) continue;
                    WidgetData::NamedMob n;
                    n.name = m.name;
                    n.level = m.level;
                    for (const auto& item : knowledge().dropsOf(m.name)) {
                        n.hunt = n.hunt || (gear.huntEntry(item) && !gear.owned(item));
                        n.upgrade = n.upgrade || gear.beatsWorn(item);
                    }
                    list.push_back(std::move(n));
                }
    }
    namedZone_ = zone;
    namedLog_ = logId;
    namedStale_ = false;
    const std::string key = Knowledge::zoneKey(zone);
    std::unordered_map<std::string, WidgetData::NamedMob*> byName;
    for (auto& n : list) n.kills = n.last = n.died = n.back = 0, byName[Knowledge::normalize(n.name)] = &n;
    if (logId && !list.empty())
        for (const auto& k : db_.killsByZone(logId)) {
            const auto it = byName.find(Knowledge::normalize(k.mob));
            if (it == byName.end() || Knowledge::zoneKey(k.zone) != key) continue;
            it->second->kills += k.kills;
            it->second->last = std::max(it->second->last, k.last);
            if (k.zone == zone) it->second->died = k.last;  // (another instance has its own)
        }
    const int64_t now = QDateTime::currentSecsSinceEpoch();
    for (auto& n : list)
        if (n.died)
            if (const auto r = gear.respawnFor(n.name, zone)) n.back = n.died + r->secs;
    // Back soon first, then what drops something you want, then the ones you've killed most.
    std::stable_sort(list.begin(), list.end(), [now](const auto& a, const auto& b) {
        const bool at = a.back > now, bt = b.back > now;
        if (at != bt) return at;
        if (at) return a.back < b.back;
        const int aw = a.hunt ? 2 : a.upgrade, bw = b.hunt ? 2 : b.upgrade;
        return aw != bw ? aw > bw : a.kills > b.kills;
    });
}

void CustomOverlays::feedHunt(const std::string& zone) {
    huntZone_ = zone;
    huntStale_ = false;
    const Gear& gear = alerts_.gear();
    const auto here = gear.huntIn(zone);
    data_.hunt.clear();
    for (const auto& h : gear.hunt()) {
        if (gear.owned(h.item)) continue;
        WidgetData::Hunted x;
        x.item = h.item;
        const auto at = std::find_if(here.begin(), here.end(), [&](const auto& p) { return p.first == h.item; });
        if (at != here.end()) x.here = true, x.from = at->second;
        else if (const auto from = gear.sourcesOf(h.item); !from.empty()) {
            const auto& f = from.front();
            x.from = !f.quest.empty() ? f.quest : !f.craft.empty() ? f.craft : f.mob.empty() ? f.zone : f.mob + ", " + f.zone;
        }
        data_.hunt.push_back(std::move(x));
    }
    std::stable_partition(data_.hunt.begin(), data_.hunt.end(), [](const auto& x) { return x.here; });
}

CustomOverlay* CustomOverlays::showForTest(const widgets::Overlay& spec, QSize size) {
    setAll(all() << spec);  // (not add(): past the most there can be, that asks, and no one's there to answer)
    CustomOverlay* o = overlays_.back();
    o->resize(size);
    if (haveLast_) feed(last_, true, {o});
    return o;
}

}  // namespace eqb::ui
