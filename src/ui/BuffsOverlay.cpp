#include "ui/BuffsOverlay.h"

#include <QDateTime>
#include <QHelpEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>

#include <algorithm>

#include "ui/Util.h"

namespace eqb::ui {

namespace {
const QColor kGood(90, 140, 230), kBad(220, 60, 61), kDown(150, 156, 168);
const QColor kAmber(255, 196, 90), kRed(255, 90, 80);
constexpr qint64 kDoneMs = 3000;  // a tile that just went stays this long, greyed

// A name in up to two lines that fit `w`, broken between words, the end elided if it still won't fit.
QStringList twoLines(const QString& name, const QFontMetrics& fm, int w) {
    const QStringList words = name.split(' ', Qt::SkipEmptyParts);
    QString first;
    int i = 0;
    for (; i < words.size(); ++i) {
        const QString tryLine = first.isEmpty() ? words[i] : first + ' ' + words[i];
        if (fm.horizontalAdvance(tryLine) > w && !first.isEmpty()) break;
        first = tryLine;
    }
    QStringList out{fm.elidedText(first, Qt::ElideRight, w)};
    if (i < words.size()) out << fm.elidedText(QStringList(words.mid(i)).join(' '), Qt::ElideRight, w);
    return out;
}

// "115m", "56m", "4:05", "0:17" - minutes once it's long, minutes and seconds when it matters.
QString left(qint64 ms) {
    const qint64 s = std::max<qint64>(0, (ms + 999) / 1000);
    if (s >= 600) return QString("%1m").arg(s / 60);  // whole minutes left, as the game shows them
    return QString("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
}

// The time's colour: white, then amber to red over the last minute.
QColor timeColour(qint64 msLeft) {
    if (msLeft >= 60000) return Qt::white;
    const double f = std::clamp(1.0 - static_cast<double>(msLeft) / 60000.0, 0.0, 1.0);
    return QColor::fromRgbF(kAmber.redF() + (kRed.redF() - kAmber.redF()) * f, kAmber.greenF() + (kRed.greenF() - kAmber.greenF()) * f,
                            kAmber.blueF() + (kRed.blueF() - kAmber.blueF()) * f);
}
}  // namespace

BuffsOverlay::BuffsOverlay(AlertCenter& alerts)
    : FloatingPanel("BuffsOverlay", tr("Cohort - Buffs"), QSize(420, 170), QPoint(80, 40)), alerts_(alerts) {
    QSettings& cfg = settings();
    size_ = std::clamp(cfg.value("BuffsOverlay/TileSize", 46).toInt(), 28, 80);
    names_ = cfg.value("BuffsOverlay/Names", true).toBool();
    others_ = cfg.value("BuffsOverlay/Others", true).toBool();
    setHeader(tr("Buffs"), QString(), false);
    clock_.setInterval(1000);
    connect(&clock_, &QTimer::timeout, this, [this] { update(); });
    clock_.start();
    connect(&alerts_, &AlertCenter::buffsChanged, this, [this] {
        noteGone();
        update();
    });
    connect(&alerts_, &AlertCenter::countdownsChanged, this, [this] { update(); });
}

std::vector<BuffsOverlay::Tile> BuffsOverlay::tiles() const {
    std::vector<Tile> good, bad;  // what's on you: ability cooldowns are the alerts overlay's
    for (const auto& b : alerts_.buffs()) {
        Tile t;
        t.name = b.spell;
        t.start = b.start;
        t.end = b.end;
        t.kind = b.bad ? Bad : Good;
        t.bad = b.bad;
        t.mine = b.mine;
        t.candidates = b.candidates;
        t.sharedBy = b.sharedBy;
        t.line = b.line;
        t.choices = b.choices;
        (b.bad ? bad : good).push_back(t);
    }
    // Soonest to run out first; "until it fades" last.
    auto order = [](const Tile& a, const Tile& b) {
        if ((a.end == 0) != (b.end == 0)) return b.end == 0;
        return a.end < b.end;
    };
    std::sort(good.begin(), good.end(), order);
    std::sort(bad.begin(), bad.end(), order);
    std::vector<Tile> out = good;
    for (const QString& k : alerts_.missingKept()) {  // kept up, and not on you: waiting, greyed
        Tile t;
        t.name = k;
        t.kind = Down;
        out.push_back(t);
    }
    out.insert(out.end(), bad.begin(), bad.end());
    return out;
}

void BuffsOverlay::noteGone() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    std::vector<Tile> current;
    for (const Tile& t : tiles())
        if (t.kind == Good || t.kind == Bad) current.push_back(t);
    for (const Tile& was : shown_) {
        // Still up, or replaced by another rank of it, or settled into the spell it was: not gone.
        const bool still = std::any_of(current.begin(), current.end(), [&](const Tile& t) {
            return t.name == was.name || AlertCenter::baseName(t.name) == AlertCenter::baseName(was.name) ||
                   (!was.line.isEmpty() && t.line == was.line);
        });
        if (still) continue;
        Tile done = was;
        done.kind = Done;
        gone_.push_back({done, now + kDoneMs});
    }
    shown_ = current;
    gone_.erase(std::remove_if(gone_.begin(), gone_.end(), [&](const auto& g) { return g.second < now; }), gone_.end());
    if (gone_.size() > 24) gone_.erase(gone_.begin(), gone_.begin() + static_cast<long>(gone_.size() - 24));  // (you died)
}

void BuffsOverlay::paintTile(QPainter& p, const QRect& r, const Tile& t, qint64 now, bool small) {
    QPainterPath clip;
    clip.addRoundedRect(QRectF(r), 4, 4);
    const bool greyed = t.kind == Down || t.kind == Done;
    p.save();
    p.setClipPath(clip);
    QPixmap icon = abilityIcon(t.candidates.isEmpty() ? t.name : t.candidates.front());
    p.setOpacity(greyed ? 0.35 : 1.0);
    p.drawPixmap(r, icon);
    p.setOpacity(1.0);
    // Run down: a shade drawing down over the icon as the time goes.
    if (!greyed && t.end > 0 && t.start > 0 && t.end > t.start) {
        const double gone = std::clamp(static_cast<double>(now - t.start) / static_cast<double>(t.end - t.start), 0.0, 1.0);
        p.fillRect(QRectF(r.left(), r.top(), r.width(), r.height() * gone), QColor(0, 0, 0, 110));
    }
    // Darken the edges so the text reads on any icon.
    QLinearGradient shade(r.topLeft(), r.bottomLeft());
    shade.setColorAt(0, QColor(0, 0, 0, names_ && !small ? 150 : 0));
    shade.setColorAt(0.45, QColor(0, 0, 0, 0));
    shade.setColorAt(0.6, QColor(0, 0, 0, 0));
    shade.setColorAt(1, QColor(0, 0, 0, 170));
    p.fillRect(r, shade);
    p.restore();
    const QColor edge = t.kind == Bad || (t.kind == Done && t.bad) ? kBad : t.kind == Good ? kGood : kDown;
    const bool soon = t.kind == Good && t.end > now && t.end - now < 30000;  // the last half minute: brighter
    QPen pen(soon ? edge.lighter(150) : edge, soon ? 2.2 : 1.4);
    if (t.kind == Down) pen.setStyle(Qt::DashLine);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(r).adjusted(0.7, 0.7, -0.7, -0.7), 4, 4);
    if (names_ && !small) {
        QFont nameFont = font();
        nameFont.setPixelSize(std::max(8, r.width() / 5));
        p.setFont(nameFont);
        const QFontMetrics nfm(nameFont);
        int ny = r.top() + 1;
        for (const QString& line : twoLines(t.name, nfm, r.width() - 4)) {
            const QRect lr(r.left() + 1, ny, r.width() - 2, nfm.height());
            p.setPen(QColor(0, 0, 0, 220));
            p.drawText(lr.translated(1, 1), Qt::AlignHCenter | Qt::AlignTop, line);
            p.setPen(greyed ? QColor(200, 204, 212) : Qt::white);
            p.drawText(lr, Qt::AlignHCenter | Qt::AlignTop, line);
            ny += nfm.height() - 1;
        }
    }
    QFont timeFont = font();
    timeFont.setPixelSize(std::max(small ? 9 : 10, r.width() * 2 / 5));
    timeFont.setBold(true);
    p.setFont(timeFont);
    QString tl;
    QColor tc = Qt::white;
    if (t.kind == Down) tl = tr("down"), tc = QColor(240, 130, 120);
    else if (t.kind == Done) tl = tr("done"), tc = QColor(190, 194, 202);
    else if (t.mine && t.end > 0 && t.end < now) tl = QStringLiteral("?"), tc = kAmber;  // longer than learned: on till it fades
    else if (t.end > 0) tl = left(t.end - now), tc = t.kind == Good ? timeColour(t.end - now) : Qt::white;
    else tl = !t.candidates.isEmpty() ? QStringLiteral("?") : QString::fromUtf8("∞");
    if (t.kind == Down || t.kind == Done) {
        QFont f = timeFont;
        f.setPixelSize(std::max(8, r.width() / 4));
        p.setFont(f);
    }
    const QRect tr_ = r.adjusted(0, r.height() / 2, 0, -1);
    p.setPen(QColor(0, 0, 0, 200));
    p.drawText(tr_.translated(1, 1), Qt::AlignHCenter | Qt::AlignBottom, tl);
    p.setPen(tc);
    p.drawText(tr_, Qt::AlignHCenter | Qt::AlignBottom, tl);
}

