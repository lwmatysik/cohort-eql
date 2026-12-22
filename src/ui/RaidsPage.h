#pragma once
#include "core/Raids.h"
#include "ui/Pages.h"

class QLabel;

namespace eqb::ui {

// This week's raids: which you've done at which difficulty, what's still open, and the Voidling's
// weekly tasks. All from the kills and task lines in your log.
class RaidsPage : public Page {
    Q_OBJECT
public:
    explicit RaidsPage(Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    // The last weekly reset at or before `now`: Tuesdays at 8 in the morning, Pacific time.
    static int64_t weekStart(int64_t now);

private:
    void refresh();

    Store& db_;
    int64_t logId_ = 0;
    int64_t shownAt_ = 0;  // when the table was last filled (the "again" times move on)
    raids::Week week_;
    QLabel* summary_ = nullptr;
    FnModel* model_ = nullptr;
};

}  // namespace eqb::ui
