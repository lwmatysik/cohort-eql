#include "ui/QuestsPage.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QTableView>
#include <QTextBrowser>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cstring>

#include "core/Kits.h"
#include "core/Knowledge.h"
#include "core/Store.h"
#include "core/Text.h"
#include "ui/Charts.h"
#include "ui/Gear.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
const QColor kHave(46, 158, 106);
const QColor kReady(46, 158, 106);
enum Show { All, Tracked, Ready, Sky, Epics, Done };
}  // namespace

QuestsPage::QuestsPage(Gear& gear, Store& db, QWidget* parent) : Page(parent), gear_(gear), db_(db) {
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Search quests: a name, an item you need or want, a quest giver, a zone..."));
    search_->setClearButtonEnabled(true);
    classes_ = new QComboBox(this);
    classes_->addItem(tr("For my classes"), QString());
    classes_->addItem(tr("Any class"), QString("*"));
    for (const auto& c : kits::classes()) classes_->addItem(U(c.name), U(c.name));
    show_ = new QComboBox(this);
    show_->addItem(tr("All quests"), All);
    show_->addItem(tr("Tracked"), Tracked);
    show_->addItem(tr("Ready to turn in"), Ready);
    show_->addItem(tr("Plane of Sky"), Sky);
    show_->addItem(tr("Epics"), Epics);
    show_->addItem(tr("Turned in"), Done);
    count_ = new QLabel(this);
    auto* top = new QHBoxLayout;
    top->addWidget(search_, 1);
    top->addWidget(classes_);
    top->addWidget(show_);
    top->addWidget(count_);
    connect(search_, &QLineEdit::textChanged, this, &QuestsPage::refilter);
    connect(classes_, &QComboBox::currentIndexChanged, this, &QuestsPage::refilter);
    connect(show_, &QComboBox::currentIndexChanged, this, &QuestsPage::refilter);

    model_ = new FnModel({{tr("Quest")}, {tr("Starts in")}, {tr("Away"), true}, {tr("Level"), true}, {tr("Classes")},
                          {tr("Items"), true}, {tr("Status")}});
    model_->text = [this](int r, int c) -> QString {
        if (r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const Quest& q = *rows_[static_cast<size_t>(r)];
        switch (c) {
            case 0: return U(q.name);
            case 1: return U(q.head.startZone);
            case 2: return q.hops < 0 ? QString() : q.hops == 0 ? tr("here") : QString::number(q.hops);
            case 3: return q.head.level > 0 ? QString::number(q.head.level) : QString();
            case 4: return U(q.head.classes);
            case 5: return q.parts.empty() ? QString() : QString("%1/%2").arg(q.have).arg(q.parts.size());
            case 6:
                if (done_.count(q.name)) return tr("turned in");
                if (!q.parts.empty() && q.have == static_cast<int>(q.parts.size())) return tr("ready");
                if (tracked_.count(q.name)) return tr("tracked");
                return {};
        }
        return {};
    };
    model_->colour = [this](int r, int c) -> QColor {
        if (c != 6 || r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const Quest& q = *rows_[static_cast<size_t>(r)];
        return !done_.count(q.name) && !q.parts.empty() && q.have == static_cast<int>(q.parts.size()) ? kReady : QColor();
    };
    model_->tooltip = [this](int r, int c) -> QString {
        if (r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const Quest& q = *rows_[static_cast<size_t>(r)];
        if (c == 2 && q.hops > 0) return tr("%1 zones from where you are, by the wiki's connections").arg(q.hops);
        if (c == 5) return tr("Items it uses that you've looted or have in your inventory file");
        return {};
    };
    table_ = makeTable(model_, {300, 200, 50, 50, 180, 60, 80}, this);
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this] { showDetail(); });

    auto* right = new QWidget(this);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(0, 0, 0, 0);
    detail_ = new QTextBrowser(right);
    detail_->setOpenExternalLinks(false);
    detail_->setOpenLinks(false);
    connect(detail_, &QTextBrowser::anchorClicked, this, [this](const QUrl& u) {
        if (u.scheme() == "item") emit openItem(u.path());
        else if (u.scheme() == "step") stepClicked(u.path().toInt());
        else if (u.scheme() == "https" && u.host() == "eqlwiki.com") QDesktopServices::openUrl(u);  // the wiki only
    });
    track_ = new QPushButton(this);
    done_btn_ = new QPushButton(this);
    hunt_ = new QPushButton(tr("Hunt what's missing"), this);
    hunt_->setToolTip(tr("Put the quest's items you don't have yet on your treasure hunt"));
    connect(track_, &QPushButton::clicked, this, [this] {
        const Quest* q = current();
        if (!q) return;
        if (!tracked_.erase(q->name)) tracked_.insert(q->name);
        saveMarks();
    });
    connect(done_btn_, &QPushButton::clicked, this, [this] {
        const Quest* q = current();
        if (!q) return;
        if (!done_.erase(q->name)) {
            done_.insert(q->name);
            tracked_.erase(q->name);
        }
        saveMarks();
    });
    connect(hunt_, &QPushButton::clicked, this, [this] {
        const Quest* q = current();
        if (!q) return;
        const std::string why = S(tr("for %1").arg(U(q->name)));
        for (const std::string& p : q->parts) {
            bool have = false;
            partState(p, &have);
            if (!have && !gear_.huntEntry(p)) gear_.addHunt(p, why);
        }
    });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(track_);
    buttons->addWidget(done_btn_);
    buttons->addStretch(1);
    buttons->addWidget(hunt_);
    rv->addWidget(detail_, 1);
    rv->addLayout(buttons);

    auto* split = new QSplitter(Qt::Horizontal, this);
    split->addWidget(table_);
    split->addWidget(right);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    auto* v = new QVBoxLayout(this);
    v->addLayout(top);
    v->addWidget(split, 1);

    connect(&gear_, &Gear::changed, this, [this] {
        if (!loaded_) return;
        whenShown([this] {
            recount();
            refilter();
        });
    });
}

void QuestsPage::load() {
    loaded_ = true;
    for (const auto& link : knowledge().zoneLinks()) {
        const auto from = knowledge().zonesFor(link.fromKey), to = knowledge().zonesFor(link.toKey);
        if (!from.empty() && !to.empty()) graph_.add(from.front(), to.front(), link.kind, link.note);
    }
    for (auto& e : knowledge().questEntries()) {
        Quest q;
        q.name = std::move(e.name);
        q.page = std::move(e.page);
        q.era = std::move(e.era);
        q.text = std::move(e.text);
        q.head = parseQuestHeader(q.text);
        const auto parsed = Knowledge::parseQuest(q.text, [&](std::string_view l) {
            return std::any_of(e.items.begin(), e.items.end(), [&](const std::string& i) { return ieq(i, l); });
        });
        for (const std::string& item : e.items)
            (questReward(item, q.text, parsed.rewards) ? q.rewards : q.parts).push_back(item);
        if (!q.head.startZone.empty())
            if (const auto ids = knowledge().zonesFor(q.head.startZone); !ids.empty()) q.zoneId = ids.front();
        q.sky = icontains(q.name, "Plane of Sky");
        q.epic = icontains(q.era, "Epic") || icontains(q.name, "Epic");
        all_.push_back(std::move(q));
    }
}

void QuestsPage::updatePage(const Snapshot& s, bool dbChanged) {
    if (!loaded_) load();
    bool again = false;
    if (s.status.character != character_) {
        character_ = s.status.character;
        tracked_.clear();
        done_.clear();
        ticks_.clear();
        for (const QString& n : settings().value("Quests/" + U(character_) + "/Tracked").toStringList()) tracked_.insert(S(n));
        for (const QString& n : settings().value("Quests/" + U(character_) + "/Done").toStringList()) done_.insert(S(n));
        for (const QString& t : settings().value("Quests/" + U(character_) + "/Steps").toStringList())
            if (const auto bar = t.indexOf('|'); bar > 0) ticks_[S(t.mid(bar + 1))] = t.left(bar).toLongLong();
        recount();
        again = true;
    }
    if (s.session.zone != zone_ || again) {
        zone_ = s.session.zone;
        const auto ids = knowledge().zonesFor(zone_);
        hereId_ = ids.empty() ? 0 : ids.front();
        hops_ = hereId_ ? graph_.hops(hereId_) : std::map<int64_t, int>{};
        for (Quest& q : all_) {
            auto it = q.zoneId ? hops_.find(q.zoneId) : hops_.end();
            q.hops = it == hops_.end() ? -1 : it->second;
        }
        again = true;
    }
    // Something you just did ticks its step while you look: read again when something's been saved, at
    // most every few seconds (a fight saves often, and few of its lines are for a quest).
    if (s.status.logId != logId_ || (dbChanged && s.session.lastTs - deedsRead_ >= 5)) {
        const bool other = s.status.logId != logId_;
        logId_ = s.status.logId;
        deedsRead_ = s.session.lastTs;
        readDeeds();
        if (!again && !other) showDetail();
        else again = true;
    }
    if (again) refilter();
}

void QuestsPage::readDeeds() { deeds_ = logId_ ? db_.questDeeds(logId_) : std::vector<Deed>{}; }

QuestsPage::Step QuestsPage::stepState(const Quest& q, const std::string& text, const std::vector<std::string>& items) const {
    Step s;
    s.text = text;
    // What you have by your inventory file, for a step the log didn't see (before it was turned on).
    std::vector<Deed> all = deeds_;
    for (const std::string& i : items)
        if (gear_.held(i)) all.push_back({Deed::Kind::Have, {}, i, 0, 0, 1});
    s.by = questStepDone(text, items, all);
    if (const auto it = ticks_.find(q.name + "\n" + text); it != ticks_.end()) s.ticked = it->second;
    return s;
}

QStringList QuestsPage::stepWords(const Step& s) const {
    const auto when = [](int64_t ts) {
        const QDateTime t = QDateTime::fromSecsSinceEpoch(ts);
        return QLocale().toString(t.date(), "ddd d MMM yyyy") + ", " + QLocale().toString(t.time(), QLocale::ShortFormat);
    };
    QStringList out;
    for (const Deed& d : s.by) {
        const QString npc = U(d.npc), what = U(d.what);
        QString line;
        switch (d.kind) {
        case Deed::Kind::Hail: line = tr("Hailed %1").arg(npc); break;
        case Deed::Kind::Say: line = tr("Said \"%1\" to %2").arg(what, npc); break;
        case Deed::Kind::Give: line = tr("Gave %1 to %2").arg(what, npc); break;
        case Deed::Kind::Loot: line = tr("Got %1").arg(what); break;
        case Deed::Kind::Kill: line = tr("%1 killed").arg(npc.left(1).toUpper() + npc.mid(1)); break;
        case Deed::Kind::Have:
            out << tr("You have %1, by your inventory file: the log doesn't say since when").arg(what);
            continue;
        }
        line = tr("%1 - %2").arg(line, when(d.first));
        if (d.times > 1) line += tr(" (%1 times, last %2)").arg(d.times).arg(when(d.last));
        out << line;
    }
    if (s.by.empty() && s.ticked) out << tr("You ticked this %1").arg(when(s.ticked));
    return out;
}

void QuestsPage::stepClicked(int n) {
    const Quest* q = current();
    if (!q || n < 0 || n >= static_cast<int>(steps_.size())) return;
    const Step s = steps_[static_cast<size_t>(n)];
    const std::string key = q->name + "\n" + s.text;
    const auto save = [this] {
        QStringList l;
        for (const auto& [k, ts] : ticks_) l << QString::number(ts) + "|" + U(k);
        settings().setValue("Quests/" + U(character_) + "/Steps", l);
        showDetail();
    };
    if (s.by.empty() && !s.ticked) {
        ticks_[key] = QDateTime::currentSecsSinceEpoch();
        save();
        return;
    }
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for (const QString& w : stepWords(s)) menu->addAction(QString(w).replace('&', "&&"))->setEnabled(false);
    if (s.by.empty()) {
        menu->addSeparator();
        menu->addAction(tr("Not Done After All"), this, [this, key, save] {
            ticks_.erase(key);
            save();
        });
    }
    menu->popup(QCursor::pos());
}

// The same quest again (a step ticked, an item looted): stay where you'd scrolled to.
void QuestsPage::setDetail(const QString& html, const QString& of) {
    if (html == shownHtml_ && of == shownQuest_) return;
    const int at = of == shownQuest_ ? detail_->verticalScrollBar()->value() : 0;
    shownHtml_ = html;
    shownQuest_ = of;
    detail_->setHtml(html);
    detail_->verticalScrollBar()->setValue(at);
}

QString QuestsPage::partState(const std::string& item, bool* have) const {
    if (const auto* h = gear_.held(item)) {
        *have = true;
        return tr("have (%1)").arg(U(h->where));
    }
    if (const auto* o = gear_.owned(item); o && o->looted > 0) {
        *have = true;
        return tr("looted %1").arg(dateTime(o->last));
    }
    for (const Deed& d : deeds_)
        if (d.kind == Deed::Kind::Give && ieq(d.what, item)) {
            *have = true;
            return tr("gave it to %1, %2").arg(U(d.npc), dateTime(d.last));
        }
    *have = false;
    return {};
}

void QuestsPage::recount() {
    for (Quest& q : all_) {
        q.have = 0;
        for (const std::string& p : q.parts) {
            bool have = false;
            partState(p, &have);
            q.have += have;
        }
    }
}

void QuestsPage::refilter() {
    if (!loaded_) return;
    const QString keep = current() ? U(current()->name) : QString();
    const std::string needle = S(search_->text().trimmed());
    // Which classes: the box's, or yours (your trio), or anyone's.
    std::vector<std::string> classNames;
    const QString pick = classes_->currentData().toString();
    if (pick.isEmpty()) {
        for (const std::string& code : gear_.trio()) classNames.push_back(kits::className(code));
    } else if (pick != "*") {
        classNames.push_back(S(pick));
    }
    const int show = show_->currentData().toInt();
    rows_.clear();
    for (const Quest& q : all_) {
        const bool ready = !q.parts.empty() && q.have == static_cast<int>(q.parts.size());
        if (show == Tracked && !tracked_.count(q.name)) continue;
        if (show == Ready && (!ready || done_.count(q.name))) continue;
        if (show == Sky && !q.sky) continue;
        if (show == Epics && !q.epic) continue;
        if (show == Done && !done_.count(q.name)) continue;
        if (!questForClasses(q.head.classes, classNames)) continue;
        if (!needle.empty()) {
            bool hit = icontains(q.name, needle) || icontains(q.head.giver, needle) || icontains(q.head.startZone, needle) ||
                       icontains(q.head.relatedZones, needle) || icontains(q.head.relatedNpcs, needle);
            for (const auto& i : q.parts) hit = hit || icontains(i, needle);
            for (const auto& i : q.rewards) hit = hit || icontains(i, needle);
            if (!hit && needle.size() >= 4) hit = icontains(q.text, needle);
            if (!hit) continue;
        }
        rows_.push_back(&q);
    }
    // Tracked first (ready ones at the top), then nearest, then by level; turned in last.
    std::stable_sort(rows_.begin(), rows_.end(), [this](const Quest* a, const Quest* b) {
        auto rank = [this](const Quest* q) {
            if (done_.count(q->name)) return 3;
            const bool ready = !q->parts.empty() && q->have == static_cast<int>(q->parts.size());
            return tracked_.count(q->name) ? (ready ? 0 : 1) : 2;
        };
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        const int ha = a->hops < 0 ? 999 : a->hops, hb = b->hops < 0 ? 999 : b->hops;
        if (ha != hb) return ha < hb;
        return a->head.level < b->head.level;
    });
    model_->setRows(static_cast<int>(rows_.size()));
    count_->setText(tr("%1 quests").arg(rows_.size()));
    int select = rows_.empty() ? -1 : 0;
    for (size_t i = 0; i < rows_.size(); ++i)
        if (U(rows_[i]->name) == keep) {
            select = static_cast<int>(i);
            break;
        }
    if (select >= 0) table_->selectRow(select);
    showDetail();
}

const QuestsPage::Quest* QuestsPage::current() const {
    const int r = table_->currentIndex().row();
    return r >= 0 && r < static_cast<int>(rows_.size()) ? rows_[static_cast<size_t>(r)] : nullptr;
}

void QuestsPage::saveMarks() {
    QStringList t, d;
    for (const auto& n : tracked_) t << U(n);
    for (const auto& n : done_) d << U(n);
    settings().setValue("Quests/" + U(character_) + "/Tracked", t);
    settings().setValue("Quests/" + U(character_) + "/Done", d);
    refilter();
}

void QuestsPage::showDetail() {
    const Quest* q = current();
    track_->setEnabled(q);
    done_btn_->setEnabled(q);
    hunt_->setEnabled(q && q->have < static_cast<int>(q->parts.size()));
    track_->setText(q && tracked_.count(q->name) ? tr("Stop tracking") : tr("Track"));
    done_btn_->setText(q && done_.count(q->name) ? tr("Not turned in") : tr("I turned it in"));
    if (!q) {
        steps_.clear();
        setDetail("<p>" + tr("Pick a quest.") + "</p>", {});
        return;
    }
    auto esc = [](const std::string& s) { return U(s).toHtmlEscaped(); };
    QString h = QString("<h3>%1</h3>").arg(esc(q->name));
    QStringList facts;
    if (!q->head.giver.empty()) facts << tr("From <b>%1</b>").arg(esc(q->head.giver));
    if (!q->head.startZone.empty()) facts << tr("in %1").arg(esc(q->head.startZone));
    if (q->head.level > 0) facts << tr("level %1+").arg(q->head.level);
    if (!q->head.classes.empty()) facts << tr("for %1").arg(esc(q->head.classes));
    if (!facts.isEmpty()) h += "<p>" + facts.join(" · ") + "</p>";
    // The way there, by the wiki's zone connections.
    if (q->zoneId && hereId_ && q->zoneId != hereId_) {
        const auto route = graph_.route(hereId_, q->zoneId);
        if (!route.empty()) {
            QStringList steps{esc(zone_)};
            for (const auto& hop : route) {
                QString name;
                for (const auto& z : knowledge().zones())
                    if (z.id == hop.to) {
                        name = U(z.name);
                        break;
                    }
                steps << (hop.kind == "walk" ? name.toHtmlEscaped() : tr("%1 (%2)").arg(name.toHtmlEscaped(), U(hop.note).toHtmlEscaped()));
            }
            h += "<p><small>" + tr("Getting there: %1").arg(steps.join(" → ")) + "</small></p>";
        }
    }
    auto itemLink = [&](const std::string& i) {
        return QString("<a href=\"item:%1\">%2</a>").arg(QString(QUrl::toPercentEncoding(U(i))), esc(i));
    };
    if (!q->rewards.empty()) {
        QStringList r;
        for (const auto& i : q->rewards) r << itemLink(i);
        h += "<p><b>" + tr("Rewards") + "</b>: " + r.join(", ") + "</p>";
    }
    if (!q->parts.empty()) {
        h += "<p><b>" + tr("Items it uses") + "</b> " + tr("(%1 of %2 found)").arg(q->have).arg(q->parts.size()) +
             "</p><table cellspacing=3>";
        for (const auto& i : q->parts) {
            bool have = false;
            const QString state = partState(i, &have);
            const bool hunted = gear_.huntEntry(i) != nullptr;
            h += QString("<tr><td style='color:%1'>%2</td><td>%3%4</td><td><small>%5</small></td></tr>")
                     .arg(have ? kHave.name() : QString("#888"), have ? "✓" : "✗", itemLink(i), hunted && !have ? " ⌖" : "",
                          state.toHtmlEscaped());
        }
        h += "</table><p><small>" +
             tr("Some of these come from a step along the way rather than a drop. When you're done with the whole "
                "quest, mark it turned in yourself.") +
             "</small></p>";
    }
    h += "<hr>" + pageHtml(*q);
    if (q->page.rfind("https://eqlwiki.com/", 0) == 0)
        h += QString("<p><a href=\"%1\">%2</a></p>").arg(U(q->page).toHtmlEscaped(), tr("The wiki's page"));
    h += "<p><small>" + tr("From the EverQuest Legends wiki (CC BY-SA 4.0).") + "</small></p>";
    setDetail(h, U(q->name));
}

// The wiki's page laid out: its sections as headings, steps as a numbered list, its warnings in a
// box, dialogue as a conversation, and the quest's items linked (✓ where you have one).
QString QuestsPage::pageHtml(const Quest& q) const {
    const QPalette pal = palette();
    const QColor base = pal.color(QPalette::Base), text = pal.color(QPalette::Text);
    auto mix = [](const QColor& a, const QColor& b, double t) {
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                a.blueF() + (b.blueF() - a.blueF()) * t)
            .name();
    };
    const QString dim = mix(base, text, 0.55), accent = pal.color(QPalette::Link).name();
    const QString noteBg = mix(base, QColor(70, 140, 230), 0.16), warnBg = mix(base, QColor(235, 160, 40), 0.20);
    const QString warnFg = mix(text, QColor(245, 170, 50), 0.55), sayBg = mix(base, text, 0.06);

    // The quest's own items, longest first, so "Head of the Valiant" wins over a shorter name in it.
    std::vector<std::pair<QString, bool>> items;  // name, have it (rewards: false)
    for (const auto& i : q.parts) {
        bool have = false;
        partState(i, &have);
        items.emplace_back(U(i), have);
    }
    for (const auto& i : q.rewards) items.emplace_back(U(i), false);
    std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    auto letter = [](QChar c) { return c.isLetterOrNumber() || c == '\'' || c == '`'; };
    auto linked = [&](const std::string& raw) {
        const QString s = U(raw);
        QString out;
        int at = 0;
        while (at < s.size()) {
            int best = -1;
            size_t which = 0;
            for (size_t k = 0; k < items.size(); ++k) {
                for (int f = s.indexOf(items[k].first, at, Qt::CaseInsensitive); f >= 0;
                     f = s.indexOf(items[k].first, f + 1, Qt::CaseInsensitive)) {
                    const int end = f + static_cast<int>(items[k].first.size());
                    if ((f > 0 && letter(s[f - 1])) || (end < s.size() && letter(s[end]))) continue;  // inside a word
                    if (best < 0 || f < best) best = f, which = k;
                    break;
                }
            }
            if (best < 0) break;
            const auto& [name, have] = items[which];
            out += s.mid(at, best - at).toHtmlEscaped();
            out += QString("<a href=\"item:%1\">%2</a>")
                       .arg(QString(QUrl::toPercentEncoding(name)), s.mid(best, name.size()).toHtmlEscaped());
            if (have) out += QString("<span style='color:%1'>&nbsp;✓</span>").arg(kHave.name());
            at = best + static_cast<int>(name.size());
        }
        return out + s.mid(at).toHtmlEscaped();
    };

    using K = QuestLine::Kind;
    const auto lines = questLines(q.text);
    QString h, facts;
    K open = K::Text;  // the list or conversation being written, if any
    auto close = [&] {
        if (open == K::Step || open == K::Numbered) h += "</ol>";
        else if (open == K::YouSay) h += "</table>";
        open = K::Text;
    };
    auto isItem = [&](const std::string& s) {
        return std::any_of(items.begin(), items.end(), [&](const auto& i) { return i.first.compare(U(s), Qt::CaseInsensitive) == 0; });
    };
    auto isReward = [&](const std::string& s) {
        return std::any_of(q.rewards.begin(), q.rewards.end(), [&](const std::string& r) { return ieq(r, s); });
    };
    // "The Beginning", "Quick way to raise your TrueSpirit faction": a title without its colon.
    auto title = [&](const std::string& s) {
        if (s.empty() || s.size() > 50 || !std::isupper(static_cast<unsigned char>(s[0])) || isItem(s)) return false;
        if (std::strchr(".!?):;,'\"", s.back())) return false;
        return std::count(s.begin(), s.end(), ' ') < 8;
    };
    bool rewards = false;  // in the page's own "Rewards:" list, which the Rewards line above already gives
    std::vector<QuestLine> kept;
    for (size_t i = 0; i < lines.size(); ++i) {
        const QuestLine& l = lines[i];
        if (l.kind == K::Heading) {
            rewards = (ieq(l.text, "Rewards") || ieq(l.text, "Reward")) && !q.rewards.empty();
            if (rewards) {  // the heading too, unless something in it isn't one of the rewards above
                bool all = true;
                for (size_t j = i + 1; j < lines.size() && lines[j].kind == K::Text; ++j) all = all && isReward(lines[j].text);
                if (all) continue;
            }
        } else if (rewards && l.kind == K::Text && isReward(l.text)) {
            continue;
        } else if (l.kind != K::Text) {
            rewards = false;
        }
        if (l.kind == K::Fact && (ieq(l.text, "Various") || ieq(l.text, "None") || ieq(l.text, "N/A"))) continue;
        kept.push_back(l);
    }
    // Newer pages list their steps without dashes: two or more such lines together are steps too.
    const auto action = [](const QuestLine& l) { return l.kind == K::Text && l.text.size() <= 260 && questAction(l.text); };
    std::vector<size_t> plain;
    for (size_t i = 0; i < kept.size(); ++i)
        if (action(kept[i]) && ((i && action(kept[i - 1])) || (i + 1 < kept.size() && action(kept[i + 1])))) plain.push_back(i);
    for (size_t i : plain) kept[i].kind = K::Step;

    std::vector<std::string> names = q.parts;
    names.insert(names.end(), q.rewards.begin(), q.rewards.end());
    steps_.clear();
    // A step's tick: done (click it: when), or an empty circle to tick it yourself. None on what isn't a
    // thing to do (a faction hit, a price).
    const auto tick = [&](const QuestLine& l) -> QString {
        if (!questAction(l.text)) return {};
        steps_.push_back(stepState(q, l.text, names));
        const Step& s = steps_.back();
        const bool done = !s.by.empty() || s.ticked;
        return QString("&nbsp;&nbsp;<a href=\"step:%1\" title=\"%2\" style='text-decoration:none; color:%3'>%4</a>")
            .arg(steps_.size() - 1)
            .arg((done ? stepWords(s).join("\n") : tr("Not seen in the log. Click if you've done it.")).toHtmlEscaped(),
                 done ? kHave.name() : dim, done ? "<b>✓</b>" : "○");
    };
    for (const QuestLine& l : kept) {
        const K want = l.kind == K::NpcSays ? K::YouSay : l.kind;
        if (want != open) close();
        switch (l.kind) {
        case K::Fact:
            facts += QString("<span style='color:%1'>%2:</span> %3<br>").arg(dim, U(l.who).toHtmlEscaped(), linked(l.text));
            break;
        case K::Heading:
            h += QString("<h4 style='margin-top:14px; margin-bottom:4px; color:%1'>%2</h4>").arg(accent, U(l.text).toHtmlEscaped());
            break;
        case K::Step:
        case K::Numbered:
            if (open != l.kind) h += "<ol style='margin-top:2px; margin-bottom:6px'>", open = l.kind;
            if (l.optional)
                h += QString("<li style='margin-bottom:3px; color:%1'><i>%2</i> · %3</li>").arg(dim, tr("optional"), linked(l.text) + tick(l));
            else
                h += "<li style='margin-bottom:3px'>" + linked(l.text) + tick(l) + "</li>";
            break;
        case K::Note:
            h += QString("<table width='100%' cellpadding=8 cellspacing=0 style='margin-top:6px; margin-bottom:6px; "
                         "background-color:%1'><tr><td>%2%3</td></tr></table>")
                     .arg(l.important ? warnBg : noteBg,
                          l.important ? QString("<b style='color:%1'>%2</b> ").arg(warnFg, tr("⚠ Important"))
                          : istartsWith(l.text, "note") ? QString()  // "Notes on faction: ..." labels itself
                                                         : QString("<b style='color:%1'>%2</b> ").arg(accent, tr("Note")),
                          linked(l.text));
            break;
        case K::YouSay:
        case K::NpcSays:
            if (open != K::YouSay)
                h += QString("<table width='100%' cellpadding=4 cellspacing=0 style='margin-top:4px; margin-bottom:6px; "
                             "background-color:%1'>").arg(sayBg),
                    open = K::YouSay;
            h += QString("<tr><td width='22%' valign=top style='color:%1'><b>%2</b></td><td><i>%3</i></td></tr>")
                     .arg(l.kind == K::YouSay ? accent : dim,
                          l.kind == K::YouSay ? tr("You") : U(l.who).toHtmlEscaped(), linked(l.text));
            break;
        case K::Text:
            if (title(l.text))
                h += "<p style='margin-top:10px; margin-bottom:2px'><b>" + U(l.text).toHtmlEscaped() + "</b></p>";
            else
                h += "<p style='margin-top:4px; margin-bottom:4px'>" + linked(l.text) + "</p>";
            break;
        }
    }
    close();
    if (!facts.isEmpty()) h = "<p>" + facts + "</p>" + h;
    return h;
}

void QuestsPage::captureExtras(const QString& prefix) {
    const int classes = classes_->currentIndex(), show = show_->currentIndex();
    classes_->setCurrentIndex(1);  // "Any class"
    show_->setCurrentIndex(0);
    int k = 0;
    for (const char* name : {"Shadow Knight Epic Quest", "Aegis of Life Quest", "Wizard Epic Quest"}) {
        find(name);
        table_->selectRow(0);
        QApplication::processEvents();
        QTextDocument* doc = detail_->document();
        doc->setTextWidth(detail_->viewport()->width());
        QImage img(detail_->viewport()->width(), static_cast<int>(doc->size().height()) + 8, QImage::Format_ARGB32);
        img.fill(detail_->palette().color(QPalette::Base));
        QPainter p(&img);
        QAbstractTextDocumentLayout::PaintContext ctx;
        ctx.palette = detail_->palette();
        doc->documentLayout()->draw(&p, ctx);
        p.end();
        img.save(QString("%1-quest%2.png").arg(prefix).arg(k++));
    }
    find(QString());
    classes_->setCurrentIndex(classes);
    show_->setCurrentIndex(show);
}

void QuestsPage::find(const QString& text) { search_->setText(text); }

}  // namespace eqb::ui
