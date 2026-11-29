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
const QColor kGood(90, 140, 230), kBad(220, 60, 61), kCool(150, 156, 168);

// "115m", "56m", "4:05", "0:17" - minutes once it's long, minutes and seconds when it matters.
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

QString left(qint64 ms) {
    const qint64 s = std::max<qint64>(0, (ms + 999) / 1000);
    if (s >= 600) return QString("%1m").arg((s + 59) / 60);
    return QString("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
}
}  // namespace

BuffsOverlay::BuffsOverlay(AlertCenter& alerts)
    : FloatingPanel("BuffsOverlay", tr("EQ Legends Buddy - Buffs"), QSize(420, 170), QPoint(80, 40)), alerts_(alerts) {
    QSettings& cfg = settings();
    size_ = std::clamp(cfg.value("BuffsOverlay/TileSize", 46).toInt(), 28, 80);
    names_ = cfg.value("BuffsOverlay/Names", true).toBool();
    cooldowns_ = cfg.value("BuffsOverlay/Cooldowns", true).toBool();
    setHeader(tr("Buffs"), QString(), false);
    clock_.setInterval(1000);
    connect(&clock_, &QTimer::timeout, this, [this] { update(); });
    clock_.start();
    connect(&alerts_, &AlertCenter::buffsChanged, this, [this] { update(); });
    connect(&alerts_, &AlertCenter::countdownsChanged, this, [this] { update(); });
}

std::vector<BuffsOverlay::Tile> BuffsOverlay::tiles() const {
    std::vector<Tile> good, bad, cool;
    for (const auto& b : alerts_.buffs()) (b.bad ? bad : good).push_back({b.spell, b.end, b.bad ? 1 : 0, b.candidates});
    if (cooldowns_)
        for (const auto& c : alerts_.countdowns())
            if (c.ring && !c.done) cool.push_back({c.spell, c.end, 2, {}});
    // Soonest to run out first; "until it fades" last.
    auto order = [](const Tile& a, const Tile& b) {
        if ((a.end == 0) != (b.end == 0)) return b.end == 0;
        return a.end < b.end;
    };
    std::sort(good.begin(), good.end(), order);
    std::sort(bad.begin(), bad.end(), order);
    std::sort(cool.begin(), cool.end(), order);
    std::vector<Tile> out = good;
    out.insert(out.end(), bad.begin(), bad.end());
    out.insert(out.end(), cool.begin(), cool.end());
    return out;
}

void BuffsOverlay::paintEvent(QPaintEvent* e) {
    FloatingPanel::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    tips_.clear();
    const auto ts = tiles();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    int good = 0, bad = 0;
    for (const auto& t : ts) (t.kind == 1 ? bad : good) += t.kind != 2;
    setHeader(tr("Buffs"), ts.empty() ? QString() : bad ? tr("%1 up · %2 bad").arg(good).arg(bad) : tr("%1 up").arg(good), false);
    const int gap = 4, left0 = 8, right = width() - 8;
    int x = left0, y = headerHeight() + 6, prevKind = ts.empty() ? 0 : ts.front().kind;
    if (ts.empty()) {
        p.setPen(QColor(150, 156, 168));
        p.drawText(QRect(left0, y, right - left0, height() - y - 6), Qt::AlignLeft | Qt::TextWordWrap,
                   tr("Spells on you show up here as they land - yours and anyone's - with the time they have left."));
        return;
    }
    QFont nameFont = font();
    nameFont.setPixelSize(std::max(8, size_ / 5));
    QFont timeFont = font();
    timeFont.setPixelSize(std::max(10, size_ * 2 / 5));
    timeFont.setBold(true);
    for (const auto& t : ts) {
        if (t.kind != prevKind && x > left0) {  // each group starts its own row
            x = left0;
            y += size_ + gap;
        }
        prevKind = t.kind;
        if (x + size_ > right) {
            x = left0;
            y += size_ + gap;
        }
        if (y + size_ > height() - 4) break;
        const QRect r(x, y, size_, size_);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(r), 4, 4);
        p.save();
        p.setClipPath(clip);
        p.drawPixmap(r, abilityIcon(t.candidates.isEmpty() ? t.name : t.candidates.front()));
        // Darken the edges so the text reads on any icon.
        QLinearGradient shade(r.topLeft(), r.bottomLeft());
        shade.setColorAt(0, QColor(0, 0, 0, names_ ? 150 : 0));
        shade.setColorAt(0.45, QColor(0, 0, 0, 0));
        shade.setColorAt(0.6, QColor(0, 0, 0, 0));
        shade.setColorAt(1, QColor(0, 0, 0, 170));
        p.fillRect(r, shade);
        p.restore();
        const QColor edge = t.kind == 1 ? kBad : t.kind == 2 ? kCool : kGood;
        const bool soon = t.end > 0 && t.end - now < 30000;  // the last half minute: brighter
        p.setPen(QPen(soon ? edge.lighter(150) : edge, soon ? 2.2 : 1.4));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(r).adjusted(0.7, 0.7, -0.7, -0.7), 4, 4);
        if (names_) {
            p.setFont(nameFont);
            const QFontMetrics nfm(nameFont);
            int ny = r.top() + 1;
            for (const QString& line : twoLines(t.name, nfm, size_ - 4)) {
                const QRect lr(r.left() + 1, ny, size_ - 2, nfm.height());
                p.setPen(QColor(0, 0, 0, 220));
                p.drawText(lr.translated(1, 1), Qt::AlignHCenter | Qt::AlignTop, line);
                p.setPen(Qt::white);
                p.drawText(lr, Qt::AlignHCenter | Qt::AlignTop, line);
                ny += nfm.height() - 1;
            }
        }
        p.setFont(timeFont);
        const QString tl = t.end > 0 ? left(t.end - now) : !t.candidates.isEmpty() ? QStringLiteral("?") : QString::fromUtf8("∞");
        const QRect tr_ = r.adjusted(0, size_ / 2, 0, -1);
        p.setPen(QColor(0, 0, 0, 200));
        p.drawText(tr_.translated(1, 1), Qt::AlignHCenter | Qt::AlignBottom, tl);
        p.setPen(t.kind == 2 ? QColor(210, 214, 222) : Qt::white);
        p.drawText(tr_, Qt::AlignHCenter | Qt::AlignBottom, tl);
        const QString kind = t.kind == 1 ? tr("detrimental") : t.kind == 2 ? tr("cooldown") : tr("beneficial");
        QString tip = t.end > 0 ? tr("%1 (%2) - %3 left").arg(t.name, kind, left(t.end - now)) : tr("%1 (%2) - until it fades").arg(t.name, kind);
        if (t.candidates.size() > 1)
            tip = tr("One of %1 spells that land with the same message (%2): the log doesn't say which, so not how long it lasts. "
                     "It goes when one of their fade messages shows up.")
                      .arg(t.candidates.size())
                      .arg(QStringList(t.candidates.mid(0, 6)).join(", ") + (t.candidates.size() > 6 ? ", ..." : ""));
        tips_.push_back({r, tip});
        x += size_ + gap;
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

void BuffsOverlay::addMenuItems(QMenu& menu, const QPoint&) {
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
    QAction* c = menu.addAction(tr("Show ability cooldowns"));
    c->setCheckable(true);
    c->setChecked(cooldowns_);
    connect(c, &QAction::toggled, this, [this](bool on) {
        cooldowns_ = on;
        settings().setValue("BuffsOverlay/Cooldowns", on);
    });
    menu.addSeparator();
}

void BuffsOverlay::menuDone() { update(); }

}  // namespace eqb::ui
