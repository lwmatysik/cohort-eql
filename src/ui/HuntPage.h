#pragma once
#include "ui/Pages.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QStringListModel;
class QTableView;
class QTextBrowser;

namespace eqb::ui {

class ExaltFinder;
class FnModel;
class Gear;

// Your treasure hunt: the items you're after, where each comes from (drops, quests, crafting),
// how often you've killed the mobs that drop them and when they're back up, and which zones to go
// to for the most of them. Items you loot tick themselves off.
class HuntPage : public Page {
    Q_OBJECT
public:
    HuntPage(Gear& gear, Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    void grabFinderForTest(const QString& file, const QString& search);  // screenshot runs
    void openFinder(const QString& search = {});  // Find Exaltations, searching that

signals:
    void openItem(const QString& name);
    void showOnMap(const QString& zone, const QString& mob);

private:
    void rebuild();
    void showDetail();
    void addTyped();
    const Store::HuntRow* current() const;

    Gear& gear_;
    Store& db_;
    QLineEdit* add_ = nullptr;
    QStringListModel* suggestions_ = nullptr;
    QLabel* summary_ = nullptr;
    FnModel* model_ = nullptr;
    QTableView* table_ = nullptr;
    FnModel* zonesModel_ = nullptr;
    QTextBrowser* detail_ = nullptr;
    QLineEdit* note_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* page_ = nullptr;
    QPushButton* map_ = nullptr;
    QPushButton* parts_ = nullptr;  // hunt a quest's parts
    ExaltFinder* finder_ = nullptr;
    std::vector<std::pair<std::string, std::string>> missingParts_;  // (part, what it's for) for the current item

    struct Row {
        Store::HuntRow hunt;
        const Store::GearRow* owned = nullptr;
        QString where;  // the first source, in a few words
    };
    std::vector<Row> rows_;
    struct ZoneRow {
        QString zone;
        QStringList items;               // distinct items
        std::vector<QStringList> mobs;   // per item: who drops it there
        QString text() const;            // "Item (mob, mob), Item"
    };
    std::vector<ZoneRow> zones_;
    std::string mapZone_, mapMob_;
};

}  // namespace eqb::ui
