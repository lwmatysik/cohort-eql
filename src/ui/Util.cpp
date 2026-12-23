#include "ui/Util.h"

#include "ui/Charts.h"

#include "core/Knowledge.h"

#include <QApplication>
#include <QStyleOption>
#include <QProxyStyle>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QPainter>
#include <QGuiApplication>
#include <QHeaderView>
#include <QPalette>
#include <QSplitter>
#include <QSplitterHandle>
#include <QStandardPaths>
#include <QStyle>
#include <QStyleHints>
#include <QTableView>
#include <QTimer>

#include <cmath>
#include <memory>
#include <unordered_map>

namespace eqb::ui {

QString compact(double v) {
    double a = std::fabs(v);
    if (a >= 1e9) return QString::number(v / 1e9, 'f', 2) + "B";
    if (a >= 1e6) return QString::number(v / 1e6, 'f', 2) + "M";
    if (a >= 1e4) return QString::number(v / 1e3, 'f', 1) + "k";
    if (a >= 100 || a == std::floor(a)) return QString::number(v, 'f', 0);
    return QString::number(v, 'f', 1);
}

QString grouped(int64_t v) {
    QString digits = QString::number(v < 0 ? -v : v);
    QString out;
    const qsizetype n = digits.size();
    for (qsizetype i = 0; i < n; ++i) {
        if (i && (n - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return v < 0 ? "-" + out : out;
}

QString duration(int64_t s) {
    if (s < 0) s = 0;
    if (s >= 3600)
        return QString("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
    return QString("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
}

QString clockTime(int64_t ts) { return ts ? QDateTime::fromSecsSinceEpoch(ts).toString("HH:mm:ss") : QString(); }
QString dateTime(int64_t ts) { return ts ? QDateTime::fromSecsSinceEpoch(ts).toString("MMM dd HH:mm") : QString(); }

QString coin(int64_t c) {
    if (c <= 0) return "0";
    int64_t p = c / 1000, g = c / 100 % 10, s = c / 10 % 10, cp = c % 10;
    QStringList parts;
    if (p) parts << grouped(p) + "p";
    if (g) parts << QString::number(g) + "g";
    if (s) parts << QString::number(s) + "s";
    if (cp) parts << QString::number(cp) + "c";
    return parts.join(' ');
}

QString percent(double pct, int decimals) { return QString::number(pct, 'f', decimals) + "%"; }

QColor actorColour(std::string_view name, bool you, bool /*dark*/) {
    if (you) return colours::you();
    // Hash the name onto the fixed categorical order, so a player keeps their colour between fights.
    uint32_t h = 2166136261u;
    for (char c : name) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
    return colours::categorical(static_cast<int>(h % 6));
}

bool isDarkTheme() {
    // What's drawn, not what the system says it wants: on Windows 10, say, Qt's Windows style
    // stays light when the system is dark.
    return QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
}

QColor readableDim(const QColor& text, const QColor& background, double share) {
    auto mix = [&](int a, int b) { return static_cast<int>(std::lround(a + (b - a) * share)); };
    return QColor(mix(text.red(), background.red()), mix(text.green(), background.green()), mix(text.blue(), background.blue()));
}

bool readableOn(const QColor& c, const QColor& background) {
    const double a = c.alphaF();
    const double l = a * c.lightness() + (1 - a) * background.lightness();
    return std::abs(l - background.lightness()) >= 70;
}

namespace {
QString g_nativeStyle;  // the style Qt chose for this system, before any forcing
bool g_applying = false;

bool paletteDark(const QPalette& p) { return p.color(QPalette::Window).lightness() < 128; }

// Fusion's dark colours, for when the native style can't draw dark (Windows 10's, some Linux setups).
QPalette darkPalette() {
    QPalette p;
    const QColor window(0x2b, 0x2b, 0x2b), base(0x1f, 0x1f, 0x1f), button(0x35, 0x35, 0x35), text(0xe6, 0xe6, 0xe6);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, QColor(0x27, 0x27, 0x27));
    p.setColor(QPalette::ToolTipBase, QColor(0x3a, 0x3a, 0x3a));
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::PlaceholderText, QColor(0x8f, 0x8f, 0x8f));
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, button);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, QColor(0xff, 0x6b, 0x6b));
    p.setColor(QPalette::Light, QColor(0x4a, 0x4a, 0x4a));
    p.setColor(QPalette::Midlight, QColor(0x40, 0x40, 0x40));
    p.setColor(QPalette::Mid, QColor(0x24, 0x24, 0x24));
    p.setColor(QPalette::Dark, QColor(0x1a, 0x1a, 0x1a));
    p.setColor(QPalette::Shadow, QColor(0x0a, 0x0a, 0x0a));
    p.setColor(QPalette::Highlight, QColor(0x2f, 0x6f, 0xc4));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, QColor(0x6c, 0xb0, 0xff));
    p.setColor(QPalette::LinkVisited, QColor(0xb4, 0x8e, 0xf0));
    const QColor off(0x80, 0x80, 0x80);
    for (auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) p.setColor(QPalette::Disabled, r, off);
    p.setColor(QPalette::Disabled, QPalette::Highlight, QColor(0x45, 0x45, 0x45));
    p.setColor(QPalette::Disabled, QPalette::Base, window);
    return p;
}

// Light, for a dark desktop: Fusion's own palette follows the desktop there, so it can be dark too.
QPalette lightPalette() {
    QPalette p = QApplication::style()->standardPalette();
    if (!paletteDark(p)) return p;
    const QColor window(0xef, 0xef, 0xef), text(0x1c, 0x1c, 0x1c);
    p = QPalette(window);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, Qt::white);
    p.setColor(QPalette::AlternateBase, QColor(0xf5, 0xf5, 0xf5));
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::PlaceholderText, QColor(0x70, 0x70, 0x70));
    p.setColor(QPalette::Button, window);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::ToolTipBase, QColor(0xff, 0xff, 0xe8));
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::Light, Qt::white);
    p.setColor(QPalette::Midlight, QColor(0xca, 0xca, 0xca));
    p.setColor(QPalette::Mid, QColor(0xb8, 0xb8, 0xb8));
    p.setColor(QPalette::Dark, QColor(0x9f, 0x9f, 0x9f));
    p.setColor(QPalette::Shadow, QColor(0x76, 0x76, 0x76));
    p.setColor(QPalette::Highlight, QColor(0x30, 0x8c, 0xc6));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, QColor(0x1a, 0x5f, 0xb4));
    p.setColor(QPalette::LinkVisited, QColor(0x7a, 0x3e, 0xb1));
    const QColor off(0x9a, 0x9a, 0x9a);
    for (auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) p.setColor(QPalette::Disabled, r, off);
    p.setColor(QPalette::Disabled, QPalette::Highlight, QColor(0x91, 0x91, 0x91));
    p.setColor(QPalette::Disabled, QPalette::Base, window);
    return p;
}

