#pragma once
// Formatting, settings and table helpers shared by the Qt UI.

#include <QAbstractTableModel>
#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QSettings>
#include <QString>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

class QTableView;
class QWidget;

namespace eqb {
class Knowledge;
}

class QSplitter;

namespace eqb::ui {

// Item knowledge (wiki facts and icons) for the UI thread; isOpen() is false when the knowledge
// file isn't installed, and everything that uses it degrades to "unknown item".
Knowledge& knowledge();
// The icon for an item as the loot line names it ("Fine Steel Rapier +4"), cached; null if unknown.
QPixmap itemIcon(const std::string& lootedName);
QPixmap iconPixmap(int iconId);
// An ability's icon: the spell's own when the wiki has it, otherwise a small lettered tile
// ("Melee" -> "Me", "Damage Shield" -> "DS"). Accepts merged-pet names ("Melee (Garantik)").
QPixmap abilityIcon(const QString& ability);
// The ability name without a merged pet's " (Name)" suffix.
QString abilityBase(const QString& ability);

inline QString U(std::string_view s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
inline std::string S(const QString& q) { return q.toStdString(); }  // UTF-8

QString compact(double v);          // 12345 -> "12.3k"
QString grouped(int64_t v);         // 12345 -> "12,345"
QString duration(int64_t seconds);  // 83 -> "1:23", 3723 -> "1:02:03"
QString clockTime(int64_t ts);      // "14:33:09"
QString dateTime(int64_t ts);       // "Jul 12 14:33"
QString coin(int64_t copper);       // "12p 3g 4s 5c"
// AA points an hour, to a tenth ("0.4"); a dash when it's too soon to say (below 0).
inline QString aaRate(double perHour) { return perHour < 0 ? QStringLiteral("—") : QString::number(perHour, 'f', 1); }
QString percent(double pct, int decimals = 1);

// Stable colour per actor name; you and your pets get the highlight colour.
QColor actorColour(std::string_view name, bool you, bool dark);
bool isDarkTheme();  // whether the window is drawn dark (whatever the system asked for)

// Light or dark: following the system, or one of them whatever it says. Where the native style
// can't draw what's wanted (Windows 10's is light only), Fusion does. Some setups - an AppImage's
// Qt on a dark KDE theme - take the dark colours but keep the light theme's near-black placeholder
// text: that one role then gets a grey between text and background.
enum class Appearance { System, Light, Dark };
Appearance appearance();
void setAppearance(Appearance a);  // saved, and applied now
// Once, after the QApplication is made and settings can be read: applies it, and again whenever
// the system's theme changes.
void startAppearance();
// The grey for that placeholder text: `share` of the way from text to background.
QColor readableDim(const QColor& text, const QColor& background, double share = 0.45);
// Whether a colour (with its alpha, over `background`) stands out from that background enough to read.
bool readableOn(const QColor& c, const QColor& background);

// ~/.config/cohort-eql/settings.ini (platform equivalent elsewhere).
QSettings& settings();
// A splitter's divider positions kept in the settings under `key`: restored now, saved a moment after
// a drag stops - not on every pixel of it (each save rewrites the settings file, and a drag is
// hundreds of moves).
void keepSplitter(QSplitter* splitter, const QString& key);
// Dragging any divider under `root` lays out and redraws both sides at most 40 times a second. Qt
// does it for every mouse move, and a gaming mouse sends a thousand a second.
void paceSplitters(QWidget* root);

// A table model whose cells come from a callback. Lists here are rebuilt from snapshots or SQL
// results, so the model only needs to know how many rows there are and how to draw one.
class FnModel : public QAbstractTableModel {
public:
    struct Col {
        QString title;
        bool right = false;  // right-align (numbers)
    };
    explicit FnModel(std::vector<Col> cols, QObject* parent = nullptr) : QAbstractTableModel(parent), cols_(std::move(cols)) {}

    std::function<QString(int row, int col)> text;
    std::function<QColor(int row, int col)> colour;  // optional; an invalid QColor means default
    std::function<QPixmap(int row, int col)> icon;   // optional; a null pixmap means none
    std::function<QString(int row, int col)> tooltip;  // optional; default: the cell's text

    // Change the row count and repaint every row, keeping scroll position and selection where
    // possible (a full model reset would throw both away twice a second).
    void setRows(int n) {
        if (n > rows_) {
            beginInsertRows({}, rows_, n - 1);
            rows_ = n;
            endInsertRows();
        } else if (n < rows_) {
            beginRemoveRows({}, n, rows_ - 1);
            rows_ = n;
            endRemoveRows();
        }
        if (rows_ > 0) emit dataChanged(index(0, 0), index(rows_ - 1, columnCount() - 1), {Qt::DisplayRole});
    }

    int rowCount(const QModelIndex& p = {}) const override { return p.isValid() ? 0 : rows_; }
    int columnCount(const QModelIndex& p = {}) const override { return p.isValid() ? 0 : static_cast<int>(cols_.size()); }
    QVariant data(const QModelIndex& i, int role) const override {
        if (!i.isValid()) return {};
        if (role == Qt::ToolTipRole && tooltip) return tooltip(i.row(), i.column());
        if (role == Qt::DisplayRole || role == Qt::ToolTipRole) return text ? text(i.row(), i.column()) : QString();
        if (role == Qt::DecorationRole && icon) {
            QPixmap p = icon(i.row(), i.column());
            return p.isNull() ? QVariant() : QVariant(p);
        }
        if (role == Qt::ForegroundRole && colour) {
            QColor c = colour(i.row(), i.column());
            return c.isValid() ? QVariant(c) : QVariant();
        }
        if (role == Qt::TextAlignmentRole)
            return QVariant::fromValue(Qt::Alignment(cols_[static_cast<size_t>(i.column())].right ? Qt::AlignRight : Qt::AlignLeft) |
                                       Qt::AlignVCenter);
        return {};
    }
    QVariant headerData(int section, Qt::Orientation o, int role) const override {
        if (o != Qt::Horizontal || section < 0 || section >= columnCount()) return {};
        if (role == Qt::DisplayRole) return cols_[static_cast<size_t>(section)].title;
        if (role == Qt::TextAlignmentRole)
            return QVariant::fromValue(Qt::Alignment(cols_[static_cast<size_t>(section)].right ? Qt::AlignRight : Qt::AlignLeft) |
                                       Qt::AlignVCenter);
        return {};
    }

private:
    std::vector<Col> cols_;
    int rows_ = 0;
};

// A compact, read-only, row-selecting table view over `model` with the given column widths.
QTableView* makeTable(FnModel* model, const std::vector<int>& widths, QWidget* parent);

}  // namespace eqb::ui
