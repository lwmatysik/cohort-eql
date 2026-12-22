#pragma once
// Which network this computer is on, for the phone view: it's only shared on one you've said yes to.
// The address can't tell (a hotel's Wi-Fi is as likely to be 192.168.1.* as yours), so a network is
// known by its router's hardware address, from this computer's own table of who it's talked to.
#include <QByteArray>
#include <QList>
#include <QString>
#include <optional>

#include "ui/PhoneServer.h"

namespace eqb::ui::home {

struct Here {
    PhoneServer::Place place;
    QString router;  // "aa:bb:cc:dd:ee:ff"; empty: not known (yet), or there's none
};

// The router on that network. Unknown: it's been asked, and the next call may know.
QString router(const PhoneServer::Place& at);

// The network you said yes to, if this computer's on it (under a new address, maybe). `ok`: an address
// whose router couldn't be told, allowed for now by you.
std::optional<Here> known(const QList<Here>& now, const QString& router, const QString& lastAddress, const QString& ok = {});
// Still on the network it's being shared on? `misses` counts the times running the router wasn't seen.
bool still(const QList<Here>& now, const Here& at, int& misses);

// What the systems say, apart from asking them.
QString tidyMac(const QString& mac);  // two digits each, lower case; empty if it isn't one (or all zeros)
QHostAddress gatewayFromProc(const QByteArray& route, const PhoneServer::Place& at);
QString macFromProc(const QByteArray& arp, const QHostAddress& ip);
QHostAddress gatewayFromNetstat(const QByteArray& out, const PhoneServer::Place& at);
QString macFromArp(const QByteArray& out);

}  // namespace eqb::ui::home