// Fusion, with an outline round its tick boxes: on a dark desktop it draws one for dark colours,
// and that can't be seen on light ones.
class LightFusion : public QProxyStyle {
public:
    LightFusion() : QProxyStyle(QStringLiteral("Fusion")) {}
    void drawPrimitive(PrimitiveElement e, const QStyleOption* o, QPainter* p, const QWidget* w) const override {
        QProxyStyle::drawPrimitive(e, o, p, w);
        if (e != PE_IndicatorCheckBox && e != PE_IndicatorRadioButton) return;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(o->palette.color(QPalette::Shadow));
        p->setBrush(Qt::NoBrush);
        const QRectF r = QRectF(o->rect).adjusted(0.5, 0.5, -0.5, -0.5);
        if (e == PE_IndicatorCheckBox) p->drawRoundedRect(r, 2, 2);
        else p->drawEllipse(r);
        p->restore();
    }
};

// Whether you (or, following the system, the system) want dark; the system's own wish where it
// says one, else whatever its theme draws.
bool wantDark(Appearance mode, const QPalette& native) {
    if (mode != Appearance::System) return mode == Appearance::Dark;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const auto scheme = QGuiApplication::styleHints()->colorScheme();
    if (scheme != Qt::ColorScheme::Unknown) return scheme == Qt::ColorScheme::Dark;
#endif
    return paletteDark(native);
}

