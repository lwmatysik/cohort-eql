#include "ui/PhoneServer.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QTcpSocket>

#include <algorithm>

namespace eqb::ui {

namespace {
constexpr int kMaxHead = 8 * 1024, kMaxBody = 64 * 1024;
constexpr int kMaxConns = 32;           // sockets at once, phones or not
constexpr int kRequestTime = 10000;     // ms to send a whole request
constexpr qint64 kBehind = 32 * 1024;   // unsent bytes past which a phone skips to the newest later
constexpr qint64 kStuck = 30000;        // ms without taking any data: gone

QByteArray json(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
QByteArray sse(const QJsonObject& o) { return "data: " + json(o) + "\n\n"; }
qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }

bool sameText(const QByteArray& a, const QByteArray& b) {  // in the same time wherever they differ
    if (a.size() != b.size()) return false;
    int diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i) diff |= a[i] ^ b[i];
    return diff == 0;
}

struct File { const char *path, *name, *type; };
constexpr File kFiles[] = {
    {"/", "index.html", "text/html; charset=utf-8"},
    {"/app.js", "app.js", "text/javascript; charset=utf-8"},
    {"/sortable.js", "sortable.js", "text/javascript; charset=utf-8"},
    {"/app.css", "app.css", "text/css; charset=utf-8"},
    {"/awake.mp4", "awake.mp4", "video/mp4"},
    {"/icon.png", "icon.png", "image/png"},
};
}  // namespace

PhoneServer::PhoneServer(QObject* parent) : QObject(parent) {
    connect(&server_, &QTcpServer::newConnection, this, &PhoneServer::accept);
    gap_.setSingleShot(true);
    connect(&gap_, &QTimer::timeout, this, &PhoneServer::push);
    beat_.setInterval(kBeat);
    connect(&beat_, &QTimer::timeout, this, &PhoneServer::beat);
}

PhoneServer::~PhoneServer() {
    const QSignalBlocker quiet(this);
    stop();
}

