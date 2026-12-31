#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/Quests.h"
#include "ui/Pages.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;
class QTextBrowser;

namespace eqb::ui {

class FnModel;
class Gear;

// Every quest on the wiki: search it all (names, items, rewards, givers, zones), filter by your
// classes, see how far away each starts, and which of its items you already have (looted, or in
// your inventory file). The steps the log saw you do are ticked, with when; tick the others yourself.
// Track the ones you're doing; mark them turned in.
class QuestsPage : public Page {
    Q_OBJECT
public:
    QuestsPage(Gear& gear, Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    void find(const QString& text);  // the list filtered to it

signals:
    void openItem(const QString& name);

private:
    struct Quest {
        std::string name, page, era, text;
        QuestHeader head;
        std::vector<std::string> rewards, parts;  // its items: what it gives, what you collect
        int64_t zoneId = 0;                       // where it starts, 0 if unknown
        bool sky = false, epic = false;
        // Worked out against what you have / where you are:
        int have = 0, hops = -1;
    };
    void load();
    void recount();  // what you have of each quest's parts
    void refilter();
    void showDetail();
    const Quest* current() const;
    QString partState(const std::string& item, bool* have) const;
    QString pageHtml(const Quest& q) const;
public:
    void captureExtras(const QString& prefix);  // screenshot tour: a few quest pages, whole
private:
    void saveMarks();
    void readDeeds();  // what the log saw you do, and your ticks
    // One step of the page: what you did of it, or when you ticked it yourself.
    struct Step {
        std::string text;
        std::vector<Deed> by;
        int64_t ticked = 0;
    };
    Step stepState(const Quest& q, const std::string& text, const std::vector<std::string>& items) const;
    void stepClicked(int n);
    QStringList stepWords(const Step& s) const;  // "Hailed Kurron Ni", "Sat 28 Nov 2026, 12:47"
    void setDetail(const QString& html, const QString& of);  // keeps your place on the same quest

    Gear& gear_;
    Store& db_;
    int64_t logId_ = 0;
    std::vector<Deed> deeds_;
    int64_t deedsRead_ = 0;
    std::map<std::string, int64_t> ticks_;  // quest + "\n" + step -> when you ticked it
    mutable std::vector<Step> steps_;       // the page's, as its ticks are numbered
    QString shownHtml_, shownQuest_;
    bool loaded_ = false;
    std::vector<Quest> all_;
    std::vector<const Quest*> rows_;
    ZoneGraph graph_;
    std::string zone_;
    int64_t hereId_ = 0;
    std::map<int64_t, int> hops_;
    std::set<std::string> tracked_, done_;
    std::string character_;

    QLineEdit* search_ = nullptr;
    QComboBox* classes_ = nullptr;
    QComboBox* show_ = nullptr;
    QLabel* count_ = nullptr;
    FnModel* model_ = nullptr;
    QTableView* table_ = nullptr;
    QTextBrowser* detail_ = nullptr;
    QPushButton* track_ = nullptr;
    QPushButton* done_btn_ = nullptr;
    QPushButton* hunt_ = nullptr;
};

}  // namespace eqb::ui