void applyAppearance() {
    if (g_applying) return;  // asking for a scheme can announce a change straight back
    g_applying = true;
    const Appearance mode = appearance();
    if (g_nativeStyle.isEmpty()) g_nativeStyle = QApplication::style()->name();
    if (QApplication::style()->name().compare(g_nativeStyle, Qt::CaseInsensitive) != 0) QApplication::setStyle(g_nativeStyle);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // Where the platform can (Windows 11's style, macOS), this switches the native look itself.
    QGuiApplication::styleHints()->setColorScheme(mode == Appearance::Light  ? Qt::ColorScheme::Light
                                                  : mode == Appearance::Dark ? Qt::ColorScheme::Dark
                                                                             : Qt::ColorScheme::Unknown);
#endif
    // Start from the theme's own palette: set only what needs it, and the rest keeps following it.
    QGuiApplication::setPalette(QPalette());
    QPalette p = QGuiApplication::palette();
    bool forced = false;
    if (paletteDark(p) != wantDark(mode, p)) {  // the native style can't: Fusion can draw either
        const bool dark = wantDark(mode, p);
        QApplication::setStyle(QStringLiteral("Fusion"));
        const bool ownLight = !dark && paletteDark(QApplication::style()->standardPalette());
        p = dark ? darkPalette() : lightPalette();
        if (ownLight) QApplication::setStyle(new LightFusion);
        forced = true;
    }
    // Some setups - an AppImage's Qt on a dark KDE theme - take the dark colours but keep the light
    // theme's near-black placeholder: that one role gets a grey between text and background.
    QPalette fix = forced ? p : QPalette();
    bool any = forced;
    for (auto g : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        const QColor bg = p.color(g, QPalette::Window);
        if (readableOn(p.color(g, QPalette::PlaceholderText), bg)) continue;
        fix.setColor(g, QPalette::PlaceholderText, readableDim(p.color(g, QPalette::WindowText), bg));
        any = true;
    }
    if (any) QGuiApplication::setPalette(fix);
    g_applying = false;
}
}  // namespace

Appearance appearance() {
    const QString v = settings().value("Appearance", "system").toString();
    return v == "light" ? Appearance::Light : v == "dark" ? Appearance::Dark : Appearance::System;
}

void setAppearance(Appearance a) {
    settings().setValue("Appearance", a == Appearance::Light ? "light" : a == Appearance::Dark ? "dark" : "system");
    applyAppearance();
}

void startAppearance() {
    applyAppearance();
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, qApp, [] { applyAppearance(); });
#endif
}

Knowledge& knowledge() {
    static Knowledge k;
    return k;
}

QPixmap iconPixmap(int iconId) {
    static std::unordered_map<int, QPixmap> cache;  // ~800 icons at most, a few KB each
    if (iconId <= 0) return {};
    auto it = cache.find(iconId);
    if (it != cache.end()) return it->second;
    QPixmap p;
    const auto png = knowledge().iconPng(iconId);
    if (!png.empty()) p.loadFromData(png.data(), static_cast<uint>(png.size()), "PNG");
    cache.emplace(iconId, p);
    return p;
}

QPixmap itemIcon(const std::string& lootedName) {
    static std::unordered_map<std::string, int> ids;  // name -> icon id (0 = none)
    if (!knowledge().isOpen() || lootedName.empty()) return {};
    auto it = ids.find(lootedName);
    if (it == ids.end()) it = ids.emplace(lootedName, knowledge().iconFor(lootedName)).first;
    return iconPixmap(it->second);
}

QString abilityBase(const QString& ability) {
    QString s = ability.trimmed();
    if (s.endsWith(')')) {
        const auto open = s.lastIndexOf(" (");
        if (open > 0) s = s.left(open);
    }
    return s;
}