QString PhoneServer::newCode() {
    QByteArray raw(16, 0);
    for (char& c : raw) c = static_cast<char>(QRandomGenerator::system()->bounded(256));
    return QString::fromLatin1(raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

bool PhoneServer::onHomeNetwork(QHostAddress a) {
    bool v4 = false;
    if (const quint32 ip = a.toIPv4Address(&v4); v4) a = QHostAddress(ip);  // (also "::ffff:10.0.0.2")
    if (a.isLoopback() || a.isLinkLocal()) return true;
    if (v4)
        return a.isInSubnet(QHostAddress("10.0.0.0"), 8) || a.isInSubnet(QHostAddress("172.16.0.0"), 12) ||
               a.isInSubnet(QHostAddress("192.168.0.0"), 16);
    return a.isInSubnet(QHostAddress("fc00::"), 7);
}

bool PhoneServer::start(quint16 port, QString* err) {
    if (running()) return true;
    for (int i = 0; i < 10; ++i)
        if (server_.listen(QHostAddress::Any, port ? static_cast<quint16>(port + i) : 0)) {
            sent_ = received_ = 0;
            beat_.start();
            return true;
        }
    if (err) *err = server_.errorString();
    return false;
}

void PhoneServer::stop() {
    server_.close();
    gap_.stop();
    beat_.stop();
    while (!conns_.empty()) drop(conns_.back()->socket);
    emit phonesChanged();
}

void PhoneServer::setCode(const QString& code) {
    if (code == code_) return;
    code_ = code;
    while (!conns_.empty()) drop(conns_.back()->socket);
    emit phonesChanged();
}

PhoneServer::Conn* PhoneServer::find(QTcpSocket* s) {
    for (auto& c : conns_)
        if (c->socket == s) return c.get();
    return nullptr;
}

void PhoneServer::drop(QTcpSocket* s) {
    const auto it = std::find_if(conns_.begin(), conns_.end(), [&](const auto& c) { return c->socket == s; });
    if (it == conns_.end()) return;
    const bool phone = (*it)->stream;
    conns_.erase(it);
    s->disconnect(this);
    s->abort();
    s->deleteLater();
    if (phone) emit phonesChanged();
}

void PhoneServer::accept() {
    while (QTcpSocket* s = server_.nextPendingConnection()) {
        if (!onHomeNetwork(s->peerAddress()) || conns_.size() >= kMaxConns) {
            s->abort();
            s->deleteLater();
            continue;
        }
        auto c = std::make_unique<Conn>();
        c->socket = s;
        c->opened.start();
        s->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        s->setReadBufferSize(kMaxHead + kMaxBody);
        connect(s, &QTcpSocket::readyRead, this, [this, s] {
            if (Conn* at = find(s)) read(*at);
        });
        connect(s, &QTcpSocket::disconnected, this, [this, s] { drop(s); });
        connect(s, &QTcpSocket::bytesWritten, this, [this, s] {
            Conn* at = find(s);
            if (!at) return;
            at->stuckSince = 0;
            if (at->stream && at->dirty && !gap_.isActive()) push();
        });
        QTimer::singleShot(kRequestTime, s, [this, s] {  // half a request, held open
            const Conn* at = find(s);
            if (at && !at->stream) drop(s);
        });
        conns_.push_back(std::move(c));
    }
}

void PhoneServer::read(Conn& c) {
    const QByteArray bytes = c.socket->readAll();
    received_ += bytes.size();
    if (c.answered) return;
    c.in += bytes;
    const qsizetype end = c.in.indexOf("\r\n\r\n");
    if (end < 0 ? c.in.size() > kMaxHead : end > kMaxHead) return reply(c, 431, "text/plain", "Too much");
    if (end < 0) return;
    const QList<QByteArray> lines = c.in.left(end).split('\n');
    const QList<QByteArray> first = lines[0].trimmed().split(' ');
    if (first.size() != 3 || !first[2].startsWith("HTTP/1.")) return reply(c, 400, "text/plain", "Bad request");
    QList<QPair<QByteArray, QByteArray>> headers;
    qint64 length = 0;
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const qsizetype colon = lines[i].indexOf(':');
        if (colon <= 0) return reply(c, 400, "text/plain", "Bad request");
        headers.append({lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed()});
        if (headers.back().first == "transfer-encoding") return reply(c, 411, "text/plain", "Length required");
        if (headers.back().first == "content-length") {
            bool ok = false;
            length = headers.back().second.toLongLong(&ok);
            if (!ok || length < 0) return reply(c, 400, "text/plain", "Bad request");
        }
    }
    if (length > kMaxBody) return reply(c, 413, "text/plain", "Too much");
    if (c.in.size() < end + 4 + length) return;  // the rest is on its way
    const QByteArray body = c.in.mid(end + 4, length);
    c.in.clear();
    QByteArray path = first[1];
    if (const qsizetype q = path.indexOf('?'); q >= 0) path.truncate(q);
    handle(c, first[0], path, headers, body);
}

void PhoneServer::handle(Conn& c, const QByteArray& method, const QByteArray& path,
                         const QList<QPair<QByteArray, QByteArray>>& headers, const QByteArray& body) {
    const auto header = [&](const char* name) {
        for (const auto& [k, v] : headers)
            if (k == name) return v;
        return QByteArray();
    };
    if (path.startsWith("/api/")) {
        if (code_.isEmpty() || !sameText(header("authorization"), "Bearer " + code_.toLatin1()))
            return reply(c, 401, "application/json", R"({"error":"code"})");
        if (path == "/api/stream") return method == "POST" ? openStream(c, body) : reply(c, 405, "text/plain", "POST only");
        if (method != "GET") return reply(c, 405, "text/plain", "GET only");
        if (path == "/api/ping") return reply(c, 200, "application/json", "{}");
        if (path == "/api/catalog") return reply(c, 200, "application/json", json(catalog ? catalog() : QJsonObject{}));
        if (path.startsWith("/api/map/") && map)
            if (const QByteArray m = map(QString::fromLatin1(path.mid(9))); !m.isEmpty()) return reply(c, 200, "application/json", m);
        return reply(c, 404, "text/plain", "Not found");
    }
    if (method != "GET" && method != "HEAD") return reply(c, 405, "text/plain", "GET only");
    for (const File& f : kFiles)
        if (path == f.path) return file(c, ":/phone/" + QString::fromLatin1(f.name), f.type, header("range"), method == "HEAD");
    if (path.startsWith("/sound/") && path.endsWith(".wav") && sound) {
        const QList<QByteArray> parts = path.mid(7).chopped(4).split('/');
        if (parts.size() == 2)
            if (const QString f = sound(QString::fromLatin1(parts[0]), QString::fromLatin1(parts[1])); !f.isEmpty())
                return file(c, f, "audio/wav", header("range"), method == "HEAD");
    }
    reply(c, 404, "text/plain", "Not found");
}

void PhoneServer::alert(const QJsonObject& a) {
    for (auto& c : conns_)
        if (c->stream && c->socket->bytesToWrite() <= kBehind) write(*c, sse({{"now", now()}, {"alert", a}}));
}

void PhoneServer::write(Conn& c, const QByteArray& bytes) {
    if (!c.stuckSince) c.stuckSince = now();
    sent_ += bytes.size();
    c.socket->write(bytes);
}

void PhoneServer::reply(Conn& c, int status, const QByteArray& type, const QByteArray& body, const QByteArray& extra) {
    static const std::pair<int, const char*> kReasons[] = {
        {200, "OK"}, {206, "Partial Content"}, {400, "Bad Request"}, {401, "Unauthorized"}, {404, "Not Found"},
        {405, "Method Not Allowed"}, {411, "Length Required"}, {413, "Content Too Large"}, {416, "Range Not Satisfiable"},
        {431, "Request Header Fields Too Large"}, {503, "Service Unavailable"}};
    QByteArray reason = "Error";
    for (const auto& [code, text] : kReasons)
        if (code == status) reason = text;
    c.answered = true;
    c.in.clear();
    QByteArray head = "HTTP/1.1 " + QByteArray::number(status) + ' ' + reason + "\r\nContent-Type: " + type;
    if (!extra.contains("Content-Length:")) head += "\r\nContent-Length: " + QByteArray::number(body.size());
    head += "\r\nConnection: close\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
            "Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self'; "
            "media-src 'self'; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'\r\n";
    if (!extra.contains("Cache-Control:")) head += "Cache-Control: no-store\r\n";
    write(c, head + extra + "\r\n" + body);
    c.socket->disconnectFromHost();  // once it's all sent
}

void PhoneServer::file(Conn& c, const QString& path, const QByteArray& type, const QByteArray& range, bool head) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return reply(c, 404, "text/plain", "Not found");
    const QByteArray all = f.readAll();
    QByteArray extra = "Cache-Control: no-cache\r\nAccept-Ranges: bytes\r\n";
    // iPhones ask for a video in pieces, and won't play one from a server that can't do that.
    if (range.startsWith("bytes=") && !range.contains(',')) {
        const qsizetype dash = range.indexOf('-');
        bool ok = false;
        const qint64 from = range.mid(6, dash - 6).toLongLong(&ok);
        const QByteArray last = range.mid(dash + 1);
        const qint64 to = last.isEmpty() ? all.size() - 1 : std::min<qint64>(last.toLongLong(), all.size() - 1);
        if (dash < 6 || !ok || from < 0 || from > to)
            return reply(c, 416, type, {}, extra + "Content-Range: bytes */" + QByteArray::number(all.size()) + "\r\n");
        extra += "Content-Range: bytes " + QByteArray::number(from) + '-' + QByteArray::number(to) + '/' + QByteArray::number(all.size()) + "\r\n";
        if (head) extra += "Content-Length: " + QByteArray::number(to - from + 1) + "\r\n";
        return reply(c, 206, type, head ? QByteArray() : all.mid(from, to - from + 1), extra);
    }
    if (head) extra += "Content-Length: " + QByteArray::number(all.size()) + "\r\n";
    reply(c, 200, type, head ? QByteArray() : all, extra);
}

