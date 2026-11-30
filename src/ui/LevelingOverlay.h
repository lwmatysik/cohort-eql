#pragma once
#include "core/LevelStats.h"
#include "ui/FloatingPanel.h"

namespace eqb {
class Store;
struct Snapshot;
}  // namespace eqb

namespace eqb::ui {

// Leveling now, floating over the game: how far into the level (or the next AA at the cap), the
// pace, the time and kills to go, and this level against your usual.
class LevelingOverlay : public FloatingPanel {
    Q_OBJECT
public:
    explicit LevelingOverlay(Store& db);
    void updateFrom(const Snapshot& s, bool dbChanged);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    Store& db_;
    int64_t logId_ = 0, builtAt_ = 0, lastExp_ = 0;
    LevelStats::Now now_;
    bool have_ = false;
};

}  // namespace eqb::ui