void BuffsOverlay::paintEvent(QPaintEvent* e) {
    FloatingPanel::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    tips_.clear();
    hits_.clear();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    gone_.erase(std::remove_if(gone_.begin(), gone_.end(), [&](const auto& g) { return g.second < now; }), gone_.end());
    std::vector<Tile> ts = tiles();
    // The ones that just went, in their row: the good ones after the good, the bad after the bad.
    for (const auto& [g, until] : gone_) {
        if (std::any_of(ts.begin(), ts.end(), [&](const Tile& t) { return t.name == g.name; })) continue;  // back already
        auto firstBad = std::find_if(ts.begin(), ts.end(), [](const Tile& t) { return t.kind == Bad || (t.kind == Done && t.bad); });
        ts.insert(g.bad ? ts.end() : firstBad, g);
    }
    int good = 0, bad = 0, down = 0;
    for (const auto& t : ts) good += t.kind == Good, bad += t.kind == Bad, down += t.kind == Down;
    QString head = good || bad ? (bad ? tr("%1 up · %2 bad").arg(good).arg(bad) : tr("%1 up").arg(good)) : QString();
    if (down) head += (head.isEmpty() ? QString() : QStringLiteral(" · ")) + tr("%1 down").arg(down);
    setHeader(tr("Buffs"), head, false);
    const int gap = 4, left0 = 8, right = width() - 8;
    int x = left0, y = headerHeight() + 6;
    const auto allies = others_ ? alerts_.allyBuffs() : std::vector<AlertCenter::AllyBuff>{};
    if (ts.empty() && allies.empty()) {
        p.setPen(QColor(150, 156, 168));
        p.drawText(QRect(left0, y, right - left0, height() - y - 6), Qt::AlignLeft | Qt::TextWordWrap,
                   tr("Spells on you show up here as they land - yours and anyone's - with the time they have left. Right-click "
                      "one to keep it up: it waits here greyed when it's down."));
        return;
    }
    auto row = [](const Tile& t) { return t.kind == Bad || (t.kind == Done && t.bad) ? 1 : 0; };
    int prevRow = ts.empty() ? 0 : row(ts.front());
    for (const auto& t : ts) {
        if (row(t) != prevRow && x > left0) {  // each group starts its own row
            x = left0;
            y += size_ + gap;
        }
        prevRow = row(t);
        if (x + size_ > right) {
            x = left0;
            y += size_ + gap;
        }
        if (y + size_ > height() - 4) break;
        const QRect r(x, y, size_, size_);
        paintTile(p, r, t, now, false);
        const QString kind = t.bad ? tr("detrimental") : tr("beneficial");
        QString tip;
        if (t.kind == Down) tip = tr("%1 - you keep it up, and it's down. Right-click to stop keeping it up.").arg(t.name);
        else if (t.kind == Done) tip = tr("%1 - just ended").arg(t.name);
        else if (t.mine && t.end > 0 && t.end < now)
            tip = tr("%1 - lasting longer than Cohort has seen it last (an AA or a focus?): it shows until it fades, and its new "
                     "length is learned then")
                      .arg(t.name);
        else tip = t.end > 0 ? tr("%1 (%2) - %3 left").arg(t.name, kind, left(t.end - now)) : tr("%1 (%2) - until it fades").arg(t.name, kind);
        if (t.kind != Down && alerts_.keptUp(t.name)) tip += "\n" + tr("You keep this one up.");
        if (t.sharedBy > 1)
            tip += tr("\nProbably: %1 spells land with this message; this is the one your classes cast at your level. "
                      "Right-click to say which it is.")
                       .arg(t.sharedBy);
        if (t.candidates.size() > 1)
            tip = tr("One of %1 spells that land with the same message (%2): the log doesn't say which, so not how long it lasts. "
                     "It goes when one of their fade messages shows up. Right-click to say which it is.")
                      .arg(t.candidates.size())
                      .arg(QStringList(t.candidates.mid(0, 6)).join(", ") + (t.candidates.size() > 6 ? ", ..." : ""));
        tips_.push_back({r, tip});
        hits_.push_back({r, t});
        x += size_ + gap;
    }
    // Yours on others: a line per who, small tiles.
    if (allies.empty()) return;
    y += (ts.empty() ? 0 : size_ + gap + 2);
    const int small = std::max(24, size_ * 2 / 3);
    QFont label = font();
    label.setPixelSize(std::max(9, size_ / 4));
    const QFontMetrics lfm(label);
    if (y + lfm.height() + 2 + small > height() - 4) return;  // not even one line of them fits
    p.setFont(label);
    p.setPen(QColor(150, 156, 168));
    p.drawText(QRect(left0, y, right - left0, lfm.height()), Qt::AlignLeft | Qt::AlignVCenter, tr("ON OTHERS"));
    y += lfm.height() + 2;
    QString who;
    for (const auto& a : allies) {
        if (a.target != who) {  // each one starts a line, their name first
            who = a.target;
            x = left0;
            if (y + small > height() - 4) return;
            if (who != allies.front().target) y += small + gap;
            if (y + small > height() - 4) return;
            p.setFont(label);
            p.setPen(QColor(200, 204, 212));
            const int nameW = std::min(110, lfm.horizontalAdvance(who) + 8);
            p.drawText(QRect(x, y, nameW, small), Qt::AlignLeft | Qt::AlignVCenter, lfm.elidedText(who, Qt::ElideRight, nameW - 4));
            x += nameW;
        }
        if (x + small > right) continue;
        Tile t;
        t.name = a.spell;
        t.start = a.start;
        t.end = a.end;
        const QRect r(x, y, small, small);
        paintTile(p, r, t, now, true);
        tips_.push_back({r, tr("%1 on %2 - %3 left").arg(a.spell, a.target, left(a.end - now))});
        x += small + gap;
    }
}

