#include "ui/PhoneView.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "core/DropRate.h"
#include "ui/Actors.h"
#include "ui/Alerts.h"
#include "ui/Charts.h"
#include "ui/CustomOverlay.h"
#include "ui/LevelingPage.h"
#include "ui/Qr.h"
#include "ui/Util.h"

namespace eqb::ui {

using widgets::Type;
using widgets::Widget;

namespace {
constexpr quint16 kPort = 8642;

QJsonObject row(const QString& left, const QString& right) { return {{"l", left}, {"r", right}}; }
double three(double v) { return std::round(v * 1000) / 1000; }  // enough for a bar, and it settles
}  // namespace

QJsonObject widgetJson(const Widget& w, const WidgetData* d, const AlertCenter& alerts) {
    QJsonObject o;
    const auto empty = [&](const QString& s) {
        o["empty"] = s;
        return o;
    };
    const bool needsLog = w.type != Type::Clock && w.type != Type::Note && w.type != Type::Timers && w.type != Type::Buffs;
    if (needsLog && (!d || !d->snap.status.logId)) return empty(QObject::tr("Waiting for the log..."));
    QJsonArray rows;
    switch (w.type) {
        case Type::Stats: {
            QJsonArray nums;
            for (const QString& m : w.metrics) nums.append(QJsonArray{metricValue(m, *d), widgets::metricShort(m)});
            o["nums"] = nums;
            return o;
        }
        case Type::Meter: {
            if (!d->fight) return empty(QObject::tr("Waiting for a fight"));
            const auto mode = w.mode == "taken" ? MeterMode::Taken : w.mode == "heals" ? MeterMode::Heals : MeterMode::Dealt;
            const auto actors = buildActors(*d->fight, mode, true, d->snap.pets, d->snap.status.character);
            if (actors.empty()) return empty(QObject::tr("Nothing yet this fight"));
            int64_t total = 0, top = 1;
            for (const auto& a : actors) total += a.total, top = std::max(top, a.total);
            const double secs = static_cast<double>(d->fight->duration());
            for (const auto& a : actors) {
                if (rows.size() >= w.rows) break;
                const double share = total ? 100.0 * static_cast<double>(a.total) / static_cast<double>(total) : 0;
                const QString much = mode == MeterMode::Taken ? compact(static_cast<double>(a.total))
                                                              : compact(static_cast<double>(a.total) / secs) + "/s";
                QJsonObject r = row(QStringLiteral("%1. %2").arg(rows.size() + 1).arg(a.label), QStringLiteral("%1  %2%").arg(much).arg(share, 0, 'f', 0));
                r["f"] = three(static_cast<double>(a.total) / static_cast<double>(top));
                r["c"] = actorColour(a.key, a.you, true).name();
                rows.append(r);
            }
            break;
        }
        case Type::Xp: {
            if (!d->level || d->level->level <= 0) return empty(QObject::tr("Gain some experience and it shows here"));
            const auto& n = *d->level;
            const double into = n.capped ? n.aaPctInto : n.pctInto;
            const QString in = into >= 0 ? percent(into, n.capped ? 0 : 1) : QStringLiteral("—");
            o["bar"] = three(std::max(0.0, into) / 100.0);
            o["head"] = row(n.capped ? QObject::tr("Level %1 · AA %2").arg(n.level).arg(in) : QObject::tr("Level %1 · %2").arg(n.level).arg(in),
                            n.capped ? QObject::tr("%1 AA/hr").arg(aaRate(n.aaPerHour)) : n.rate60 > 0 ? QObject::tr("%1/hr").arg(percent(n.rate60, 0)) : QString());
            const auto& eta = n.capped ? n.aaEtaSecs : n.etaSecs;
            o["sub"] = !eta       ? QObject::tr("Pace after a few kills")
                       : n.capped ? QObject::tr("Next AA in about %1").arg(hoursMinutes(*eta))
                                  : QObject::tr("Level %1 in %2").arg(n.level + 1).arg(hoursMinutes(*eta));
            return o;
        }
        case Type::Timers:
            for (const auto& c : alerts.countdowns()) {
                if (!timerWanted(c, w.mode)) continue;
                if (rows.size() >= w.rows) break;
                QJsonObject r{{"l", c.shareable()}, {"start", c.start}, {"end", c.end}};
                if (c.done) r["done"] = true;
                rows.append(r);
            }
            if (rows.isEmpty()) return empty(QObject::tr("No timers running"));
            break;
        case Type::Buffs: {
            std::vector<const AlertCenter::Buff*> list;
            for (const auto& b : alerts.buffs())
                if (w.mode == "all" || (w.mode == "bad") == b.bad) list.push_back(&b);
            std::sort(list.begin(), list.end(), [](const auto* a, const auto* b) {
                if ((a->end == 0) != (b->end == 0)) return b->end == 0;
                return a->end < b->end;
            });
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            for (const auto* b : list) {
                if (rows.size() >= w.rows) break;
                QJsonObject r{{"l", b->spell}};
                if (b->end > 0 && !AlertCenter::overdue(*b, nowMs)) r["end"] = b->end, r["soon"] = 30000;
                else r["r"] = "?";
                if (b->bad) r["bad"] = true;
                rows.append(r);
            }
            if (rows.isEmpty()) return empty(w.mode == "bad" ? QObject::tr("Nothing bad on you") : QObject::tr("No spells on you"));
            break;
        }
        case Type::Target: {
            if (!d->fight) return empty(QObject::tr("Waiting for a fight"));
            const Encounter& f = *d->fight;
            const double mine = static_cast<double>(f.dealtBy("You", true)), secs = static_cast<double>(f.duration());
            QJsonObject head = row(U(f.title()), duration(f.duration()));
            if (d->live) head["live"] = true;
            o["head"] = head;
            o["sub"] = QObject::tr("You %1 (%2/s) · %3% of the damage · took %4")
                           .arg(compact(mine), compact(mine / secs))
                           .arg(f.totalDealt ? 100.0 * mine / static_cast<double>(f.totalDealt) : 0, 0, 'f', 0)
                           .arg(compact(static_cast<double>(f.totalTaken)));
            return o;
        }
        case Type::Graph: {
            if (!d->fight) return empty(QObject::tr("Waiting for a fight"));
            const Encounter& f = *d->fight;
            const std::vector<double> a = smooth(w.mode == "taken" ? f.tlTaken : f.tlYou);
            std::vector<double> b;
            if (w.mode == "group") {
                std::vector<int32_t> sum(std::max(f.tlYou.size(), f.tlGroup.size()), 0);
                for (size_t i = 0; i < f.tlYou.size(); ++i) sum[i] += f.tlYou[i];
                for (size_t i = 0; i < f.tlGroup.size(); ++i) sum[i] += f.tlGroup[i];
                b = smooth(sum);
            }
            const size_t n = std::max(a.size(), b.size());
            if (n < 2) return empty(QObject::tr("A few seconds in, the line starts"));
            double peak = 1;
            for (double v : a) peak = std::max(peak, v);
            for (double v : b) peak = std::max(peak, v);
            const size_t step = (n + 119) / 120;  // a phone's width has no use for more
            const auto points = [&](const std::vector<double>& v) {
                QJsonArray out;
                for (size_t i = 0; i < v.size(); i += step) {
                    double top = 0;
                    for (size_t k = i; k < std::min(i + step, v.size()); ++k) top = std::max(top, v[k]);
                    out.append(std::round(top));
                }
                return out;
            };
            o["graph"] = QJsonObject{{"a", points(a)}, {"b", points(b)}, {"n", static_cast<int>((n + step - 1) / step)}, {"peak", std::round(peak)},
                                     {"c", (w.mode == "taken" ? colours::taken() : colours::you()).name()}, {"c2", colours::group().name()}};
            o["head"] = row(w.mode == "taken"   ? QObject::tr("taken, 5 s average")
                            : w.mode == "group" ? QObject::tr("you and group, 5 s average")
                                                : QObject::tr("your dps, 5 s average"),
                            QObject::tr("peak %1").arg(compact(peak)));
            return o;
        }
        case Type::Clock:
            o["clock"] = w.mode;
            if (d && w.mode != "local") o["played"] = hoursMinutes(playedSecs(d->snap.session));
            return o;
        case Type::Location: {
            const SessionStats& s = d->snap.session;
            o["head"] = row(s.zone.empty() ? QObject::tr("Zone unknown") : U(s.zone), QString());
            if (s.loc.ts && s.loc.zone == s.zone) {
                o["sub"] = QStringLiteral("/loc %1, %2, %3").arg(std::lround(s.loc.x)).arg(std::lround(s.loc.y)).arg(std::lround(s.loc.z));
                o["since"] = static_cast<qint64>(s.loc.ts) * 1000;
            } else o["sub"] = QObject::tr("Type /loc and it shows here");
            return o;
        }
        case Type::Loot:
            for (const auto& l : d->loot) {
                if (rows.size() >= w.rows) break;
                rows.append(QJsonObject{{"l", l.qty > 1 ? QStringLiteral("%1 ×%2").arg(U(l.item)).arg(l.qty) : U(l.item)},
                                        {"since", static_cast<qint64>(l.ts) * 1000}});
            }
            if (rows.isEmpty()) return empty(QObject::tr("Nothing looted yet"));
            break;
        case Type::Drops:
            if (d->target.empty()) return empty(QObject::tr("Fight or /consider a mob to see what it drops"));
            o["head"] = row(U(d->target), d->targetKills == 1 ? QObject::tr("1 kill seen")
                                          : d->targetKills    ? QObject::tr("%1 kills seen").arg(d->targetKills)
                                                              : QObject::tr("no kills seen"));
            for (const auto& x : d->drops) {
                if (rows.size() >= w.rows) break;
                const MobDrop& m = x.d;
                QString rate = QStringLiteral("×%1").arg(m.qty);
                if (m.wikiOnly) rate = QObject::tr("wiki");
                else if (d->targetKills > 0 && m.drops <= d->targetKills) {
                    const DropRate dr = dropRate(m.drops, d->targetKills);
                    rate = dr.rate > 0 ? QObject::tr("1 in %1").arg(std::max<int64_t>(1, std::llround(1.0 / dr.rate))) : QString();
                }
                QJsonObject r = row((x.hunt ? QString::fromUtf8("⚑ ") : x.upgrade ? QString::fromUtf8("▲ ") : QString()) + U(m.item), rate);
                if (x.hunt) r["t"] = "hunt";
                else if (x.upgrade) r["t"] = "up";
                else if (m.wikiOnly || (m.qty > 0 && m.sold == m.qty)) r["t"] = "dim";
                rows.append(r);
            }
            if (rows.isEmpty()) o["sub"] = QObject::tr("Nothing looted from it yet, and the wiki lists no drops");
            break;
        case Type::Abilities:
        case Type::Procs:
        case Type::Fights:
        case Type::Death:
        case Type::Named:
        case Type::Crawl:
        case Type::Raids:
        case Type::Hunt:
        case Type::Todo:
        case Type::Factions: {
            const WidgetList list = widgetList(w, *d);
            if (!list.empty.isEmpty()) return empty(list.empty);
            o["head"] = row(list.title, list.note);
            if (!list.sub.isEmpty()) o["sub"] = list.sub;
            for (const auto& x : list.rows) {
                QJsonObject r = row(x.left, x.right);
                if (x.fill >= 0) r["f"] = three(x.fill), r["c"] = list.colour.name();
                if (x.end) r["start"] = x.start, r["end"] = x.end;
                if (x.tone == WidgetList::Bad) r["bad"] = true;
                else if (x.tone != WidgetList::Plain) r["t"] = x.tone == WidgetList::Hunt ? "hunt" : x.tone == WidgetList::Up ? "up" : "dim";
                rows.append(r);
            }
            break;
        }
        case Type::Map: {
            const std::string& zone = d->snap.session.zone;
            if (!d->map) return empty(zone.empty() ? QObject::tr("Zone unknown") : QObject::tr("No map of %1").arg(U(zone)));
            const ZoneMap& m = *d->map;
            o["head"] = row(m.name, QString());
            QJsonObject map{{"key", m.key}};
            if (d->you) {
                map["you"] = QJsonArray{std::round(d->you->x), std::round(d->you->y)};
                map["band"] = m.bandAt(d->you->z);
                o["sub"] = QObject::tr("Your last /loc");
                o["since"] = static_cast<qint64>(d->you->ts) * 1000;
            } else o["sub"] = QObject::tr("Type /loc and you're on it");
            QJsonArray spots;
            for (const auto& s : m.spots) spots.append(QJsonArray{std::round(s.x), std::round(s.y), s.exit, s.name, m.bandAt(s.z)});
            map["spots"] = spots;
            o["map"] = map;
            return o;
        }
        case Type::Currency: {
            const auto it = d->haul.find(w.mode);
            if (it == d->haul.end()) return empty(QObject::tr("Waiting for a session to start"));
            const WidgetData::Haul& h = it->second;
            o["nums"] = QJsonArray{QJsonArray{plat(h.copper), w.mode == "today" ? QObject::tr("today") : QObject::tr("this session")}};
            QStringList from;
            for (const auto& [src, cp] : h.coin)
                if (cp > 0 && from.size() < 3) from << QStringLiteral("%1 %2").arg(sourceName(src), plat(cp));
            if (!from.isEmpty()) o["sub"] = from.join(QStringLiteral("  ·  "));
            for (const auto& t : moteTiers(h)) {
                QString count = QString::number(t.motes);
                if (t.fragments) count += QObject::tr("  + %1 frag.").arg(t.fragments);
                rows.append(row(t.tier.isEmpty() ? QObject::tr("Mote of Potential") : QObject::tr("%1 motes").arg(t.tier), count));
            }
            break;
        }
        case Type::Note:
            if (!w.label.isEmpty()) o["head"] = row(w.label, QString());
            o["text"] = w.text;
            return o;
        case Type::Counter: return empty(QObject::tr("Line counters only work on Cohort's own overlays"));
    }
    o["rows"] = rows;
    return o;
}

// ---- PhoneView ----

PhoneView::PhoneView(CustomOverlays& customs, AlertCenter& alerts, QWidget* window)
    : QObject(window), customs_(customs), alerts_(alerts), window_(window) {
    if (std::getenv("EQB_SCREENSHOT")) server_.pretend();  // a real code in a picture would let its viewers in
    server_.layout = [this](const QString& id) {
        for (const auto& o : customs_.all())
            if (o.id == id) return widgets::forPhone(o);
        return QJsonObject();
    };
    connect(&tick_, &QTimer::timeout, this, &PhoneView::tick);
    // Codes from before 0.12 went over the network as they were: those are done with.
    if (!server_.pretending()) settings().remove("Phone/Code");
    server_.catalog = [this] { return catalog(); };
    server_.render = [this](const Widget& w) { return widgetJson(w, &customs_.data(), alerts_); };
    server_.map = [this](const QString& key) { return customs_.data().map && customs_.data().map->key == key ? customs_.data().map->json() : QByteArray(); };
    server_.sound = [](const QString& pack, const QString& id) {
        const auto known = [](const auto& list, const QString& what) { return std::any_of(list.begin(), list.end(), [&](const auto& x) { return what == x.id; }); };
        if (!known(soundPacks(), pack) || !known(builtinSounds(), id)) return QString();
        const auto p = std::find_if(soundPacks().begin(), soundPacks().end(), [&](const SoundPack& x) { return pack == x.id; });
        return QStringLiteral(":/sounds/%1%2.wav").arg(p->dir, id);
    };
    connect(&alerts_, &AlertCenter::fired, this, [this](const AlertCenter::Fired& f) {
        if (!f.quiet) alert(f.shareable(), f.sound);
    });
    connect(&alerts_, &AlertCenter::warned, this, [this](const AlertCenter::Countdown& c) {
        alert(tr("%1 is nearly over").arg(c.shareable()), "alert");
    });
    connect(&server_, &PhoneServer::phonesChanged, this, [this] {
        customs_.setExtraWidgets(server_.wanted());
        emit changed();
    });
    connect(&alerts_, &AlertCenter::countdownsChanged, this, &PhoneView::update);
    connect(&alerts_, &AlertCenter::buffsChanged, this, &PhoneView::update);
    if (settings().value("Phone/StartWithCohort", false).toBool() && !server_.pretending()) setOn(true);
}

bool PhoneView::setOn(bool on, QString* err) {
    if (on == wanted_) return true;
    wanted_ = on;
    timedOut_ = false;
    misses_ = 0;
    if (!on) {
        server_.stop();
        tick_.stop();
        okForNow_.clear();
        offAt_ = 0;
    } else if (server_.pretending()) {
        server_.start({}, 0, err);
    } else {
        look();
        if (!begin(err)) return wanted_ = false;
        startClock();
        tick_.start(10000);
    }
    emit changed();
    return true;
}

// Opens the port, if this is a network you said yes to. False: it is, and that failed.
bool PhoneView::begin(QString* err) {
    const auto at = home::known(here_, settings().value("Phone/Network").toString(), settings().value("Phone/Address").toString(), okForNow_);
    if (!at) return true;
    QString code = settings().value("Phone/PairingKey").toString();
    if (code.size() != 22) settings().setValue("Phone/PairingKey", code = PhoneServer::newCode());
    server_.setCode(code);
    if (!server_.start(at->place, static_cast<quint16>(settings().value("Phone/Port", kPort).toUInt()), err)) return false;
    settings().setValue("Phone/Address", at->place.text());
    at_ = *at;
    misses_ = 0;
    return true;
}

void PhoneView::tick() {
    if (offAt_ && QDateTime::currentMSecsSinceEpoch() >= offAt_) {
        setOn(false);
        timedOut_ = true;
        emit changed();
        return;
    }
    look();
    const bool was = on();
    if (was && !home::still(here_, at_, misses_)) {
        server_.stop();
        okForNow_.clear();
    }
    if (!on()) begin(nullptr);
    if (was || on()) emit changed();
}

void PhoneView::look() {
    if (server_.pretending()) return;
    here_.clear();
    for (const auto& p : places()) here_ << home::Here{p, home::router(p)};
}

bool PhoneView::trusted(const QString& address) const {
    if (server_.pretending()) return true;
    const QString yes = settings().value("Phone/Network").toString();
    return std::any_of(here_.begin(), here_.end(), [&](const home::Here& h) {
        return h.place.address.toString() == address && ((!yes.isEmpty() && h.router == yes) || (h.router.isEmpty() && h.place.text() == okForNow_));
    });
}

void PhoneView::trust(const QString& address) {
    for (const auto& h : here_) {
        if (h.place.address.toString() != address) continue;
        settings().setValue("Phone/Network", h.router);
        settings().setValue("Phone/Address", h.place.text());
        okForNow_ = h.router.isEmpty() ? h.place.text() : QString();
    }
}

int PhoneView::offAfter() const { return std::max(0, settings().value("Phone/OffAfterMinutes", 0).toInt()); }

void PhoneView::setOffAfter(int minutes) {
    settings().setValue("Phone/OffAfterMinutes", minutes);
    startClock();
    emit changed();
}

void PhoneView::startClock() { offAt_ = wanted_ && offAfter() ? QDateTime::currentMSecsSinceEpoch() + offAfter() * 60000LL : 0; }

void PhoneView::useAddress(const QString& address) {
    if (server_.pretending()) return;
    trust(address);
    if (!wanted_) return;
    server_.stop();
    begin(nullptr);
    emit changed();
}

QStringList PhoneView::addresses() const {
    if (server_.pretending()) return {server_.place().address.toString()};
    QStringList out;
    for (const auto& h : here_) out << h.place.address.toString();
    return out;
}

QString PhoneView::address() const {
    if (on() || server_.pretending()) return server_.place().address.toString();
    if (here_.isEmpty()) return {};
    const QString last = settings().value("Phone/Address").toString();
    if (const auto at = home::known(here_, settings().value("Phone/Network").toString(), last, okForNow_)) return at->place.address.toString();
    QList<PhoneServer::Place> all;
    for (const auto& h : here_) all << h.place;
    return PhoneServer::pick(all, last).value_or(all.front()).address.toString();
}

void PhoneView::alert(const QString& text, const QString& sound) {
    if (!server_.phones()) return;
    QJsonObject a{{"text", text}};
    if (!sound.isEmpty()) a["sound"] = soundUrl(sound);
    server_.alert(a);
}

// One of Cohort's own sounds, from the pack you use (your own files stay here: "Alert" stands in).
QString PhoneView::soundUrl(const QString& sound) const {
    const bool ours = std::any_of(builtinSounds().begin(), builtinSounds().end(), [&](const BuiltinSound& b) { return sound == b.id; });
    return QStringLiteral("/sound/%1/%2.wav").arg(alerts_.soundPack(), ours ? sound : QStringLiteral("alert"));
}

void PhoneView::newCode() {
    const QString code = PhoneServer::newCode();
    settings().setValue("Phone/PairingKey", code);
    server_.setCode(code);
    emit changed();
}

void PhoneView::update() {
    if (server_.running()) server_.push();
}

QString PhoneView::link(const QString& address) const {
    return QStringLiteral("http://%1:%2/#%3").arg(address).arg(server_.port()).arg(server_.code());
}

QList<PhoneServer::Place> PhoneView::places() const {
    QList<PhoneServer::Place> wired, other;
    for (const QNetworkInterface& i : QNetworkInterface::allInterfaces()) {
        const auto f = i.flags();
        if (!f.testFlag(QNetworkInterface::IsUp) || !f.testFlag(QNetworkInterface::IsRunning) || f.testFlag(QNetworkInterface::IsLoopBack)) continue;
        const bool real = i.type() == QNetworkInterface::Ethernet || i.type() == QNetworkInterface::Wifi;
        // Containers' and virtual machines' networks: no phone is on those.
        static const QStringList kInside = {"docker", "br-", "virbr", "veth", "vEthernet", "VMware", "VirtualBox"};
        const bool inside = std::any_of(kInside.begin(), kInside.end(), [&](const QString& p) { return i.humanReadableName().startsWith(p); });
        for (const QNetworkAddressEntry& e : i.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && !e.ip().isLinkLocal() && PhoneServer::onHomeNetwork(e.ip()))
                (real && !inside ? wired : other) << PhoneServer::Place{e.ip(), e.prefixLength() > 0 ? e.prefixLength() : 24};
    }
    return wired + other;
}

QJsonObject PhoneView::catalog() const {
    QJsonArray types;
    for (int i = 0; i < widgets::kTypes; ++i) {
        const Type t = static_cast<Type>(i);
        if (t == Type::Counter) continue;
        const QJsonObject start = widgets::forPhone({widgets::newId(), "x", {widgets::defaultWidget(t)}});
        QJsonArray modes;
        for (const auto& [id, name] : widgets::modes(t)) modes.append(QJsonArray{id, name});
        types.append(QJsonObject{{"id", widgets::typeId(t)}, {"name", widgets::typeName(t)}, {"help", widgets::typeHelp(t)},
                                 {"modes", modes}, {"start", start["widgets"].toArray().first()}});
    }
    QJsonArray metrics;
    for (const QString& m : widgets::metricIds()) metrics.append(QJsonArray{m, widgets::metricName(m)});
    const auto list = [](const QList<widgets::Overlay>& all, bool outline) {
        QJsonArray out;
        for (const auto& o : all)
            if (const QJsonObject j = widgets::forPhone(o, outline); !j["widgets"].toArray().isEmpty()) out.append(j);
        return out;
    };
    return {{"version", EQB_VERSION}, {"types", types}, {"metrics", metrics}, {"yours", list(customs_.all(), true)},
            {"starters", list(widgets::starters(), false)}, {"max", widgets::kMaxWidgets}, {"test", soundUrl("alert")}};
}

void PhoneView::openDialog() {
    if (!dialog_) {
        dialog_ = new PhoneDialog(*this, window_);
        dialog_->setAttribute(Qt::WA_DeleteOnClose);
    }
    look();
    emit changed();
    dialog_->show();
    dialog_->raise();
    dialog_->activateWindow();
}

// ---- PhoneDialog ----

PhoneDialog::PhoneDialog(PhoneView& view, QWidget* parent) : QDialog(parent), view_(view) {
    setWindowTitle(tr("Phone or Tablet"));
    auto* v = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("Cohort's widgets on a phone or tablet, live in its browser: nothing to install, and you arrange them on the "
                                "device itself. It has to be on the same network as this computer."));
    intro->setWordWrap(true);
    v->addWidget(intro);
    auto* careful = new QLabel(tr("<b>Only on a network you trust, like your home's.</b><br>Not on public Wi-Fi - a hotel, coffee shop, pub, "
                                  "restaurant or airport. What you see is encrypted, but someone there could still send your phone a fake page."));
    careful->setWordWrap(true);
    careful->setObjectName("careful");
    careful->setStyleSheet("#careful { border: 2px solid #e0a030; border-radius: 6px; padding: 8px; background: rgba(224, 160, 48, 40); }");
    v->addWidget(careful);
    on_ = new QCheckBox(tr("Share with my phone now"));
    v->addWidget(on_);
    start_ = new QCheckBox(tr("Turn it on whenever Cohort starts"));
    start_->setChecked(settings().value("Phone/StartWithCohort", false).toBool());
    v->addWidget(start_);
    {
        auto* line = new QHBoxLayout;
        line->addWidget(new QLabel(tr("Turn it off by itself")));
        off_ = new QComboBox;
        off_->addItem(tr("Never"), 0);
        for (const int h : {1, 2, 4, 8}) off_->addItem(h == 1 ? tr("After 1 hour") : tr("After %1 hours").arg(h), h * 60);
        if (off_->findData(view_.offAfter()) < 0) off_->addItem(tr("After %1 minutes").arg(view_.offAfter()), view_.offAfter());
        off_->setCurrentIndex(off_->findData(view_.offAfter()));
        line->addWidget(off_);
        line->addStretch();
        v->addLayout(line);
    }
    code_ = new QLabel;
    code_->setWordWrap(true);
    code_->setAlignment(Qt::AlignCenter);
    code_->setMinimumSize(280, 280);
    v->addWidget(code_);
    address_ = new QComboBox;
    address_->setToolTip(tr("Which network to share on: only devices on that one can connect. If the code doesn't open, try another one."));
    v->addWidget(address_);
    link_ = new QLabel;
    link_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    link_->setAlignment(Qt::AlignCenter);
    link_->setWordWrap(true);
    v->addWidget(link_);
    status_ = new QLabel;
    status_->setAlignment(Qt::AlignCenter);
    v->addWidget(status_);
    auto* notes = new QLabel(tr("<ul style='margin-left:-24px'><li>If the phone can't open it, this computer's firewall is probably blocking Cohort: "
                                "allow it on private networks.</li><li>Your widgets and alerts are encrypted on the way, with the code as the key: others on "
                                "your network can't read them.</li><li>Chat, your logs, settings and the pairing code are never sent, and a phone "
                                "can't change anything here.</li>"
                                "<li>The code is the key: anyone with it can look while this is on. Unpair to make a new one.</li></ul>"));
    notes->setWordWrap(true);
    v->addWidget(notes);
    here_ = new QPushButton(tr("Share on This Network..."));
    v->addWidget(here_, 0, Qt::AlignCenter);
    auto* row = new QHBoxLayout;
    copy_ = new QPushButton(tr("Copy Link"));
    unpair_ = new QPushButton(tr("Unpair All Phones"));
    auto* close = new QPushButton(tr("Close"));
    row->addWidget(copy_);
    row->addWidget(unpair_);
    row->addStretch();
    row->addWidget(close);
    v->addLayout(row);

