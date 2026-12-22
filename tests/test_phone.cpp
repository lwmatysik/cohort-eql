// The phone view's server, spoken to over a real socket, and the QR code's shape.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTcpSocket>

#include "check.h"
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
QByteArray stream(const QByteArray& body, const QByteArray& code = "secret") {
    return "POST /api/stream HTTP/1.1\r\nHost: x\r\nAuthorization: Bearer " + code + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
}
}  // namespace

TEST(phone_server_needs_the_code) {
    app();
    PhoneServer server;
    CHECK(!server.running());  // off until asked
    server.setCode("secret");
    QString err;
    CHECK(server.start(0, &err));
    server.catalog = [] { return QJsonObject{{"mine", 1}}; };
    CHECK(Client(server, get("/api/catalog")).has("401"));
    CHECK(Client(server, get("/api/catalog", "Authorization: Bearer secreT\r\n")).has("401"));
    CHECK(Client(server, get("/api/catalog?code=secret")).has("401"));
    Client bad(server, stream("{}", "nope"));
    CHECK(bad.has("401"));
    Client good(server, get("/api/catalog", "authorization: Bearer secret\r\n"));
    CHECK(good.has("{\"mine\":1}"));
    CHECK(good.closed());
    server.setCode("");  // no code: nobody, not everybody
    CHECK(Client(server, get("/api/ping", "Authorization: Bearer \r\n")).has("401"));
}

TEST(phone_server_files) {
    app();
    PhoneServer server;
    server.start(0, nullptr);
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
    server.start(0, nullptr);
    CHECK(Client(server, "hello\r\n\r\n").has("400"));
    CHECK(Client(server, get("/", "no colon\r\n")).has("400"));
    CHECK(Client(server, "GET / HTTP/1.1\r\nX: " + QByteArray(20000, 'a')).has("431"));
    CHECK(Client(server, "POST /api/stream HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n").has("413"));
    CHECK(Client(server, "POST /api/stream HTTP/1.1\r\nContent-Length: -5\r\n\r\n").has("400"));
    CHECK(Client(server, "POST /api/stream HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n").has("411"));
    Client junk(server, stream("not json"));
    CHECK(junk.has("text/event-stream"));  // a phone with nothing on it
}

TEST(phone_stream_sends_what_changed) {
    app();
    PhoneServer server;
    server.setCode("secret");
    server.start(0, nullptr);
    int kills = 1;
    server.render = [&](const widgets::Widget& w) {
        return w.type == widgets::Type::Note ? QJsonObject{{"text", w.text}} : QJsonObject{{"kills", kills}};
    };
    Client phone(server, stream(R"({"device":"a","widgets":[{"type":"stats"},{"type":"no such"},{"type":"note","text":"hi"}]})"));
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

    Client again(server, stream(R"({"device":"a","widgets":[]})"));  // the same phone, back: the old one's dropped
    CHECK(again.has("data: "));
    CHECK(phone.closed());
    CHECK_EQ(server.phones(), 1);
    Client b(server, stream(R"({"device":"b"})")), c(server, stream(R"({"device":"c"})")), d(server, stream(R"({"device":"d"})"));
    CHECK(b.has("data: ") && c.has("data: ") && d.has("data: "));
    CHECK(Client(server, stream(R"({"device":"e"})")).has("503"));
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
    CHECK(server.start(0, &err));
    server.map = [](const QString& key) { return key == "gukbottom" ? QByteArray("{\"key\":1}") : QByteArray(); };
    server.sound = [](const QString& pack, const QString& id) { return pack == "day" && id == "alert" ? QString(":/phone/app.css") : QString(); };
    const QByteArray auth = "Authorization: Bearer secret\r\n";
    CHECK(Client(server, get("/api/map/gukbottom")).has("401"));  // which zone you're in is yours
    CHECK(Client(server, get("/api/map/gukbottom", auth)).has("{\"key\":1}"));
    CHECK(Client(server, get("/api/map/../secrets", auth)).has("404"));
    CHECK(Client(server, get("/sound/day/alert.wav")).has("audio/wav"));
    CHECK(Client(server, get("/sound/day/alert.wav", "Range: bytes=0-1\r\n")).has("206"));
    for (const char* bad : {"/sound/alert.wav", "/sound/day/nope.wav", "/sound/../day/alert.wav", "/sound/day/.wav"}) CHECK(Client(server, get(bad)).has("404"));
    Client phone(server, stream(R"({"device":"a","widgets":[]})"));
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
