#pragma once
#include "ui/Pages.h"

class QLineEdit;
class QTableView;

namespace eqb::ui {

class FnModel;

// Faction changes the log has reported: per faction, this session and all time, and each hit.
class FactionsPage : public Page {
    Q_OBJECT
public:
    FactionsPage(Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;

private:
    void reload();
    void showHistory();

    Store& db_;
    int64_t logId_ = 0, sessionStart_ = 0;
    QLineEdit* search_ = nullptr;
    FnModel* model_ = nullptr;
    QTableView* table_ = nullptr;
    FnModel* histModel_ = nullptr;
    std::vector<Store::FactionRow> all_, rows_;
    std::vector<Store::FactionHit> hist_;
};

}  // namespace eqb::ui