void PhoneServer::openStream(Conn& c, const QByteArray& body) {
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    const QString device = o.value("device").toString().left(40);
    // The same phone again (it locked, or changed its layout): its old connection may not know it's dead.
    for (size_t i = 0; i < conns_.size(); ++i)
        if (conns_[i].get() != &c && conns_[i]->stream && conns_[i]->device == device) {
            drop(conns_[i]->socket);
            break;
        }
    if (phones() >= kMaxPhones) return reply(c, 503, "application/json", R"({"error":"full"})");
    for (const auto& v : o.value("widgets").toArray()) {  // one by one: an unknown one keeps its place, empty
        if (c.widgets.size() >= static_cast<size_t>(widgets::kMaxWidgets)) break;
        const auto one = widgets::fromJson(QJsonObject{{"widgets", QJsonArray{v}}});
        if (one && !one->widgets.isEmpty()) c.widgets.emplace_back(one->widgets.front());
        else c.widgets.emplace_back(std::nullopt);
    }
    c.shown.resize(c.widgets.size());
    c.device = device;
    c.answered = c.stream = true;
    write(c, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\nConnection: close\r\n"
             "X-Content-Type-Options: nosniff\r\n\r\n");
    QTcpSocket* s = c.socket;
    emit phonesChanged();  // works out what its widgets need
    if (Conn* at = find(s)) update(*at);
}

