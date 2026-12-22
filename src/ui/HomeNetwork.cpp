#include "ui/HomeNetwork.h"

#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QUdpSocket>
#include <QtEndian>

#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#endif

namespace eqb::ui::home {

QString tidyMac(const QString& mac) {
    static const QRegularExpression sep("[:-]");
    const QStringList parts = mac.trimmed().split(sep);
    if (parts.size() != 6) return {};
    QStringList out;
    bool any = false;
    for (const QString& p : parts) {
        bool ok = false;
        const uint v = p.toUInt(&ok, 16);
        if (!ok || v > 255) return {};
        any = any || v;
        out << QStringLiteral("%1").arg(v, 2, 16, QChar('0'));
    }
    return any ? out.join(':') : QString();
}

QHostAddress gatewayFromProc(const QByteArray& route, const PhoneServer::Place& at) {
    for (const QByteArray& line : route.split('\n')) {
        const QList<QByteArray> f = line.simplified().split(' ');
        if (f.size() < 8 || f[1] != "00000000" || f[7] != "00000000") continue;
        bool ok = false;
        const quint32 raw = f[2].toUInt(&ok, 16);  // in this machine's byte order
        const QHostAddress ip(qFromBigEndian(raw));
        if (ok && raw && ip.isInSubnet(at.address, at.prefix)) return ip;
    }
    return {};
}

QString macFromProc(const QByteArray& arp, const QHostAddress& ip) {
    for (const QByteArray& line : arp.split('\n')) {
        const QList<QByteArray> f = line.simplified().split(' ');
        if (f.size() >= 4 && QString::fromLatin1(f[0]) == ip.toString()) return tidyMac(QString::fromLatin1(f[3]));
    }
    return {};
}

QHostAddress gatewayFromNetstat(const QByteArray& out, const PhoneServer::Place& at) {
    for (const QByteArray& line : out.split('\n')) {
        const QList<QByteArray> f = line.simplified().split(' ');
        if (f.size() < 2 || f[0] != "default") continue;
        const QHostAddress ip(QString::fromLatin1(f[1]));
        if (!ip.isNull() && ip.isInSubnet(at.address, at.prefix)) return ip;
    }
    return {};
}

QString macFromArp(const QByteArray& out) {
    static const QRegularExpression mac("\\bat ([0-9a-fA-F]{1,2}(?::[0-9a-fA-F]{1,2}){5})\\b");
    return tidyMac(mac.match(QString::fromLatin1(out)).captured(1));
}

namespace {
#if defined(Q_OS_WIN)
QHostAddress gateway(const PhoneServer::Place& at) {
    ULONG size = 0;
    GetIpForwardTable(nullptr, &size, FALSE);
    std::vector<unsigned char> buf(size);
    auto* t = reinterpret_cast<MIB_IPFORWARDTABLE*>(buf.data());
    if (!size || GetIpForwardTable(t, &size, FALSE) != NO_ERROR) return {};
    for (DWORD i = 0; i < t->dwNumEntries; ++i) {
        const auto& r = t->table[i];
        if (r.dwForwardDest || r.dwForwardMask || !r.dwForwardNextHop) continue;
        if (const QHostAddress ip(qFromBigEndian(static_cast<quint32>(r.dwForwardNextHop))); ip.isInSubnet(at.address, at.prefix)) return ip;
    }
    return {};
}
QString macOf(const QHostAddress& ip) {
    ULONG size = 0;
    GetIpNetTable(nullptr, &size, FALSE);
    std::vector<unsigned char> buf(size);
    auto* t = reinterpret_cast<MIB_IPNETTABLE*>(buf.data());
    if (!size || GetIpNetTable(t, &size, FALSE) != NO_ERROR) return {};
    for (DWORD i = 0; i < t->dwNumEntries; ++i) {
        const auto& r = t->table[i];
        if (qFromBigEndian(static_cast<quint32>(r.dwAddr)) != ip.toIPv4Address() || r.dwPhysAddrLen != 6 || r.dwType == MIB_IPNET_TYPE_INVALID) continue;
        return tidyMac(QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(r.bPhysAddr), 6).toHex(':')));
    }
    return {};
}
#elif defined(Q_OS_MACOS)
QByteArray ask(const QString& program, const QStringList& args) {
    QProcess p;
    p.start(program, args);
    if (!p.waitForFinished(1000)) return p.kill(), p.waitForFinished(200), QByteArray();
    return p.readAllStandardOutput();
}
QHostAddress gateway(const PhoneServer::Place& at) { return gatewayFromNetstat(ask("/usr/sbin/netstat", {"-rn", "-f", "inet"}), at); }
QString macOf(const QHostAddress& ip) { return macFromArp(ask("/usr/sbin/arp", {"-n", ip.toString()})); }
#else
QByteArray all(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
QHostAddress gateway(const PhoneServer::Place& at) { return gatewayFromProc(all("/proc/net/route"), at); }
QString macOf(const QHostAddress& ip) { return macFromProc(all("/proc/net/arp"), ip); }
#endif
}  // namespace

QString router(const PhoneServer::Place& at) {
    const QHostAddress ip = gateway(at);
    if (ip.isNull()) return {};
    const QString mac = macOf(ip);
    // An empty packet to it makes the system look it up (and keeps what it knows fresh).
    QUdpSocket s;
    s.writeDatagram(QByteArray(), ip, 9);
    return mac;
}

std::optional<Here> known(const QList<Here>& now, const QString& router, const QString& lastAddress, const QString& ok) {
    QList<PhoneServer::Place> on;
    for (const Here& h : now)
        if ((!router.isEmpty() && h.router == router) || (!ok.isEmpty() && h.router.isEmpty() && h.place.text() == ok)) on << h.place;
    if (on.isEmpty()) return std::nullopt;
    const auto at = PhoneServer::pick(on, lastAddress).value_or(on.front());
    for (const Here& h : now)
        if (h.place == at) return h;
    return std::nullopt;
}

bool still(const QList<Here>& now, const Here& at, int& misses) {
    for (const Here& h : now) {
        if (!(h.place == at.place)) continue;
        if (h.router == at.router) return misses = 0, true;
        // Not seen, just now: the table forgets those it hasn't talked to. Another one: another network.
        return h.router.isEmpty() && ++misses < 2;
    }
    return false;
}

}  // namespace eqb::ui::home
