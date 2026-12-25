// The phone view's server, spoken to over a real socket, and the QR code's shape.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTcpSocket>

#include "check.h"
#include "ui/HomeNetwork.h"
#include "ui/PhoneServer.h"
#include "ui/Qr.h"

using namespace eqb::ui;

namespace {
void app() {
    static int argc = 1;
    static char name[] = "tests";
    static char* argv[] = {name, nullptr};
    if (!QCoreApplication::instance()) new QCoreApplication(argc, argv);
}

template <class F> bool until(F&& f, int ms = 3000) {
    QElapsedTimer t;
    t.start();
    while (!f() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    return f();
}

// A page's visit: the numbers both sides picked, and the keys those and the code make.
struct Visit {
    QByteArray nonce, pages;
    eqb::seal::Key out{}, in{};
};
std::string_view view(const QByteArray& b) { return {b.constData(), static_cast<size_t>(b.size())}; }

// A request with what's needed to read its answer.
struct Asked {
    QByteArray request;
    Visit visit;
    int n = 0;
};

struct Client {
    QTcpSocket s;
    QByteArray in;
    Visit visit;
    int n = 0;
    Client(const PhoneServer& server, const QByteArray& request) {
        s.connectToHost(QHostAddress::LocalHost, server.port());
        until([&] { return s.state() == QAbstractSocket::ConnectedState; });
        s.write(request);
    }
    Client(const PhoneServer& server, const Asked& a) : Client(server, a.request) { visit = a.visit, n = a.n; }
    // What was sealed in the answer so far: a reply, or a stream's events one after the other.
    QByteArray plain() const {
        const qsizetype end = in.indexOf("\r\n\r\n");
        if (!n || end < 0) return {};
        const auto open = [&](const QByteArray& shut, quint32 at) {
            const auto t = eqb::seal::open(visit.in, static_cast<uint64_t>(n), at, view(shut));
            return t ? QByteArray(t->data(), static_cast<qsizetype>(t->size())) : QByteArray();
        };
        if (!in.contains("text/event-stream")) return open(in.mid(end + 4), 0);
        QByteArray out;
        quint32 at = 0;
        for (qsizetype from = end + 4, to; (to = in.indexOf("\n\n", from)) >= 0; from = to + 2)
            out += "data: " + open(QByteArray::fromBase64(in.mid(from + 6, to - from - 6)), at++) + '\n';
        return out;
    }
    bool has(const QByteArray& what) {
        return until([&] { in += s.readAll(); return in.contains(what) || plain().contains(what); });
    }
    bool closed() {
        return until([&] { in += s.readAll(); return s.state() == QAbstractSocket::UnconnectedState; });
    }
};

QByteArray get(const QByteArray& path, const QByteArray& more = {}) { return "GET " + path + " HTTP/1.1\r\nHost: x\r\n" + more + "\r\n"; }
const PhoneServer::Place kHere{QHostAddress(QHostAddress::LocalHost), 8};

QByteArray nonce(const PhoneServer& server) {
    Client c(server, get("/api/hello"));
    CHECK(c.has("\"}") && c.closed());
    return QJsonDocument::fromJson(c.in.mid(c.in.indexOf("\r\n\r\n") + 4)).object()["nonce"].toString().toLatin1();
}
Visit visit(const PhoneServer& server, const QByteArray& code = "secret") {
    Visit v{nonce(server), PhoneServer::newCode().toLatin1(), {}, {}};
    v.out = PhoneServer::key(QString::fromLatin1(code), PhoneServer::Way::ToComputer, v.nonce, v.pages);
    v.in = PhoneServer::key(QString::fromLatin1(code), PhoneServer::Way::ToPhone, v.nonce, v.pages);
    return v;
}
Asked post(const Visit& v, int n, const QByteArray& text, const QByteArray& method = "POST", const QByteArray& to = "/api/ask") {
    const std::string shut = eqb::seal::close(v.out, static_cast<uint64_t>(n), 0, view(text));
    return {method + ' ' + to + " HTTP/1.1\r\nHost: x\r\nAuthorization: Cohort " + v.nonce + '.' + v.pages + '.' + QByteArray::number(n) +
                "\r\nContent-Length: " + QByteArray::number(shut.size()) + "\r\n\r\n" + QByteArray(shut.data(), static_cast<qsizetype>(shut.size())),
            v, n};
}
Asked ask(const Visit& v, int n, const QByteArray& path, const QByteArray& body = "{}") { return post(v, n, "{\"path\":\"" + path + "\",\"body\":" + body + "}"); }
Asked ask(const PhoneServer& server, const QByteArray& path, const QByteArray& code = "secret") { return ask(visit(server, code), 1, path); }
Asked stream(const PhoneServer& server, const QByteArray& body, const QByteArray& code = "secret") { return ask(visit(server, code), 1, "stream", body); }
}  // namespace

TEST(phone_server_needs_the_code) {
    app();
    PhoneServer server;
    CHECK(!server.running());  // off until asked
    server.setCode("secret");
    QString err;
    CHECK(server.start(kHere, 0, &err));
    server.catalog = [] { return QJsonObject{{"mine", 1}}; };
    CHECK(Client(server, get("/api/ask")).has("401"));
    CHECK(Client(server, get("/api/catalog?code=secret")).has("401"));
    CHECK(Client(server, get("/api/ask", "Authorization: Bearer secret\r\n")).has("401"));  // the code itself is no way in
    CHECK(Client(server, ask(server, "catalog", "secreT")).has("401"));
    CHECK(Client(server, stream(server, "{}", "nope")).has("401"));
    const Asked asked = ask(server, "catalog");
    CHECK(!asked.request.contains("secret"));
    Client good(server, asked);
    CHECK(good.has("200\n{\"mine\":1}"));
    CHECK(good.closed());
    server.setCode("");  // no code: nobody, not everybody
    CHECK(Client(server, ask(server, "ping", "")).has("401"));
}

TEST(phone_nothing_readable_on_the_network) {
    app();
    PhoneServer server;
    server.setCode("secret");
    server.catalog = [] { return QJsonObject{{"layout", "Raid night"}}; };
    server.map = [](const QString& key) { return key == "gukbottom" ? QByteArray("{\"zone\":\"Lower Guk\"}") : QByteArray(); };
    server.render = [](const widgets::Widget& w) { return QJsonObject{{"text", w.text}, {"who", "Brannock"}}; };
    CHECK(server.start(kHere, 0, nullptr));
    const Asked map = ask(server, "map/gukbottom"), live = stream(server, R"({"device":"tablet","widgets":[{"type":"note","text":"my note"}]})");
    for (const char* mine : {"gukbottom", "map", "ask\"", "tablet", "my note", "secret"}) CHECK(!map.request.contains(mine) && !live.request.contains(mine));
    Client a(server, map), b(server, ask(server, "catalog")), c(server, ask(server, "map/nowhere")), d(server, live);
    CHECK(a.has("Lower Guk") && b.has("Raid night") && c.has("404\n") && d.has("Brannock"));
    server.alert({{"text", "Mez broke"}});
    CHECK(d.has("Mez broke"));
    for (const char* mine : {"Lower Guk", "Raid night", "Brannock", "my note", "Mez broke", "404", "\"now\""})
        for (const Client* on : {&a, &b, &c, &d}) CHECK(!on->in.contains(mine));
    // The same answer never looks the same twice, and the wrong code opens none of it.
    Client again(server, ask(server, "catalog"));
    CHECK(again.has("Raid night") && b.closed() && again.closed());
    CHECK(again.in.right(20) != b.in.right(20));
    again.visit.in = PhoneServer::key("secreT", PhoneServer::Way::ToPhone, again.visit.nonce, again.visit.pages);
    CHECK(again.plain().isEmpty());
    // Each direction has its own key: a request sent back isn't an answer.
    CHECK(map.visit.in != map.visit.out);
    // A stream's events only open in their own place: none can be dropped, repeated or swapped.
    const qsizetype from = d.in.indexOf("data: ") + 6, to = d.in.indexOf("\n\n", from);
    const QByteArray first = QByteArray::fromBase64(d.in.mid(from, to - from));
    CHECK(eqb::seal::open(live.visit.in, 1, 0, view(first)));
    CHECK(!eqb::seal::open(live.visit.in, 1, 1, view(first)));
}

TEST(phone_overheard_requests_are_no_use) {
    app();
    PhoneServer server;
    server.setCode("secret");
    CHECK(server.start(kHere, 0, nullptr));
    const Asked asked = ask(server, "ping");
    CHECK(Client(server, asked).has("200\n{}"));
    CHECK(Client(server, asked).has("{\"error\":\"nonce\"}"));  // again, word for word
    const Visit v = visit(server);
    Asked changed = ask(v, 1, "ping");
    changed.request.back() = static_cast<char>(changed.request.back() ^ 1);
    CHECK(Client(server, changed).has("\"code\""));
    changed = ask(v, 1, "ping");
    changed.request.replace(v.pages + ".1\r\n", v.pages + ".2\r\n");  // as if it were another
    CHECK(Client(server, changed).has("\"code\""));
    // Two at once may arrive out of order; each still counts once, and an old one doesn't.
    CHECK(Client(server, ask(v, 5, "ping")).has("200\n{}"));
    CHECK(Client(server, ask(v, 4, "ping")).has("200\n{}"));
    CHECK(Client(server, ask(v, 4, "ping")).has("401"));
    CHECK(Client(server, ask(v, 200, "ping")).has("200\n{}"));
    CHECK(Client(server, ask(v, 6, "ping")).has("401"));
    Visit other = v;  // the same nonce with another page's number: that's somebody else's visit
    other.pages = PhoneServer::newCode().toLatin1();
    other.out = PhoneServer::key("secret", PhoneServer::Way::ToComputer, other.nonce, other.pages);
    CHECK(Client(server, ask(other, 201, "ping")).has("\"nonce\""));
    // Someone asking for nonces by the hundred doesn't push a paired phone's out.
    for (int i = 0; i < 100; ++i) nonce(server);
    CHECK(Client(server, ask(v, 201, "ping")).has("200\n{}"));
    server.stop();  // turned off and on: every request before is worth nothing
    CHECK(server.start(kHere, 0, nullptr));
    CHECK(Client(server, ask(v, 202, "ping")).has("\"nonce\""));
}

TEST(phone_listens_on_one_network) {
    app();
    using Place = PhoneServer::Place;
    const Place home{QHostAddress("192.168.1.7"), 24}, moved{QHostAddress("192.168.1.90"), 24}, vpn{QHostAddress("10.8.0.2"), 24};
    CHECK(PhoneServer::pick({home, vpn}, {}) == home);              // never shared: the likeliest
    CHECK(PhoneServer::pick({home, vpn}, vpn.text()) == vpn);       // where you chose
    CHECK(PhoneServer::pick({vpn, moved}, home.text()) == moved);   // a new address on the same network
    CHECK(!PhoneServer::pick({vpn}, home.text()));                  // another network: not without asking
    CHECK(!PhoneServer::pick({}, {}));
    PhoneServer server;
    CHECK(server.start(kHere, 0, nullptr));
    QTcpSocket other;  // this computer again, at an address it isn't shared on
    other.connectToHost(QHostAddress("127.0.0.2"), server.port());
    CHECK(!until([&] { return other.state() == QAbstractSocket::ConnectedState; }, 300));
    server.stop();
    // The right address, but a caller from outside its network: hung up on.
    CHECK(server.start({QHostAddress(QHostAddress::LocalHost), 32}, 0, nullptr));
    QTcpSocket caller;
    if (!caller.bind(QHostAddress("127.0.0.2"))) return;  // (a Mac has only 127.0.0.1)
    caller.connectToHost(QHostAddress::LocalHost, server.port());
    until([&] { return caller.state() == QAbstractSocket::ConnectedState; }, 500);
    caller.write(get("/"));
    CHECK(until([&] { return caller.state() == QAbstractSocket::UnconnectedState; }));
    CHECK(!caller.readAll().contains("200 OK"));
}

TEST(phone_screenshots_show_no_real_code) {
    app();
    PhoneServer server;
    server.setCode("my-real-pairing-code-1");
    server.pretend();
    server.setCode("my-real-pairing-code-2");
    CHECK(!server.running());
    CHECK(server.start({}, 0, nullptr));
    CHECK(server.running());
    CHECK(!server.code().contains("real-pairing"));
    CHECK_EQ(server.code().size(), qsizetype(22));  // (as long as a real one: the picture looks the same)
    CHECK(server.place().address == QHostAddress("192.168.1.20"));
    CHECK(!server.listening());  // no port is open
    server.stop();
    CHECK(!server.running());
}

TEST(phone_server_files) {
    app();
    PhoneServer server;
    server.start(kHere, 0, nullptr);
    Client page(server, get("/"));
    CHECK(page.has("</html>"));
    CHECK(page.in.contains("Content-Security-Policy: default-src 'none'"));
    CHECK(Client(server, get("/../../etc/passwd")).has("404"));
    CHECK(Client(server, get("/app.js%00.css")).has("404"));
    CHECK(Client(server, "DELETE / HTTP/1.1\r\n\r\n").has("405"));
    Client part(server, get("/awake.mp4", "Range: bytes=0-1\r\n"));  // how an iPhone asks first
    CHECK(part.has("206 Partial"));
    CHECK(part.closed());
    CHECK(part.in.contains("Content-Range: bytes 0-1/"));
    CHECK(part.in.contains("Content-Length: 2\r\n"));
    CHECK(Client(server, get("/awake.mp4", "Range: bytes=999999-\r\n")).has("416"));
}

TEST(phone_server_refuses_nonsense) {
    app();
    PhoneServer server;
    server.setCode("secret");
    server.start(kHere, 0, nullptr);
    CHECK(Client(server, "hello\r\n\r\n").has("400"));
    CHECK(Client(server, get("/", "no colon\r\n")).has("400"));
    CHECK(Client(server, "GET / HTTP/1.1\r\nX: " + QByteArray(20000, 'a')).has("431"));
    CHECK(Client(server, "POST /api/stream HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n").has("413"));
    CHECK(Client(server, "POST /api/stream HTTP/1.1\r\nContent-Length: -5\r\n\r\n").has("400"));
    CHECK(Client(server, "POST /api/stream HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n").has("411"));
    CHECK(Client(server, post(visit(server), 1, "not json")).has("404\n"));
    Client junk(server, stream(server, "[]"));
    CHECK(junk.has("text/event-stream"));  // a phone with nothing on it
}

TEST(phone_stream_sends_what_changed) {
    app();
    PhoneServer server;
    server.setCode("secret");
    server.start(kHere, 0, nullptr);
    int kills = 1;
    server.render = [&](const widgets::Widget& w) {
        return w.type == widgets::Type::Note ? QJsonObject{{"text", w.text}} : QJsonObject{{"kills", kills}};
    };
    Client phone(server, stream(server, R"({"device":"a","widgets":[{"type":"stats"},{"type":"no such"},{"type":"note","text":"hi"}]})"));
    CHECK(phone.has("\"text\":\"hi\""));
    CHECK(phone.plain().contains(R"({"d":{"kills":1},"i":0})"));
    CHECK(phone.plain().contains(R"("i":2)"));  // the unknown one keeps its place
    CHECK_EQ(server.phones(), 1);
    CHECK_EQ(server.wanted().size(), qsizetype(2));
    const QByteArray before = phone.plain();
    server.push();  // nothing new: nothing sent
    until([] { return false; }, 400);
    phone.in += phone.s.readAll();
    CHECK(phone.plain() == before);
    for (kills = 2; kills < 20; ++kills) server.push();  // a flurry: the last is what arrives
    kills = 20;
    server.push();
    CHECK(phone.has(R"("kills":20)"));
    const QByteArray since = phone.plain().mid(before.size());
    CHECK(!since.contains("\"text\""));
    CHECK(since.count("data: ") <= 2);

    Client again(server, stream(server, R"({"device":"a","widgets":[]})"));  // the same phone, back: the old one's dropped
    CHECK(again.has("data: "));
    CHECK(phone.closed());
    CHECK_EQ(server.phones(), 1);
    Client b(server, stream(server, R"({"device":"b"})")), c(server, stream(server, R"({"device":"c"})")), d(server, stream(server, R"({"device":"d"})"));
    CHECK(b.has("data: ") && c.has("data: ") && d.has("data: "));
    CHECK(Client(server, stream(server, R"({"device":"e"})")).has("503\n"));
    server.setCode(PhoneServer::newCode());  // unpaired
    CHECK(b.closed());
    CHECK_EQ(server.phones(), 0);
    CHECK(server.bytesSent() > 0 && server.bytesReceived() > 0);
    server.stop();
    CHECK(!server.running());
}

TEST(phone_alerts_maps_and_sounds) {
    app();
    PhoneServer server;
    server.setCode("secret");
    QString err;
    CHECK(server.start(kHere, 0, &err));
    server.map = [](const QString& key) { return key == "gukbottom" ? QByteArray("{\"key\":1}") : QByteArray(); };
    server.sound = [](const QString& pack, const QString& id) { return pack == "day" && id == "alert" ? QString(":/phone/app.css") : QString(); };
    server.layout = [](const QString& id) { return id == "abc" ? QJsonObject{{"name", "Mine"}} : QJsonObject(); };
    CHECK(Client(server, get("/api/map/gukbottom")).has("401"));  // which zone you're in is yours
    CHECK(Client(server, ask(server, "map/gukbottom")).has("{\"key\":1}"));
    CHECK(Client(server, ask(server, "map/../secrets")).has("404"));
    CHECK(Client(server, get("/api/layout/abc")).has("401"));
    CHECK(Client(server, ask(server, "layout/abc")).has("Mine"));
    CHECK(Client(server, ask(server, "layout/xyz")).has("404"));
    CHECK(Client(server, get("/sound/day/alert.wav")).has("audio/wav"));
    CHECK(Client(server, get("/sound/day/alert.wav", "Range: bytes=0-1\r\n")).has("206"));
    for (const char* bad : {"/sound/alert.wav", "/sound/day/nope.wav", "/sound/../day/alert.wav", "/sound/day/.wav"}) CHECK(Client(server, get(bad)).has("404"));
    Client phone(server, stream(server, R"({"device":"a","widgets":[]})"));
    CHECK(phone.has("text/event-stream"));
    CHECK(until([&] { return server.phones() == 1; }));
    server.alert({{"text", "Mez broke"}});
    CHECK(phone.has(R"("alert":{"text":"Mez broke"})"));
}

TEST(phone_home_network_only) {
    for (const char* a : {"127.0.0.1", "10.1.1.64", "172.16.0.9", "172.31.255.1", "192.168.1.5", "::ffff:192.168.1.5", "fe80::1", "fd12::1", "::1"})
        CHECK(PhoneServer::onHomeNetwork(QHostAddress(a)));
    for (const char* a : {"8.8.8.8", "172.32.0.1", "192.169.0.1", "::ffff:8.8.8.8", "2001:db8::1", "100.64.0.1"})
        CHECK(!PhoneServer::onHomeNetwork(QHostAddress(a)));
    CHECK_EQ(PhoneServer::newCode().size(), qsizetype(22));
    CHECK(PhoneServer::newCode() != PhoneServer::newCode());
}

TEST(qr_code_shape) {
    CHECK_EQ(qr::encode("http://10.1.1.64").size, 25);
    CHECK_EQ(qr::encode(QByteArray(106, 'x')).size, 41);
    CHECK_EQ(qr::encode(QByteArray(107, 'x')).size, 0);
    if (const char* out = std::getenv("EQB_QR_OUT")) {  // for a real scanner to read
        for (int n : {5, 14, 20, 26, 40, 42, 52, 62, 70, 84, 95, 106}) {
            const qr::Code c = qr::encode(("http://10.1.1.64:8642/#" + QByteArray(200, 'k')).left(n));
            std::ofstream f(std::string(out) + "/" + std::to_string(n) + ".pbm");
            f << "P1\n" << c.size + 8 << ' ' << c.size + 8 << '\n';
            for (int y = -4; y < c.size + 4; ++y)
                for (int x = -4; x < c.size + 4; ++x) f << (x >= 0 && y >= 0 && x < c.size && y < c.size && c.at(x, y)) << ' ';
        }
    }
}

TEST(phone_gives_out_nothing_else) {
    app();
    PhoneServer server;
    server.setCode("secret");
    server.catalog = [] { return QJsonObject(); };
    server.layout = [](const QString&) { return QJsonObject(); };
    server.map = [](const QString&) { return QByteArray(); };
    server.sound = [](const QString&, const QString&) { return QString(); };
    CHECK(server.start(kHere, 0, nullptr));
    for (const char* p : {"/settings.ini", "/triggers.json", "/cohort-eql.sqlite", "/Logs/", "/Logs/eqlog_Me_server.txt", "/Me_server-Inventory.txt",
                          "/api/settings", "/api/log", "/api/logs", "/api/chat", "/api/inventory", "/api/keys", "/api/layout/../settings", "/api/map/../../settings.ini",
                          "/sound/../settings.wav", "/sound/day/..%2f..%2fsettings.wav", "/file:///etc/passwd", "//etc/passwd", "/phone/app.js", "/:/phone/app.js"}) {
        CHECK(Client(server, get(p)).has(QByteArray(p).startsWith("/api/") ? "401" : "404"));
        CHECK(Client(server, ask(server, p)).has("404\n"));
        if (QByteArray(p).startsWith("/api/")) CHECK(Client(server, ask(server, QByteArray(p).mid(5))).has("404\n"));
    }
}

TEST(home_network_by_its_router) {
    using namespace eqb::ui::home;
    using Place = PhoneServer::Place;
    CHECK(tidyMac("0:1B:c:3:4").isEmpty());
    CHECK(tidyMac("0:1B:c:3:4:5") == QString("00:1b:0c:03:04:05"));
    CHECK(tidyMac("00-1B-0C-03-04-05") == QString("00:1b:0c:03:04:05"));
    CHECK(tidyMac("00:00:00:00:00:00") == QString());
    const Place mine{QHostAddress("10.1.1.64"), 24}, vpn{QHostAddress("10.8.0.2"), 24};
    const QByteArray route = "Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\tMask\n"
                             "tun0\t00000000\t00000000\t0001\t0\t0\t50\t00000000\neno1\t00000000\t0101010A\t0003\t0\t0\t100\t00000000\n";
    if (Q_BYTE_ORDER == Q_LITTLE_ENDIAN) CHECK(gatewayFromProc(route, mine) == QHostAddress("10.1.1.1"));
    CHECK(gatewayFromProc(route, vpn).isNull());
    CHECK(macFromProc("IP address HW type Flags HW address Mask Device\n10.1.1.10 0x1 0x2 aa:aa:aa:aa:aa:aa * e\n10.1.1.1 0x1 0x2 aa:bb:cc:00:11:22 * e\n", QHostAddress("10.1.1.1")) == QString("aa:bb:cc:00:11:22"));
    const QByteArray mac = "  NetworkSignature : IPv4.Router=10.8.0.1;IPv4.RouterHardwareAddress=de:ad:be:ef:00:01\n"
                           "  NetworkSignature : IPv4.Router=10.1.1.1;IPv4.RouterHardwareAddress=a:bb:cc:0:11:22\n";
    CHECK(routerFromScutil(mac, mine) == QString("0a:bb:cc:00:11:22"));
    CHECK(routerFromScutil(mac, {QHostAddress("192.168.1.5"), 24}).isEmpty());
    CHECK(routerFromScutil("  NetworkSignature : VPN.RemoteAddress=1.2.3.4\n", mine).isEmpty());

    const QString router = "aa:bb:cc:00:11:22", hotels = "de:ad:be:ef:00:01";
    CHECK(known({{mine, router}}, router, mine.text()));
    CHECK(!known({{mine, hotels}}, router, mine.text()));  // the very same address, somewhere else
    CHECK(!known({{mine, {}}}, router, mine.text()));      // can't tell: no
    CHECK(!known({{mine, {}}}, {}, mine.text()));
    CHECK(known({{mine, {}}}, {}, {}, mine.text()));       // ...unless you've just said so
    CHECK(!known({{mine, hotels}}, {}, {}, mine.text()));
    const Place moved{QHostAddress("10.1.1.90"), 24};
    CHECK(known({{vpn, {}}, {moved, router}}, router, mine.text())->place == moved);
    int misses = 0;
    CHECK(still({{mine, router}}, {mine, router}, misses));
    CHECK(still({{mine, {}}}, {mine, router}, misses));    // forgotten for a moment
    CHECK(!still({{mine, {}}}, {mine, router}, misses));   // ...or not
    CHECK(still({{mine, router}}, {mine, router}, misses));
    CHECK(!still({{mine, hotels}}, {mine, router}, misses));
    CHECK(!still({{moved, router}}, {mine, router}, misses));  // (it's picked up again at the new address)
    CHECK(!still({}, {mine, router}, misses));
}

TEST(phone_can_only_look) {
    app();
    PhoneServer server;
    server.setCode("secret");
    server.catalog = [] { return QJsonObject{{"mine", 1}}; };
    CHECK(server.start(kHere, 0, nullptr));
    for (const char* path : {"/api/ask", "/api/catalog", "/api/stream", "/api/settings"})
        for (const char* method : {"PUT", "DELETE", "PATCH", "OPTIONS", "GET"}) {
            CHECK(Client(server, QByteArray(method) + ' ' + path + " HTTP/1.1\r\nContent-Length: 2\r\n\r\n{}").has("401"));
            CHECK(Client(server, post(visit(server), 1, R"({"path":"catalog"})", method, path)).has("401"));  // paired, and still no
        }
    // The one way in only knows how to answer.
    for (const char* path : {"", "settings", "save", "layout", "layout/", "map/", "delete", "triggers", "catalog/"}) CHECK(Client(server, ask(server, path)).has("404\n"));
    for (const char* method : {"POST", "PUT", "DELETE"}) CHECK(Client(server, QByteArray(method) + " / HTTP/1.1\r\nContent-Length: 2\r\n\r\n{}").has("405"));
}

TEST(phone_says_what_is_connected) {
    const auto name = [](const char* ua, bool touch = true) { return PhoneServer::deviceName(ua, touch); };
    const char* mac = "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/27.0 Safari/605.1.15";
    CHECK(name("Mozilla/5.0 (iPhone; CPU iPhone OS 18_7 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/27.0 Mobile/15E148 Safari/604.1") == "iPhone (Safari)");
    CHECK(name("Mozilla/5.0 (iPhone; CPU iPhone OS 18_7 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) CriOS/140.0 Mobile/15E148 Safari/604.1") == "iPhone (Chrome)");
    CHECK(name(mac) == "iPad (Safari)");
    CHECK(name(mac, false) == "Mac (Safari)");
    CHECK(name("Mozilla/5.0 (Linux; Android 10; K) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/140.0.0.0 Mobile Safari/537.36") == "Android phone (Chrome)");
    CHECK(name("Mozilla/5.0 (Linux; Android 10; K) AppleWebKit/537.36 (KHTML, like Gecko) SamsungBrowser/28.0 Chrome/130.0.0.0 Safari/537.36") == "Android tablet (Samsung Internet)");
    CHECK(name("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/140.0.0.0 Safari/537.36 Edg/140.0") == "Windows computer (Edge)");
    CHECK(name("<img src=x>") == "Unknown device");  // nothing it says is repeated
    app();
    PhoneServer server;
    server.setCode("secret");
    CHECK(server.start(kHere, 0, nullptr));
    CHECK(server.devices().isEmpty());
    {
        const auto from = [](Asked a, const QByteArray& browser) {
            a.request.replace("Host: x\r\n", "Host: x\r\nUser-Agent: " + browser + "\r\n");
            return a;
        };
        Client phone(server, from(stream(server, R"({"device":"a","touch":true})"), mac));
        CHECK(phone.has("data: "));
        CHECK_EQ(server.devices().size(), qsizetype(1));
        CHECK(server.devices().front().name == "iPad (Safari)" && server.devices().front().address == "127.0.0.1");
        Client other(server, from(stream(server, R"({"device":"b","touch":true})"), "(iPhone) CriOS/140.0 Safari"));
        CHECK(other.has("data: "));
        CHECK_EQ(server.devices().size(), qsizetype(2));
        CHECK(server.devices().back().name == "iPhone (Chrome)");
    }
    CHECK(until([&] { return server.devices().isEmpty(); }));
}
