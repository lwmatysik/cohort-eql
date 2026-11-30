#pragma once
#include <QDialog>

#include "ui/WidgetSpec.h"

class QCheckBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QVBoxLayout;
class QWidget;

namespace eqb::ui {

class CustomOverlays;

// Every custom overlay in one window: add, name, show, delete and share them; add widgets to each,
// order them, and set each widget's options. Changes show on the overlay as you make them.
class OverlayEditor : public QDialog {
    Q_OBJECT
public:
    OverlayEditor(CustomOverlays& owner, QWidget* parent);
    void reload(const QString& selectId);  // from the overlays as they are, that one selected

private:
    void fillOverlays(int select);
    void showOverlay();
    void fillWidgets(int select);
    void showWidget();
    void push();  // the working copy to the overlays, live
    widgets::Overlay* overlay();
    widgets::Widget* widget();

    CustomOverlays& owner_;
    QList<widgets::Overlay> list_;  // the working copy (text as typed; cleaned on the way out)
    bool filling_ = false;

    QListWidget* overlays_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* share_ = nullptr;
    QWidget* overlayPane_ = nullptr;
    QLineEdit* name_ = nullptr;
    QCheckBox* show_ = nullptr;
    QListWidget* widgets_ = nullptr;
    QPushButton* removeWidget_ = nullptr;
    QPushButton* up_ = nullptr;
    QPushButton* down_ = nullptr;
    QVBoxLayout* hostLayout_ = nullptr;
    QWidget* options_ = nullptr;  // rebuilt for each widget
    QLabel* help_ = nullptr;
};

}  // namespace eqb::ui