    connect(on_, &QCheckBox::toggled, this, [this](bool on) {
        if (on) turnOn();
        else view_.setOn(false);
        refresh();
    });
    connect(here_, &QPushButton::clicked, this, [this] {
        view_.look();
        if (const QString a = view_.address(); !a.isEmpty() && sure(a)) view_.useAddress(a);
        refresh();
    });
    connect(off_, &QComboBox::currentIndexChanged, this, [this] { view_.setOffAfter(off_->currentData().toInt()); });
    connect(start_, &QCheckBox::toggled, this, [](bool on) { settings().setValue("Phone/StartWithCohort", on); });
    connect(address_, &QComboBox::currentTextChanged, this, [this](const QString& a) {
        if (sure(a)) view_.useAddress(a);
        refresh();  // (a no puts the old one back)
    });
    connect(copy_, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(view_.link(address_->currentText())); });
    connect(unpair_, &QPushButton::clicked, this, [this] { view_.newCode(); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(&view_, &PhoneView::changed, this, &PhoneDialog::refresh);
    auto* tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, [this] {
        if (++ticks_ % 5 == 0) view_.look();
        refresh();
    });
    tick->start(1000);
    refresh();
}

void PhoneDialog::turnOn() {
    view_.look();
    const QString a = view_.address();
    if (a.isEmpty()) {
        QMessageBox::warning(this, windowTitle(), tr("Couldn't start sharing: this computer doesn't seem to be on a home network."));
        return;
    }
    if (!sure(a)) return;
    if (!view_.trusted(a)) view_.trust(a);
    if (QString err; !view_.setOn(true, &err)) QMessageBox::warning(this, windowTitle(), tr("Couldn't start sharing: %1").arg(err));
}

