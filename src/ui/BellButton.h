#pragma once
#include <QToolButton>

namespace eqb::ui {

class AlertCenter;

// The status bar's bell: a click turns do not disturb on or off. Crossed out while it's on, with
// how many alerts have stayed quiet since.
class BellButton : public QToolButton {
    Q_OBJECT
public:
    explicit BellButton(AlertCenter& alerts, QWidget* parent = nullptr);

protected:
    void changeEvent(QEvent* e) override;

private:
    void show_();
    AlertCenter& alerts_;
};

}  // namespace eqb::ui
