#pragma once
#include <QWidget>

#include <deque>
#include <functional>
#include <vector>

#include "core/Engine.h"
#include "core/MobDrops.h"
#include "core/Store.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QTableView;

namespace eqb::ui {

class FnModel;

// A tab. MainWindow calls updatePage() on the visible tab whenever the engine's state moves;
// `dbChanged` is true when new rows were committed since the last call.
class Page : public QWidget {
public:
    using QWidget::QWidget;
    virtual void updatePage(const Snapshot& s, bool dbChanged) = 0;

protected:
    // `f` now if the page is showing, else once it's next shown (a later call replaces it): a tab
    // nobody's looking at doesn't rebuild for every save while you fight.
    void whenShown(std::function<void()> f) {
        if (isVisible()) {
            pending_ = {};
            f();
        } else {
            pending_ = std::move(f);
        }
    }
    void showEvent(QShowEvent* e) override {
        QWidget::showEvent(e);
        if (auto f = std::exchange(pending_, {})) f();
    }

private:
    std::function<void()> pending_;
};

class Gear;
class ItemView;

class LootPage : public Page {
public:
    LootPage(Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    // Open an item's page. `back` takes you to where you came from (`backTo` names it on the arrow);
    // without one, back is this tab's list.
    void showItem(const std::string& lootedName, std::function<void()> back = {}, const QString& backTo = {});
    void showList();
    void setGear(const Gear* gear);

private:
    void reload();
    Store& db_;
    int64_t logId_ = 0;
    QStackedWidget* stack_ = nullptr;
    ItemView* itemView_ = nullptr;
    std::function<void()> back_;  // where the item page's arrow goes, if not the list
    const Gear* gear_ = nullptr;
    QLineEdit* search_ = nullptr;
    FnModel* model_ = nullptr;
    std::vector<Store::LootRow> rows_;
};

class KillsPage : public Page {
public:
    KillsPage(Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    std::function<void(const QString& item)> onOpenItem;  // an item double-clicked in a mob's loot
    void findMob(const QString& mob);  // the list filtered to it, and its loot shown
    void setGear(const Gear* gear) { gear_ = gear; }

private:
    void reload();
    void showDeath();
    void showMobLoot();  // what the selected mob has dropped for you, with its estimated rates
    Store& db_;
    const Gear* gear_ = nullptr;
    int64_t logId_ = 0;
    QLineEdit* search_ = nullptr;
    FnModel* model_ = nullptr;
    std::vector<Store::MobRow> rows_;
    QTableView* mobTable_ = nullptr;
    // The selected mob's loot: what it dropped for you, and what the wiki lists it never has.
    using Drop = MobDrop;
    std::string lootMob_;
    int64_t lootKills_ = 0;
    std::vector<Drop> drops_;
    QLabel* lootTitle_ = nullptr;
    FnModel* lootModel_ = nullptr;
    // Your deaths, and what hit you in the seconds before each.
    QStackedWidget* stack_ = nullptr;
    FnModel* deathsModel_ = nullptr;
    QTableView* deathsTable_ = nullptr;
    FnModel* whoModel_ = nullptr;
    FnModel* whatModel_ = nullptr;
    std::vector<Store::DeathRow> deaths_;
};

class HistoryPage : public Page {
public:
    HistoryPage(Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;

private:
    Store& db_;
    int64_t logId_ = 0;
    FnModel* model_ = nullptr;
    std::vector<Store::DayRow> rows_;
};

class FeedPage : public Page {
public:
    FeedPage(Engine& engine, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;

private:
    bool passes(Kind k) const;
    void rebuild();
    Engine& engine_;
    uint64_t lastSeq_ = 0;
    bool stale_ = false;  // lines came in since the list was last made
    std::deque<FeedItem> all_;
    std::vector<const FeedItem*> shown_;
    QComboBox* filter_ = nullptr;
    QLineEdit* search_ = nullptr;
    QLabel* count_ = nullptr;
    std::string needle_;  // the search text, trimmed (UTF-8)
    QCheckBox* follow_ = nullptr;
    QTableView* view_ = nullptr;
    FnModel* model_ = nullptr;
};

class UnparsedPage : public Page {
public:
    UnparsedPage(Engine& engine, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    std::function<void(const QString& shape)> onMakeTrigger;  // "Make a trigger from this"

private:
    Engine& engine_;
    int tick_ = 0;
    FnModel* model_ = nullptr;
    std::vector<std::pair<std::string, uint32_t>> rows_;
};

}  // namespace eqb::ui
