#pragma once
// The phone view: Cohort's widgets on a phone or tablet beside the keyboard, in its browser. This
// is the side that knows Cohort - what each widget shows, the settings, the pairing window; the
// web server is PhoneServer, the page src/ui/phone.
#include <QDialog>
#include <QJsonObject>
#include <QPointer>

#include "ui/PhoneServer.h"
#include "ui/WidgetData.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;

namespace eqb::ui {

class AlertCenter;
class CustomOverlays;

// What a widget shows now, for the page to draw: a head line, numbers, a bar, rows, a graph, text.
// Times are when things end (ms since the epoch): the page counts down by itself.
QJsonObject widgetJson(const widgets::Widget& w, const WidgetData* d, const AlertCenter& alerts);

class PhoneView : public QObject {
    Q_OBJECT
public:
    PhoneView(CustomOverlays& customs, AlertCenter& alerts, QWidget* window);

    bool on() const { return server_.running(); }
    bool setOn(bool on, QString* err = nullptr);
    void newCode();       // unpairs every phone
    void openDialog();
    void update();        // the overlays' data has moved on
    const PhoneServer& server() const { return server_; }
    QString link(const QString& address) const;
    // This computer's addresses on home networks, the likeliest first.
    QList<PhoneServer::Place> places() const;
    QString address() const;  // the one it's shared at, or would be; empty: that network isn't here
    void useAddress(const QString& address);  // from now on (phones on the old one lose it)

signals:
    void changed();  // on, off, a phone came or went

private:
    QJsonObject catalog() const;
    void alert(const QString& text, const QString& sound);
    QString soundUrl(const QString& sound) const;

    CustomOverlays& customs_;
    AlertCenter& alerts_;
    QWidget* window_;
    PhoneServer server_;
    QTimer follow_;
    void follow();
    QPointer<QDialog> dialog_;
};

class PhoneDialog : public QDialog {
    Q_OBJECT
public:
    PhoneDialog(PhoneView& view, QWidget* parent);

private:
    void refresh();
    PhoneView& view_;
    QCheckBox* on_ = nullptr;
    QCheckBox* start_ = nullptr;
    QComboBox* address_ = nullptr;
    QLabel* code_ = nullptr;
    QLabel* link_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* copy_ = nullptr;
    QPushButton* unpair_ = nullptr;
    QString drawn_;  // the link the picture is of
};

}  // namespace eqb::ui
