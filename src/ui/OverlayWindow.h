#pragma once
#include <string>
#include <unordered_map>

#include "core/Engine.h"
#include "ui/FloatingPanel.h"

namespace eqb::ui {

class BarList;

// The floating meter: the current fight's damage, taken or healing per player, parked over the
// game. Window behaviour (always on top, drag, resize, opacity, lock) comes from FloatingPanel.
class OverlayWindow : public FloatingPanel {
    Q_OBJECT
public:
    explicit OverlayWindow(Engine& engine);
    void updateFrom(const Snapshot& s);
    void setMergePets(bool on) { merge_ = on; }

protected:
    void addMenuItems(QMenu& menu, const QPoint& local) override;
    void menuDone() override;

private:
    Engine& engine_;
    BarList* bars_ = nullptr;
    bool merge_ = true;
    int mode_ = 0;  // MeterMode
    std::string character_;
    std::unordered_map<std::string, std::string> pets_;
};

}  // namespace eqb::ui