QPixmap abilityIcon(const QString& ability) {
    static std::unordered_map<std::string, QPixmap> cache;
    const QString base = abilityBase(ability);
    const std::string key = S(base);
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    QPixmap out;
    if (auto sp = knowledge().spell(key); sp && sp->iconId > 0) {
        const auto png = knowledge().spellIconPng(sp->iconId);
        if (!png.empty()) out.loadFromData(png.data(), static_cast<uint>(png.size()), "PNG");
    }
    if (out.isNull()) {
        // A lettered tile: two initials of a multi-word name, else the first two letters.
        const QStringList words = base.split(' ', Qt::SkipEmptyParts);
        QString mono = words.size() >= 2 ? QString(words[0][0]) + words[1][0] : base.left(2);
        const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
        out = QPixmap(QSize(40, 40) * dpr);
        out.setDevicePixelRatio(dpr);
        out.fill(Qt::transparent);
        QPainter p(&out);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(colours::grid(), 2));
        p.setBrush(colours::raised());
        p.drawRoundedRect(QRectF(1, 1, 38, 38), 7, 7);
        QFont f = QGuiApplication::font();
        f.setPixelSize(17);
        f.setBold(true);
        p.setFont(f);
        p.setPen(colours::textDim());
        p.drawText(QRect(0, 0, 40, 40), Qt::AlignCenter, mono);
    }
    cache.emplace(key, out);
    return out;
}

QSettings& settings() {
    static std::unique_ptr<QSettings> s = [] {
        QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        return std::make_unique<QSettings>(dir + "/settings.ini", QSettings::IniFormat);
    }();
    return *s;
}

void keepSplitter(QSplitter* splitter, const QString& key) {
    if (settings().contains(key)) splitter->restoreState(settings().value(key).toByteArray());
    auto* save = new QTimer(splitter);
    save->setSingleShot(true);
    save->setInterval(400);
    QObject::connect(save, &QTimer::timeout, splitter, [splitter, key] { settings().setValue(key, splitter->saveState()); });
    QObject::connect(splitter, &QSplitter::splitterMoved, save, qOverload<>(&QTimer::start));
}

namespace {
class DragPace : public QObject {
public:
    explicit DragPace(QSplitterHandle* h) : QObject(h), h_(h) {
        next_.setSingleShot(true);
        next_.setTimerType(Qt::PreciseTimer);
        connect(&next_, &QTimer::timeout, this, [this] { move(); });
        h->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject*, QEvent* e) override {
        if (sending_) return false;
        if (e->type() == QEvent::MouseMove) {
            const auto* m = static_cast<QMouseEvent*>(e);
            if (!(m->buttons() & Qt::LeftButton)) return false;
            at_ = m->globalPosition();
            mods_ = m->modifiers();
            waiting_ = true;
            const qint64 since = last_.isValid() ? last_.elapsed() : kGap;
            if (since >= kGap) move();
            else if (!next_.isActive()) next_.start(static_cast<int>(kGap - since));
            return true;
        }
        if (e->type() == QEvent::MouseButtonRelease) move();  // end up exactly where it was let go
        return false;
    }

private:
    static constexpr qint64 kGap = 25;  // ms
    void move() {
        next_.stop();
        if (!waiting_) return;
        waiting_ = false;
        last_.start();
        QMouseEvent m(QEvent::MouseMove, h_->mapFromGlobal(at_), at_, Qt::NoButton, Qt::LeftButton, mods_);
        sending_ = true;
        QCoreApplication::sendEvent(h_, &m);
        sending_ = false;
    }
    QSplitterHandle* h_;
    QTimer next_;
    QElapsedTimer last_;
    QPointF at_;
    Qt::KeyboardModifiers mods_;
    bool waiting_ = false, sending_ = false;
};
}  // namespace

void paceSplitters(QWidget* root) {
    for (auto* h : root->findChildren<QSplitterHandle*>()) new DragPace(h);
}

QTableView* makeTable(FnModel* model, const std::vector<int>& widths, QWidget* parent) {
    auto* t = new QTableView(parent);
    model->setParent(t);
    t->setModel(model);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setShowGrid(false);
    t->setWordWrap(false);
    t->setAlternatingRowColors(true);
    t->verticalHeader()->hide();
    t->verticalHeader()->setDefaultSectionSize(t->fontMetrics().height() + 6);
    t->horizontalHeader()->setStretchLastSection(true);
    t->horizontalHeader()->setHighlightSections(false);
    for (size_t i = 0; i < widths.size(); ++i) t->setColumnWidth(static_cast<int>(i), widths[i]);
    return t;
}

}  // namespace eqb::ui