void PhoneServer::update(Conn& c) {
    if (c.socket->bytesToWrite() > kBehind) {  // behind: it gets the newest once it's caught up
        c.dirty = true;
        return;
    }
    QJsonArray changed;
    for (size_t i = 0; i < c.widgets.size(); ++i) {
        if (!c.widgets[i] || !render) continue;
        const QJsonObject d = render(*c.widgets[i]);
        QByteArray j = json(d);
        if (j == c.shown[i]) continue;
        c.shown[i] = std::move(j);
        changed.append(QJsonObject{{"i", static_cast<int>(i)}, {"d", d}});
    }
    const bool first = !c.last.isValid();
    c.dirty = false;
    if (changed.isEmpty() && !first) return;
    c.last.start();
    write(c, sse({{"now", now()}, {"w", changed}}));
}

void PhoneServer::push() {
    for (auto& c : conns_) {
        if (!c->stream) continue;
        const qint64 wait = c->last.isValid() ? kMinGap - c->last.elapsed() : 0;
        if (wait <= 0) update(*c);
        else if (!gap_.isActive()) gap_.start(static_cast<int>(wait));
    }
}

void PhoneServer::beat() {
    std::vector<QTcpSocket*> gone;
    for (auto& c : conns_) {
        if (!c->stream) continue;
        if (c->socket->bytesToWrite() > 0 && c->stuckSince && now() - c->stuckSince > kStuck) gone.push_back(c->socket);
        else write(*c, sse({{"now", now()}}));
    }
    for (QTcpSocket* s : gone) drop(s);
}

int PhoneServer::phones() const {
    return static_cast<int>(std::count_if(conns_.begin(), conns_.end(), [](const auto& c) { return c->stream; }));
}

QList<widgets::Widget> PhoneServer::wanted() const {
    QList<widgets::Widget> out;
    for (const auto& c : conns_)
        for (const auto& w : c->widgets)
            if (w) out << *w;
    return out;
}

}  // namespace eqb::ui