bool BuffsOverlay::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip) {
        const auto* he = static_cast<QHelpEvent*>(e);
        for (const auto& [r, tip] : tips_)
            if (r.contains(he->pos())) {
                QToolTip::showText(he->globalPos(), tip, this);
                return true;
            }
        QToolTip::hideText();
        return true;
    }
    return FloatingPanel::event(e);
}

void BuffsOverlay::addMenuItems(QMenu& menu, const QPoint& local) {
    // The tile under the click: keep it up; or say which spell it was.
    for (const auto& [r, t] : hits_) {
        if (!r.contains(local)) continue;
        if (t.candidates.isEmpty() && t.kind != Done) {
            const QString base = AlertCenter::baseName(t.name);
            QAction* keep = menu.addAction(tr("Keep %1 up").arg(base));
            keep->setCheckable(true);
            keep->setChecked(alerts_.keptUp(t.name));
            keep->setToolTip(tr("Show it greyed here when it's down; warn before it ends, and when it drops"));
            connect(keep, &QAction::toggled, this, [this, name = t.name](bool on) { alerts_.setKeptUp(name, on); });
        }
        const QStringList choices = !t.choices.isEmpty() ? t.choices : t.candidates;
        if (!t.line.isEmpty() && choices.size() > 1) {
            QMenu* which = menu.addMenu(tr("Which spell is this?"));
            for (const QString& c : choices) {
                QAction* a = which->addAction(c, this, [this, line = t.line, c] { alerts_.resolveLanding(line, c); });
                a->setCheckable(true);
                a->setChecked(AlertCenter::baseName(c) == AlertCenter::baseName(t.name) && t.candidates.isEmpty());
            }
        }
        menu.addSeparator();
        break;
    }
    QMenu* warn = menu.addMenu(tr("Warn before a kept buff ends"));
    for (auto [label, secs] : {std::pair{tr("Off"), 0}, {tr("15 seconds"), 15}, {tr("30 seconds"), 30}, {tr("1 minute"), 60}}) {
        QAction* a = warn->addAction(label);
        a->setCheckable(true);
        a->setChecked(alerts_.warnSecs() == secs);
        connect(a, &QAction::triggered, this, [this, s = secs] { alerts_.setWarnSecs(s); });
    }
    QMenu* size = menu.addMenu(tr("Tile size"));
    for (auto [label, px] : {std::pair{tr("Small"), 34}, {tr("Medium"), 46}, {tr("Large"), 60}}) {
        QAction* a = size->addAction(label);
        a->setCheckable(true);
        a->setChecked(size_ == px);
        connect(a, &QAction::triggered, this, [this, tile = px] {
            size_ = tile;
            settings().setValue("BuffsOverlay/TileSize", tile);
        });
    }
    QAction* n = menu.addAction(tr("Show names"));
    n->setCheckable(true);
    n->setChecked(names_);
    connect(n, &QAction::toggled, this, [this](bool on) {
        names_ = on;
        settings().setValue("BuffsOverlay/Names", on);
    });
    QAction* o = menu.addAction(tr("Show your buffs on others"));
    o->setCheckable(true);
    o->setChecked(others_);
    connect(o, &QAction::toggled, this, [this](bool on) {
        others_ = on;
        settings().setValue("BuffsOverlay/Others", on);
    });
    menu.addSeparator();
}

void BuffsOverlay::menuDone() { update(); }

}  // namespace eqb::ui
