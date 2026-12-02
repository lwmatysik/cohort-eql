#pragma once
#include "ui/Pages.h"

#include <set>

class QLabel;
class QLineEdit;
class QTextBrowser;
class QUrl;

namespace eqb::ui {

class Gear;

// Search everything at once, results on a page like a web search: items (yours and the wiki's),
// mobs (killed and named), zones, quests, exaltations, spells and AAs - each with a line or two
// about it, and links to where it lives in the app. The menu bar's search box opens it.
class SearchPage : public Page {
    Q_OBJECT
public:
    SearchPage(Store& db, Gear& gear, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    void search(const QString& text);
    const QString& query() const { return query_; }
    void focusBox();

    // Type-as-you-go: the best few across every kind for what's typed, for a box's drop-down.
    struct Hit {
        QString title, kind, link, icon;
    };
    std::vector<Hit> suggest(const QString& text, int n) const;
    void open(const QString& link);  // a hit picked: where it goes
    QStringList recent() const;      // searches run lately, newest first
    // Suggestions under `box` as you type; Enter with none picked runs the full search there.
    void attach(QLineEdit* box);

signals:
    void searchRequested(const QString& text);  // a recent search picked from a drop-down
    void openItem(const QString& name);
    void openMob(const QString& mob);                         // the Kills tab
    void showOnMap(const QString& zone, const QString& mob);  // mob empty: the zone
    void openQuest(const QString& name);
    void openAA(const QString& name);
    void openExalt(const QString& effect);

private:
    struct Result {
        QString title, link, hunt, html;  // html: the lines under the title; hunt: its "+ Hunt" link
        int score = 9;                    // 0 exact, 1 starts with it, 2 a word starts with it, 3 in it
        bool yours = false;               // in your log: looted, killed
        QString icon;                     // an item's (or a spell's, "spell:" first) name, for its icon
    };
    struct Section {
        QString key, name;
        std::vector<Result> results;
        int best() const;
    };
    void run();
    void render();
    void clicked(const QUrl& url);
    std::vector<Section> gather(const QString& q) const;

    Store& db_;
    Gear& gear_;
    int64_t logId_ = 0;
    QString query_;
    QLineEdit* box_ = nullptr;
    QLabel* stats_ = nullptr;
    QTextBrowser* view_ = nullptr;
    std::vector<Section> sections_;
    std::set<QString> expanded_;  // sections showing every result
};

}  // namespace eqb::ui
