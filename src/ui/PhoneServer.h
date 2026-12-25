#pragma once
// The phone view's web server: Cohort's page and its live data, to phones and tablets on your own
// network. Off until you turn it on (no port is open before that). It only ever answers questions:
// nothing a phone sends changes anything here. Qt Core and Network only (tested without a GUI).
//
//   GET  /            the page and its files (nothing of yours in them)
//   GET  /sound/<pack>/<id>.wav Cohort's own alert sounds
//   GET  /api/hello   {"nonce"}: random, for the keys below
//   POST /api/ask     everything of yours, encrypted both ways. Asked with {"path", "body"}:
//     catalog         the widgets there are, and your overlays' names and outlines
//     layout/<id>     one of your overlays
//     map/<key>       a zone map's lines (the zone you're in)
//     ping            for the page's round-trip time
//     stream          {"device", "touch", "widgets": [...]} -> server-sent events, until either side hangs up
//
// No certificate can be had for a home address, so no HTTPS: the two ends encrypt it themselves, with
// ChaCha20-Poly1305 (core/Seal.h) under keys made from the code in the QR link. The code is never sent:
// the link has it after the # (which a browser keeps to itself). For each visit both sides pick random
// numbers, and each direction has its own key:
//   HMAC-SHA256(code, "cohort phone 1\nto computer\n" + nonce + "\n" + page's)   ("to phone" for the other)
//   Authorization: Cohort <nonce>.<page's>.<n>     n: this request's number, once each
// Being able to seal a request at all is what proves the device is paired, and one overheard is no use
// a second time. A reply is "<status>\n<body>", sealed; each event of a stream is, by its place in it.
// The page itself (and the sounds) come as they are: someone who can alter what's on the network
// could swap the page for one of theirs, which is why it's still only for a network you trust.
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

#include "core/Seal.h"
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

    std::function<QJsonObject(const QString& id)> layout;       // for /api/layout/<id>; empty if there's none

    // One of this computer's addresses, and how much of it names the network it's on (24: 192.168.1.*).
    struct Place {
        QHostAddress address;
        int prefix = 24;
        bool operator==(const Place& o) const { return address == o.address && prefix == o.prefix; }
        QString text() const { return address.toString() + '/' + QString::number(prefix); }
    };
    // Where to listen, of `now` (likeliest first): where it did `last` (a Place's text), or the same
    // network under a new address. Never yet: the likeliest. Its network's gone: nowhere, until you
    // pick another - not whatever network this computer's on today.
    static std::optional<Place> pick(const QList<Place>& now, const QString& last);

    // At that address only, for that network only; that port, or one of the next few if it's taken.
    bool start(const Place& at, quint16 port, QString* err);
    void stop();
    bool running() const { return pretend_ ? pretendOn_ : server_.isListening(); }
    quint16 port() const { return pretend_ ? 8642 : server_.serverPort(); }
    const Place& place() const { return place_; }
    // For screenshots: it says it's on, at a made-up address with a made-up code, and opens no port.
    void pretend();
    bool pretending() const { return pretend_; }
    bool listening() const { return server_.isListening(); }

    void setCode(const QString& code);  // a new one hangs up on every phone
    const QString& code() const { return code_; }
    static QString newCode();  // 128 random bits, 22 characters

    void push();  // something changed: send each phone what's different on it, at most 4 times a second

    int phones() const;                       // connected now
    QList<widgets::Widget> wanted() const;    // every widget some phone shows
    qint64 bytesSent() const { return sent_; }  // since it started
    qint64 bytesReceived() const { return received_; }

    static bool onHomeNetwork(QHostAddress a);
    // "iPhone (Safari)", from what its browser says it is: our words only, never the browser's own.
    static QString deviceName(const QByteArray& userAgent, bool touch);
    struct Device {
        QString name, address;
    };
    QList<Device> devices() const;  // those connected
    // The key for what goes one way in a visit, from the random numbers both sides picked for it.
    enum class Way { ToComputer, ToPhone };
    static seal::Key key(const QString& code, Way way, const QByteArray& nonce, const QByteArray& pages);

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
        QString device, name;  // its own id for itself; what kind it is
        std::vector<std::optional<widgets::Widget>> widgets;
        std::vector<QByteArray> shown;  // as last sent
        qint64 stuckSince = 0;          // ms: when it stopped taking data
        std::optional<seal::Key> key;   // what's sent to it is sealed with this,
        quint64 n = 0;                  // as the answer to this request,
        quint32 told = 0;               // so many times so far
    };
    void accept();
    void read(Conn& c);
    void handle(Conn& c, const QByteArray& method, const QByteArray& path, const QList<QPair<QByteArray, QByteArray>>& headers,
                const QByteArray& body);
    void reply(Conn& c, int status, const QByteArray& type, const QByteArray& body, const QByteArray& extra = {});
    void file(Conn& c, const QString& path, const QByteArray& type, const QByteArray& range, bool head);
    void answer(Conn& c, const QByteArray& asked, const QByteArray& userAgent);
    void tell(Conn& c, int status, const QByteArray& body);  // a sealed reply
    void send(Conn& c, const QJsonObject& event);            // a sealed event
    void openStream(Conn& c, const QJsonObject& o, const QByteArray& userAgent);
    void update(Conn& c);
    void write(Conn& c, const QByteArray& bytes);
    void drop(QTcpSocket* s);
    void beat();
    Conn* find(QTcpSocket* s);

    // A nonce given out, and which numbers have been used with it.
    struct Session {
        QByteArray nonce;
        QByteArray pages;       // the page's random number, once it's proven it has the code
        seal::Key in{}, out{};  // and the keys that makes
        bool proven = false;
        quint64 top = 0, seen = 0;  // the highest n, and which of the 64 up to it have come
        qint64 last = 0;
    };
    enum class Auth { Ok, Nonce, Code };
    Auth check(Conn& c, const QByteArray& header, const QByteArray& body, QByteArray* asked);
    QByteArray hello();
    std::vector<Session> sessions_;
    Place place_;
    bool pretend_ = false, pretendOn_ = false;

    QTcpServer server_;
    std::vector<std::unique_ptr<Conn>> conns_;
    QString code_;
    QTimer gap_, beat_;
    qint64 sent_ = 0, received_ = 0;
};

}  // namespace eqb::ui
