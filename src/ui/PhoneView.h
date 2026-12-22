#pragma once
// The phone view: Cohort's widgets on a phone or tablet beside the keyboard, in its browser. This
// is the side that knows Cohort - what each widget shows, the settings, the pairing window; the
// web server is PhoneServer, the page src/ui/phone.
#include <QDialog>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>

#include "ui/HomeNetwork.h"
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
    // Turned on, but this isn't the network you said yes to (or there's none): no port is open. It
    // carries on by itself back on that one.
    bool paused() const { return wanted_ && !on(); }
    bool setOn(bool on, QString* err = nullptr);
    // Sharing needs a yes from you on each network (see HomeNetwork.h).
    bool trusted(const QString& address) const;
    void trust(const QString& address);
    void look();          // see which networks this computer's on now
    // Turns itself off this long after you turn it on (0: it doesn't).
    int offAfter() const;
    void setOffAfter(int minutes);
    qint64 offAt() const { return offAt_; }    // ms since the epoch; 0: never
    bool timedOut() const { return timedOut_; }  // that's why it's off
    void newCode();       // unpairs every phone
    void openDialog();
    void update();        // the overlays' data has moved on
    const PhoneServer& server() const { return server_; }
    QString link(const QString& address) const;
    QStringList addresses() const;  // this computer's, on home networks: the likeliest first
    QString address() const;        // the one it's shared at, or would be; empty: there's none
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
    QList<PhoneServer::Place> places() const;
    bool begin(QString* err);
    void tick();
    void startClock();
    QTimer tick_;
    QList<home::Here> here_;      // as of the last look()
    home::Here at_;               // where it's shared
    QString okForNow_;            // you said yes, but its router can't be told: till it's turned off
    int misses_ = 0;
    bool wanted_ = false, timedOut_ = false;
    qint64 offAt_ = 0;
    QPointer<QDialog> dialog_;
};

class PhoneDialog : public QDialog {
    Q_OBJECT
public:
    PhoneDialog(PhoneView& view, QWidget* parent);

private:
    void refresh();
    bool sure(const QString& address);  // asks, on a network that's new
    void turnOn();
    PhoneView& view_;
    QCheckBox* on_ = nullptr;
    QCheckBox* start_ = nullptr;
    QComboBox* address_ = nullptr;
    QLabel* code_ = nullptr;
    QLabel* link_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* copy_ = nullptr;
    QPushButton* here_ = nullptr;
    QComboBox* off_ = nullptr;
    int ticks_ = 0;
    QPushButton* unpair_ = nullptr;
    QString drawn_;  // the link the picture is of
};

}  // namespace eqb::ui
