#include "ui/QuestsPage.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTableView>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

#include "core/Kits.h"
#include "core/Knowledge.h"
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

QuestsPage::QuestsPage(Gear& gear, QWidget* parent) : Page(parent), gear_(gear) {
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

void QuestsPage::updatePage(const Snapshot& s, bool) {
    if (!loaded_) load();
    bool again = false;
    if (s.status.character != character_) {
        character_ = s.status.character;
        tracked_.clear();
        done_.clear();
        for (const QString& n : settings().value("Quests/" + U(character_) + "/Tracked").toStringList()) tracked_.insert(S(n));
        for (const QString& n : settings().value("Quests/" + U(character_) + "/Done").toStringList()) done_.insert(S(n));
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
    if (again) refilter();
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
        detail_->setHtml("<p>" + tr("Pick a quest.") + "</p>");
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
             tr("Some of these come from a step along the way rather than a drop. Hand-ins don't show in the log, so "
                "mark the quest turned in yourself.") +
             "</small></p>";
    }
    // The page itself, as the wiki writes it (plain text: nothing in it is markup).
    QString text = U(q->text).toHtmlEscaped();
    if (text.size() > 6000) text = text.left(6000) + "...";
    h += "<hr><p style='white-space:pre-wrap'><small>" + text + "</small></p>";
    if (q->page.rfind("https://eqlwiki.com/", 0) == 0)
        h += QString("<p><a href=\"%1\">%2</a></p>").arg(U(q->page).toHtmlEscaped(), tr("The wiki's page"));
    h += "<p><small>" + tr("From the EverQuest Legends wiki (CC BY-SA 4.0).") + "</small></p>";
    detail_->setHtml(h);
}

void QuestsPage::find(const QString& text) { search_->setText(text); }

}  // namespace eqb::ui
