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

struct Client {
    QTcpSocket s;
    QByteArray in;
    explicit Client(const PhoneServer& server, const QByteArray& request) {
        s.connectToHost(QHostAddress::LocalHost, server.port());
        until([&] { return s.state() == QAbstractSocket::ConnectedState; });
        s.write(request);
    }
    bool has(const QByteArray& what) {
        return until([&] { in += s.readAll(); return in.contains(what); });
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
QByteArray header(const QByteArray& nonce, int n, const QByteArray& method, const QByteArray& path, const QByteArray& body, const QByteArray& code) {
    const QByteArray i = QByteArray::number(n);
    return "Authorization: Cohort " + nonce + '.' + i + '.' + PhoneServer::sign(QString::fromLatin1(code), nonce, i, method, path, body) + "\r\n";
}
QByteArray signedGet(const PhoneServer& server, const QByteArray& path, const QByteArray& code = "secret") {
    return get(path, header(nonce(server), 1, "GET", path, {}, code));
}
QByteArray stream(const PhoneServer& server, const QByteArray& body, const QByteArray& code = "secret") {
    return "POST /api/stream HTTP/1.1\r\nHost: x\r\n" + header(nonce(server), 1, "POST", "/api/stream", body, code) +
           "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
}
}  // namespace

TEST(phone_server_needs_the_code) {
    app();
    PhoneServer server;
    CHECK(!server.running());  // off until asked
    server.setCode("secret");
    QString err;
    CHECK(server.start(kHere, 0, &err));
    server.catalog = [] { return QJsonObject{{"mine", 1}}; };
    CHECK(Client(server, get("/api/catalog")).has("401"));
    CHECK(Client(server, get("/api/catalog?code=secret")).has("401"));
    CHECK(Client(server, get("/api/catalog", "Authorization: Bearer secret\r\n")).has("401"));  // the code itself is no way in
    CHECK(Client(server, signedGet(server, "/api/catalog", "secreT")).has("401"));
    CHECK(Client(server, stream(server, "{}", "nope")).has("401"));
    const QByteArray asked = signedGet(server, "/api/catalog");
    CHECK(!asked.contains("secret"));
    Client good(server, asked);
    CHECK(good.has("{\"mine\":1}"));
    CHECK(good.closed());
    server.setCode("");  // no code: nobody, not everybody
    CHECK(Client(server, signedGet(server, "/api/ping", "")).has("401"));
}

TEST(phone_overheard_requests_are_no_use) {
    app();
    PhoneServer server;
    server.setCode("secret");
    CHECK(server.start(kHere, 0, nullptr));
    const QByteArray asked = signedGet(server, "/api/ping");
    CHECK(Client(server, asked).has("200 OK"));
    CHECK(Client(server, asked).has("{\"error\":\"nonce\"}"));  // again, word for word
    const QByteArray n = nonce(server);
    CHECK(Client(server, get("/api/catalog", header(n, 1, "GET", "/api/ping", {}, "secret"))).has("\"code\""));  // for something else
    CHECK(Client(server, "POST /api/stream HTTP/1.1\r\n" + header(n, 1, "POST", "/api/stream", "{}", "secret") + "Content-Length: 2\r\n\r\n[]").has("\"code\""));
    // Two at once may arrive out of order; each still counts once, and an old one doesn't.
    CHECK(Client(server, get("/api/ping", header(n, 5, "GET", "/api/ping", {}, "secret"))).has("200 OK"));
    CHECK(Client(server, get("/api/ping", header(n, 4, "GET", "/api/ping", {}, "secret"))).has("200 OK"));
    CHECK(Client(server, get("/api/ping", header(n, 4, "GET", "/api/ping", {}, "secret"))).has("401"));
    CHECK(Client(server, get("/api/ping", header(n, 200, "GET", "/api/ping", {}, "secret"))).has("200 OK"));
    CHECK(Client(server, get("/api/ping", header(n, 6, "GET", "/api/ping", {}, "secret"))).has("401"));
    // Someone asking for nonces by the hundred doesn't push a paired phone's out.
    for (int i = 0; i < 100; ++i) nonce(server);
    CHECK(Client(server, get("/api/ping", header(n, 201, "GET", "/api/ping", {}, "secret"))).has("200 OK"));
    server.stop();  // turned off and on: every request before is worth nothing
    CHECK(server.start(kHere, 0, nullptr));
    CHECK(Client(server, get("/api/ping", header(n, 202, "GET", "/api/ping", {}, "secret"))).has("\"nonce\""));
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
    Client junk(server, stream(server, "not json"));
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
    CHECK(phone.in.contains(R"({"d":{"kills":1},"i":0})"));
    CHECK(phone.in.contains(R"("i":2)"));  // the unknown one keeps its place
    CHECK_EQ(server.phones(), 1);
    CHECK_EQ(server.wanted().size(), qsizetype(2));
    phone.in.clear();
    server.push();  // nothing new: nothing sent
    until([] { return false; }, 400);
    phone.in += phone.s.readAll();
    CHECK(phone.in.isEmpty());
    for (kills = 2; kills < 20; ++kills) server.push();  // a flurry: the last is what arrives
    kills = 20;
    server.push();
    CHECK(phone.has(R"("kills":20)"));
    CHECK(!phone.in.contains("\"text\""));
    CHECK(phone.in.count("data: ") <= 2);

    Client again(server, stream(server, R"({"device":"a","widgets":[]})"));  // the same phone, back: the old one's dropped
    CHECK(again.has("data: "));
    CHECK(phone.closed());
    CHECK_EQ(server.phones(), 1);
    Client b(server, stream(server, R"({"device":"b"})")), c(server, stream(server, R"({"device":"c"})")), d(server, stream(server, R"({"device":"d"})"));
    CHECK(b.has("data: ") && c.has("data: ") && d.has("data: "));
    CHECK(Client(server, stream(server, R"({"device":"e"})")).has("503"));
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
    CHECK(Client(server, signedGet(server, "/api/map/gukbottom")).has("{\"key\":1}"));
    CHECK(Client(server, signedGet(server, "/api/map/../secrets")).has("404"));
    CHECK(Client(server, get("/api/layout/abc")).has("401"));
    CHECK(Client(server, signedGet(server, "/api/layout/abc")).has("Mine"));
    CHECK(Client(server, signedGet(server, "/api/layout/xyz")).has("404"));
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
        CHECK(Client(server, signedGet(server, p)).has("404"));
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
    const auto ask = [&](const QByteArray& method, const QByteArray& path, bool sign) {
        return method + ' ' + path + " HTTP/1.1\r\nHost: x\r\n" + (sign ? header(nonce(server), 1, method, path, "{}", "secret") : QByteArray()) + "Content-Length: 2\r\n\r\n{}";
    };
    for (const char* path : {"/api/catalog", "/api/stream", "/api/layout/abc", "/api/map/x", "/api/ping", "/api/settings"})
        for (const char* method : {"PUT", "DELETE", "PATCH", "OPTIONS"}) {
            CHECK(Client(server, ask(method, path, false)).has("401"));
            CHECK(Client(server, ask(method, path, true)).has("405"));  // paired, and still no
        }
    CHECK(Client(server, ask("POST", "/api/catalog", true)).has("405"));
    CHECK(Client(server, ask("POST", "/api/stream", false)).has("401"));
    for (const char* method : {"POST", "PUT", "DELETE"}) CHECK(Client(server, ask(method, "/", false)).has("405"));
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
        Client phone(server, stream(server, R"({"device":"a","touch":true})").replace("Host: x\r\n", QByteArray("Host: x\r\nUser-Agent: ") + mac + "\r\n"));
        CHECK(phone.has("data: "));
        CHECK_EQ(server.devices().size(), qsizetype(1));
        CHECK(server.devices().front().name == "iPad (Safari)" && server.devices().front().address == "127.0.0.1");
        Client other(server, stream(server, R"({"device":"b","touch":true})").replace("Host: x\r\n", "Host: x\r\nUser-Agent: (iPhone) CriOS/140.0 Safari\r\n"));
        CHECK(other.has("data: "));
        CHECK_EQ(server.devices().size(), qsizetype(2));
        CHECK(server.devices().back().name == "iPhone (Chrome)");
    }
    CHECK(until([&] { return server.devices().isEmpty(); }));
}