bool PhoneDialog::sure(const QString& address) {
    if (view_.trusted(address)) return true;
    QMessageBox ask(QMessageBox::Warning, windowTitle(), tr("Share on this network?"), QMessageBox::Cancel, this);
    ask.setInformativeText(tr("You haven't shared on this network before (this computer is %1 on it).\n\nOnly say yes at home, or on another network "
                              "you trust. Not on public Wi-Fi: a hotel, coffee shop, pub, restaurant or airport. Your widgets are encrypted, but someone "
                              "there could still send your phone a fake page.").arg(address));
    auto* yes = ask.addButton(tr("I Trust This Network"), QMessageBox::AcceptRole);
    ask.setDefaultButton(QMessageBox::Cancel);
    ask.exec();
    return ask.clickedButton() == yes;
}

void PhoneDialog::refresh() {
    const bool on = view_.on(), paused = view_.paused();
    {
        const QSignalBlocker quiet(on_);
        on_->setChecked(on || paused);
    }
    {
        QStringList all = view_.addresses();
        const QString at = view_.address();
        if (on && !all.contains(at)) all << at;  // (its network's gone for now)
        QStringList shown;
        for (int i = 0; i < address_->count(); ++i) shown << address_->itemText(i);
        const QSignalBlocker quiet(address_);
        if (all != shown) address_->clear(), address_->addItems(all);
        address_->setCurrentIndex(static_cast<int>(all.indexOf(at)));  // none: the one it was on isn't here
    }
    const bool can = on && address_->currentIndex() >= 0;
    address_->setVisible(address_->count() > 1 || (address_->count() && address_->currentIndex() < 0));
    copy_->setEnabled(can);
    unpair_->setEnabled(on);
    here_->setVisible(paused && !view_.addresses().isEmpty());
    const QString link = can ? view_.link(address_->currentText()) : QString();
    if (link.isEmpty()) code_->setPixmap({});
    if (link != drawn_ || link.isEmpty()) {
        drawn_ = link;
        link_->setText(link.isEmpty() ? QString() : link.left(link.indexOf('#')));  // (without the key)
        if (link.isEmpty()) {
            code_->setPixmap({});
            code_->setText(paused ? (view_.addresses().isEmpty() ? tr("Paused: this computer isn't on a home network.")
                                                                 : tr("Paused: this isn't the network you shared on, so no port is open."))
                           : view_.timedOut() ? tr("Off: it turned itself off, as you asked. No port is open.")
                                              : tr("Off: no port is open."));
        } else {
            const qr::Code c = qr::encode(link.toLatin1());
            const int scale = std::max(1, 264 / (c.size + 8));
            QImage img((c.size + 8) * scale, (c.size + 8) * scale, QImage::Format_RGB32);
            img.fill(Qt::white);  // (black on white whatever the theme: scanners expect it)
            QPainter p(&img);
            for (int y = 0; y < c.size; ++y)
                for (int x = 0; x < c.size; ++x)
                    if (c.at(x, y)) p.fillRect((x + 4) * scale, (y + 4) * scale, scale, scale, Qt::black);
            p.end();
            code_->setPixmap(QPixmap::fromImage(img));
        }
    }
    QStringList lines;
    for (const auto& d : view_.server().devices()) lines << tr("<b>%1</b> connected  ·  %2").arg(d.name, d.address);
    if (on && lines.isEmpty()) lines << tr("Scan it with the phone's camera");
    QStringList more;
    if (on && view_.server().bytesSent()) more << tr("%1 KB sent").arg(QLocale().toString(view_.server().bytesSent() / 1024));
    if (view_.offAt()) more << tr("off at %1").arg(QLocale().toString(QDateTime::fromMSecsSinceEpoch(view_.offAt()).time(), QLocale::ShortFormat));
    if (!more.isEmpty()) lines << more.join(QStringLiteral("  ·  "));
    status_->setText(lines.join(QStringLiteral("<br>")));
    // As tall as what's in it now: turning it on adds lines, and wrapped text doesn't push the window
    // out by itself (it would be squeezed over the code instead).
    constexpr int kWidth = 420;
    layout()->activate();
    if (const QSize fit(kWidth, layout()->totalHeightForWidth(kWidth)); fit != size()) setFixedSize(fit);
}

}  // namespace eqb::ui
