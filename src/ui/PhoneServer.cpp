#include "ui/PhoneServer.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QTcpSocket>

#include <algorithm>

namespace eqb::ui {

namespace {
constexpr int kMaxHead = 8 * 1024, kMaxBody = 64 * 1024;
constexpr int kMaxConns = 32;           // sockets at once, phones or not
constexpr int kRequestTime = 10000;     // ms to send a whole request
constexpr qint64 kBehind = 32 * 1024;   // unsent bytes past which a phone skips to the newest later
constexpr size_t kMaxSessions = 64;     // nonces kept
constexpr qint64 kStuck = 30000;        // ms without taking any data: gone

QByteArray json(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }

std::string_view view(const QByteArray& b) { return {b.constData(), static_cast<size_t>(b.size())}; }

struct File { const char *path, *name, *type; };
constexpr File kFiles[] = {
    {"/", "index.html", "text/html; charset=utf-8"},
    {"/app.js", "app.js", "text/javascript; charset=utf-8"},
    {"/hmac.js", "hmac.js", "text/javascript; charset=utf-8"},
    {"/seal.js", "seal.js", "text/javascript; charset=utf-8"},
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

std::optional<PhoneServer::Place> PhoneServer::pick(const QList<Place>& now, const QString& last) {
    if (now.isEmpty()) return std::nullopt;
    if (last.isEmpty()) return now.front();
    const QStringList parts = last.split('/');
    const QHostAddress was(parts[0]);
    for (const Place& p : now)
        if (p.address == was) return p;
    for (const Place& p : now)
        if (parts.size() == 2 && p.prefix == parts[1].toInt() && was.isInSubnet(p.address, p.prefix)) return p;
    return std::nullopt;
}

void PhoneServer::pretend() {
    pretend_ = true;
    code_ = QStringLiteral("Example-Not-A-Real-Key");
    place_ = {QHostAddress(QStringLiteral("192.168.1.20")), 24};
}

seal::Key PhoneServer::key(const QString& code, Way way, const QByteArray& nonce, const QByteArray& pages) {
    const QByteArray what = QByteArray("cohort phone 1\n") + (way == Way::ToComputer ? "to computer" : "to phone") + '\n' + nonce + '\n' + pages;
    const QByteArray made = QMessageAuthenticationCode::hash(what, code.toLatin1(), QCryptographicHash::Sha256);
    seal::Key out{};
    std::copy(made.begin(), made.end(), out.begin());
    return out;
}

QByteArray PhoneServer::hello() {
    if (sessions_.size() >= kMaxSessions)  // the one longest unused goes, those nobody proved first
        sessions_.erase(std::min_element(sessions_.begin(), sessions_.end(), [](const Session& a, const Session& b) {
            return a.proven != b.proven ? !a.proven : a.last < b.last;
        }));
    Session s;
    s.nonce = newCode().toLatin1();
    s.last = now();
    sessions_.push_back(s);
    return s.nonce;
}

// What it asks, if it could only have been sealed by a device with the code, for this very request.
PhoneServer::Auth PhoneServer::check(Conn& c, const QByteArray& header, const QByteArray& body, QByteArray* asked) {
    if (code_.isEmpty() || !header.startsWith("Cohort ")) return Auth::Code;
    const QList<QByteArray> parts = header.mid(7).split('.');
    if (parts.size() != 3 || parts[1].size() < 16 || parts[1].size() > 64) return Auth::Code;
    const auto s = std::find_if(sessions_.begin(), sessions_.end(), [&](const Session& x) { return x.nonce == parts[0]; });
    if (s == sessions_.end()) return Auth::Nonce;  // Cohort's restarted, say: the page asks for another
    if (s->proven && s->pages != parts[1]) return Auth::Nonce;  // one page each
    bool ok = false;
    const quint64 n = parts[2].toULongLong(&ok);
    if (!ok || !n) return Auth::Code;
    const auto text = seal::open(s->proven ? s->in : key(code_, Way::ToComputer, parts[0], parts[1]), n, 0, view(body));
    if (!text) return Auth::Code;
    // Once each. (Two sent together may arrive the other way round.)
    if (n > s->top) {
        const quint64 by = n - s->top;
        s->seen = by >= 64 ? 0 : s->seen << by;
        s->top = n;
    } else if (s->top - n >= 64) return Auth::Nonce;
    const quint64 bit = quint64(1) << (s->top - n);
    if (s->seen & bit) return Auth::Nonce;
    s->seen |= bit;
    if (!s->proven) {
        s->proven = true;
        s->pages = parts[1];
        s->in = key(code_, Way::ToComputer, parts[0], parts[1]);
        s->out = key(code_, Way::ToPhone, parts[0], parts[1]);
    }
    c.key = s->out;
    c.n = n;
    *asked = QByteArray(text->data(), static_cast<qsizetype>(text->size()));
    s->last = now();
    return Auth::Ok;
}

bool PhoneServer::start(const Place& at, quint16 port, QString* err) {
    if (pretend_) return pretendOn_ = true;
    if (running()) return true;
    place_ = at;
    for (int i = 0; i < 10; ++i)
        if (server_.listen(at.address, port ? static_cast<quint16>(port + i) : 0)) {
            sent_ = received_ = 0;
            beat_.start();
            return true;
        }
    if (err) *err = server_.errorString();
    return false;
}

void PhoneServer::stop() {
    pretendOn_ = false;
    sessions_.clear();
    server_.close();
    gap_.stop();
    beat_.stop();
    while (!conns_.empty()) drop(conns_.back()->socket);
    emit phonesChanged();
}

void PhoneServer::setCode(const QString& code) {
    if (code == code_ || pretend_) return;
    code_ = code;
    sessions_.clear();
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
        // From the network it's shared on, and no other this computer happens to be on.
        const bool close = s->peerAddress() == place_.address || s->peerAddress().isInSubnet(place_.address, place_.prefix);
        if (!close || !onHomeNetwork(s->peerAddress()) || conns_.size() >= kMaxConns) {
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
        if (path == "/api/hello" && method == "GET") return reply(c, 200, "application/json", json({{"nonce", QString::fromLatin1(hello())}}));
        QByteArray asked;
        switch (path == "/api/ask" && method == "POST" ? check(c, header("authorization"), body, &asked) : Auth::Code) {
            case Auth::Ok: return answer(c, asked, header("user-agent"));
            case Auth::Nonce: return reply(c, 401, "application/json", R"({"error":"nonce"})");
            case Auth::Code: return reply(c, 401, "application/json", R"({"error":"code"})");
        }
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

void PhoneServer::answer(Conn& c, const QByteArray& asked, const QByteArray& userAgent) {
    const QJsonObject o = QJsonDocument::fromJson(asked).object();
    const QString path = o.value("path").toString();
    if (path == "stream") return openStream(c, o.value("body").toObject(), userAgent);
    if (path == "ping") return tell(c, 200, "{}");
    if (path == "catalog") return tell(c, 200, json(catalog ? catalog() : QJsonObject{}));
    if (path.startsWith("layout/") && layout)
        if (const QJsonObject l = layout(path.mid(7)); !l.isEmpty()) return tell(c, 200, json(l));
    if (path.startsWith("map/") && map)
        if (const QByteArray m = map(path.mid(4)); !m.isEmpty()) return tell(c, 200, m);
    tell(c, 404, "{}");
}

void PhoneServer::tell(Conn& c, int status, const QByteArray& body) {
    const std::string shut = seal::close(*c.key, c.n, c.told++, view(QByteArray::number(status) + '\n' + body));
    reply(c, 200, "application/octet-stream", QByteArray(shut.data(), static_cast<qsizetype>(shut.size())));
}

void PhoneServer::send(Conn& c, const QJsonObject& event) {
    const std::string shut = seal::close(*c.key, c.n, c.told++, view(json(event)));
    write(c, "data: " + QByteArray(shut.data(), static_cast<qsizetype>(shut.size())).toBase64() + "\n\n");
}

void PhoneServer::alert(const QJsonObject& a) {
    for (auto& c : conns_)
        if (c->stream && c->socket->bytesToWrite() <= kBehind) send(*c, {{"now", now()}, {"alert", a}});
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

void PhoneServer::openStream(Conn& c, const QJsonObject& o, const QByteArray& userAgent) {
    const QString device = o.value("device").toString().left(40);
    // The same phone again (it locked, or changed its layout): its old connection may not know it's dead.
    for (size_t i = 0; i < conns_.size(); ++i)
        if (conns_[i].get() != &c && conns_[i]->stream && conns_[i]->device == device) {
            drop(conns_[i]->socket);
            break;
        }
    if (phones() >= kMaxPhones) return tell(c, 503, "{}");
    for (const auto& v : o.value("widgets").toArray()) {  // one by one: an unknown one keeps its place, empty
        if (c.widgets.size() >= static_cast<size_t>(widgets::kMaxWidgets)) break;
        const auto one = widgets::fromJson(QJsonObject{{"widgets", QJsonArray{v}}});
        if (one && !one->widgets.isEmpty()) c.widgets.emplace_back(one->widgets.front());
        else c.widgets.emplace_back(std::nullopt);
    }
    c.shown.resize(c.widgets.size());
    c.device = device;
    c.name = deviceName(userAgent, o.value("touch").toBool());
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
    send(c, {{"now", now()}, {"w", changed}});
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
        else send(*c, {{"now", now()}});
    }
    for (QTcpSocket* s : gone) drop(s);
}

QString PhoneServer::deviceName(const QByteArray& ua, bool touch) {
    const auto has = [&](const char* s) { return ua.contains(s); };
    const QString what = has("iPhone")                             ? QStringLiteral("iPhone")
                         : has("iPad") || (has("Macintosh") && touch) ? QStringLiteral("iPad")  // (it says it's a Mac)
                         : has("Android")                          ? (has("Mobile") ? tr("Android phone") : tr("Android tablet"))
                         : has("Windows")                          ? tr("Windows computer")
                         : has("Macintosh")                        ? QStringLiteral("Mac")
                         : has("CrOS")                             ? QStringLiteral("Chromebook")
                         : has("Linux")                            ? tr("Linux computer")
                                                                   : tr("Unknown device");
    // Each also claims to be those after it.
    static constexpr std::pair<const char*, const char*> kBrowsers[] = {
        {"Edg", "Edge"}, {"SamsungBrowser", "Samsung Internet"}, {"OPR/", "Opera"}, {"Firefox", "Firefox"}, {"FxiOS", "Firefox"},
        {"CriOS", "Chrome"}, {"Chrome", "Chrome"}, {"Safari", "Safari"}};
    for (const auto& [mark, name] : kBrowsers)
        if (has(mark)) return QStringLiteral("%1 (%2)").arg(what, QString::fromLatin1(name));
    return what;
}

QList<PhoneServer::Device> PhoneServer::devices() const {
    QList<Device> out;
    for (const auto& c : conns_)
        if (c->stream) out << Device{c->name, c->socket->peerAddress().toString()};
    return out;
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
