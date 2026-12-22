#pragma once
// The phone view's web server: Cohort's page and its live data, to phones and tablets on your own
// network. Off until you turn it on (no port is open before that). It only ever answers questions:
// nothing a phone sends changes anything here. Qt Core and Network only (tested without a GUI).
//
//   GET  /            the page and its files (nothing of yours in them)
//   GET  /api/catalog the widgets there are, and your overlays to start from
//   GET  /api/map/<key> a zone map's lines (the zone you're in)
//   GET  /sound/<pack>/<id>.wav Cohort's own alert sounds
//   GET  /api/ping    for the page's round-trip time
//   POST /api/stream  {"device", "widgets": [...]} -> server-sent events, until either side hangs up
//
// Everything under /api needs the code from the QR link ("Authorization: Bearer ..."), which the
// link carries after the # - the part a browser never sends by itself.
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QTcpServer>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "ui/WidgetSpec.h"

class QTcpSocket;

namespace eqb::ui {

class PhoneServer : public QObject {
    Q_OBJECT
public:
    explicit PhoneServer(QObject* parent = nullptr);
    ~PhoneServer() override;

    std::function<QJsonObject()> catalog;                       // for /api/catalog
    std::function<QJsonObject(const widgets::Widget&)> render;  // what a widget shows now

    std::function<QByteArray(const QString& key)> map;          // for /api/map/<key>: JSON, or empty if there's none
    std::function<QString(const QString& pack, const QString& id)> sound;  // for /sound/<pack>/<id>.wav: its file

    // Something worth a look (and a sound): to every phone, at once.
    void alert(const QJsonObject& a);

    bool start(quint16 port, QString* err);  // that port, or one of the next few if it's taken
    void stop();
    bool running() const { return server_.isListening(); }
    quint16 port() const { return server_.serverPort(); }

    void setCode(const QString& code);  // a new one hangs up on every phone
    const QString& code() const { return code_; }
    static QString newCode();  // 128 random bits, 22 characters

    void push();  // something changed: send each phone what's different on it, at most 4 times a second

    int phones() const;                       // connected now
    QList<widgets::Widget> wanted() const;    // every widget some phone shows
    qint64 bytesSent() const { return sent_; }  // since it started
    qint64 bytesReceived() const { return received_; }

    static bool onHomeNetwork(QHostAddress a);

    static constexpr int kMaxPhones = 4;
    static constexpr int kMinGap = 250;       // ms between updates to a phone
    static constexpr int kBeat = 10000;       // ms between heartbeats

signals:
    void phonesChanged();  // one came, went, or shows other widgets

private:
    struct Conn {
        QTcpSocket* socket = nullptr;
        QByteArray in;
        QElapsedTimer opened, last;  // last: update sent
        bool answered = false;       // a response is on its way: nothing more is read
        bool stream = false, dirty = false;
        QString device;
        std::vector<std::optional<widgets::Widget>> widgets;
        std::vector<QByteArray> shown;  // as last sent
        qint64 stuckSince = 0;          // ms: when it stopped taking data
    };
    void accept();
    void read(Conn& c);
    void handle(Conn& c, const QByteArray& method, const QByteArray& path, const QList<QPair<QByteArray, QByteArray>>& headers,
                const QByteArray& body);
    void reply(Conn& c, int status, const QByteArray& type, const QByteArray& body, const QByteArray& extra = {});
    void file(Conn& c, const QString& path, const QByteArray& type, const QByteArray& range, bool head);
    void openStream(Conn& c, const QByteArray& body);
    void update(Conn& c);
    void write(Conn& c, const QByteArray& bytes);
    void drop(QTcpSocket* s);
    void beat();
    Conn* find(QTcpSocket* s);

    QTcpServer server_;
    std::vector<std::unique_ptr<Conn>> conns_;
    QString code_;
    QTimer gap_, beat_;
    qint64 sent_ = 0, received_ = 0;
};

}  // namespace eqb::ui
