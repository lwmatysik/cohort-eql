#include "ui/Util.h"

#include "ui/Charts.h"

#include "core/Knowledge.h"

#include <QApplication>
#include <QDateTime>
#include <QPainter>
#include <QGuiApplication>
#include <QHeaderView>
#include <QPalette>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTableView>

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
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    auto scheme = QGuiApplication::styleHints()->colorScheme();
    if (scheme != Qt::ColorScheme::Unknown) return scheme == Qt::ColorScheme::Dark;
#endif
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
void fixDimText() {
    // Start from the theme's own palette, then set only what needs it: the rest keeps following it.
    QGuiApplication::setPalette(QPalette());
    const QPalette p = QGuiApplication::palette();
    QPalette fix;
    bool any = false;
    for (auto g : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        const QColor bg = p.color(g, QPalette::Window);
        if (readableOn(p.color(g, QPalette::PlaceholderText), bg)) continue;
        fix.setColor(g, QPalette::PlaceholderText, readableDim(p.color(g, QPalette::WindowText), bg));
        any = true;
    }
    if (any) QGuiApplication::setPalette(fix);
}
}  // namespace

void keepDimTextReadable() {
    fixDimText();
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, qApp, [] { fixDimText(); });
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
