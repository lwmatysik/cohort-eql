#include "ui/SearchPage.h"

#include <QDesktopServices>
#include <QAbstractItemView>
#include <QTimer>
#include <QStyledItemDelegate>
#include <QStandardItemModel>
#include <QPainter>
#include <QCompleter>
#include <QApplication>
#include <QElapsedTimer>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBrowser>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>
#include <map>
#include <unordered_map>

#include "core/Exalt.h"
#include "core/Knowledge.h"
#include "core/Tracker.h"
#include "ui/Exalts.h"
#include "ui/Gear.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
constexpr int kShown = 6;  // results a section shows before "Show all"
constexpr int kKindRole = Qt::UserRole + 1, kLinkRole = Qt::UserRole + 2, kKeepRole = Qt::UserRole + 3;

// A drop-down row: its icon and name, and what kind of thing it is on the right, dim.
class HitDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        const QString name = opt.text, kind = i.data(kKindRole).toString();
        opt.text.clear();
        const QStyle* st = opt.widget ? opt.widget->style() : QApplication::style();
        st->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);
        const QRect text = st->subElementRect(QStyle::SE_ItemViewItemText, &opt, opt.widget);
        const int kw = opt.fontMetrics.horizontalAdvance(kind) + 16;
        QColor fg = opt.palette.color(opt.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text);
        p->save();
        p->setPen(fg);
        p->drawText(text.adjusted(4, 0, -kw, 0), Qt::AlignVCenter | Qt::AlignLeft,
                    opt.fontMetrics.elidedText(name, Qt::ElideRight, std::max(20, text.width() - kw - 4)));
        fg.setAlphaF(0.55);
        p->setPen(fg);
        p->drawText(text.adjusted(0, 0, -8, 0), Qt::AlignVCenter | Qt::AlignRight, kind);
        p->restore();
    }
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        QSize s = QStyledItemDelegate::sizeHint(o, i);
        s.setHeight(std::max(s.height(), 26));
        return s;
    }
};

// Runs `f` when you put the focus in the watched widget: a click in it, Tab, or a shortcut. Not when
// the focus only comes back to it - from a pop-up closing (its own suggestions: reopening them then
// would trap every click, as a Wayland pop-up takes all input until it's dismissed) or from
// switching back to the window.
class OnFocus : public QObject {
public:
    OnFocus(QObject* parent, std::function<void()> f) : QObject(parent), f_(std::move(f)) {}
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() != QEvent::FocusIn) return false;
        switch (static_cast<QFocusEvent*>(e)->reason()) {
            case Qt::MouseFocusReason:
            case Qt::TabFocusReason:
            case Qt::BacktabFocusReason:
            case Qt::ShortcutFocusReason:
            case Qt::OtherFocusReason:  // (setFocus(): the menu's Search Everything)
                QTimer::singleShot(0, this, f_);  // (after the click that focused it)
                break;
            default:  // PopupFocusReason, ActiveWindowFocusReason, MenuBarFocusReason, NoFocusReason
                break;
        }
        return false;
    }

private:
    std::function<void()> f_;
};

// When the watched pop-up last closed.
class OnHide : public QObject {
public:
    explicit OnHide(QObject* parent) : QObject(parent) { since.start(); }
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Hide) since.restart();
        return false;
    }
    QElapsedTimer since;
};

QStringList wordsOf(const QString& q) { return q.simplified().split(' ', Qt::SkipEmptyParts); }

bool matchesAll(const QString& text, const QStringList& words) {
    return std::all_of(words.begin(), words.end(), [&](const QString& w) { return text.contains(w, Qt::CaseInsensitive); });
}

// How well `name` matches the whole query: 0 exactly, 1 starts with it, 2 a word in it starts with
// it, 3 has it somewhere (or only has every word).
int scoreOf(const QString& name, const QString& q) {
    if (name.compare(q, Qt::CaseInsensitive) == 0) return 0;
    if (name.startsWith(q, Qt::CaseInsensitive)) return 1;
    const int at = static_cast<int>(name.indexOf(q, 0, Qt::CaseInsensitive));
    if (at > 0 && !name[at - 1].isLetterOrNumber()) return 2;
    return 3;
}

QString link(const QString& kind, const QString& v, const QString& m = {}) {
    QUrl u;
    u.setScheme("cohort");
    u.setHost(kind);
    QUrlQuery q;
    q.addQueryItem("v", QString(QUrl::toPercentEncoding(v)));
    if (!m.isEmpty()) q.addQueryItem("m", QString(QUrl::toPercentEncoding(m)));
    u.setQuery(q);
    return u.toString(QUrl::FullyEncoded);
}

QString wikiLink(const QString& page) {
    return "https://eqlwiki.com/" + QString(QUrl::toPercentEncoding(QString(page).replace(' ', '_'), "/:"));
}

QString clip(QString s, int n) {
    s = s.simplified();
    if (s.size() <= n) return s;
    const int cut = static_cast<int>(s.lastIndexOf(' ', n));
    return s.left(cut > n / 2 ? cut : n) + QString::fromUtf8("…");
}

QString esc(const std::string& s) { return U(s).toHtmlEscaped(); }
}  // namespace

int SearchPage::Section::best() const {
    int b = 9;
    for (const auto& r : results) b = std::min(b, r.score);
    return b;
}

SearchPage::SearchPage(Store& db, Gear& gear, QWidget* parent) : Page(parent), db_(db), gear_(gear) {
    box_ = new QLineEdit(this);
    box_->setPlaceholderText(tr("Search items, mobs, zones, quests, exaltations, spells, AAs..."));
    box_->setClearButtonEnabled(true);
    QFont f = box_->font();
    f.setPointSizeF(f.pointSizeF() * 1.2);
    box_->setFont(f);
    auto* go = new QPushButton(tr("Search"), this);
    connect(box_, &QLineEdit::returnPressed, this, [this] { search(box_->text()); });
    auto* typing = new QTimer(this);  // results as you type (remembered as a search on Enter)
    typing->setSingleShot(true);
    typing->setInterval(180);
    connect(typing, &QTimer::timeout, this, [this] {
        query_ = box_->text().simplified();
        expanded_.clear();
        run();
    });
    connect(box_, &QLineEdit::textEdited, typing, qOverload<>(&QTimer::start));
    connect(go, &QPushButton::clicked, this, [this] { search(box_->text()); });
    stats_ = new QLabel(this);
    stats_->setEnabled(false);
    view_ = new QTextBrowser(this);
    view_->setOpenLinks(false);
    view_->setFrameShape(QFrame::NoFrame);
    connect(view_, &QTextBrowser::anchorClicked, this, &SearchPage::clicked);
    auto* top = new QHBoxLayout;
    top->addWidget(box_, 1);
    top->addWidget(go);
    auto* v = new QVBoxLayout(this);
    v->addLayout(top);
    v->addWidget(stats_);
    v->addWidget(view_, 1);
    connect(&gear_, &Gear::changed, this, [this] {
        if (!query_.isEmpty() && isVisible()) run();  // hunted from here: say so
    });
    render();
}

void SearchPage::updatePage(const Snapshot& s, bool) { logId_ = s.status.logId; }

void SearchPage::focusBox() {
    box_->setFocus(Qt::ShortcutFocusReason);
    box_->selectAll();
}

void SearchPage::search(const QString& text) {
    query_ = text.simplified();
    if (query_.size() >= 2) {  // remembered, newest first
        QStringList r = recent();
        r.removeIf([&](const QString& x) { return x.compare(query_, Qt::CaseInsensitive) == 0; });
        r.prepend(query_);
        settings().setValue("Search/Recent", QStringList(r.mid(0, 8)));
    }
    if (box_->text() != text) box_->setText(text);
    expanded_.clear();
    run();
}

QStringList SearchPage::recent() const { return settings().value("Search/Recent").toStringList(); }

std::vector<SearchPage::Hit> SearchPage::suggest(const QString& text, int n) const {
    std::vector<Hit> out;
    const QString q = text.simplified();
    if (q.size() < 2) return out;
    struct Ranked {
        const Result* r;
        QString kind;
        int section;
    };
    const auto sections = gather(q);
    // Sections in a fixed order for ties: items first, as what's looked for most.
    static const QStringList kOrder = {"items", "mobs", "zones", "quests", "exalts", "spells", "aas"};
    const QHash<QString, QString> kKind = {{"items", tr("item")},        {"mobs", tr("mob")},      {"zones", tr("zone")}, {"quests", tr("quest")},
                                           {"exalts", tr("exaltation")}, {"spells", tr("spell")}, {"aas", tr("AA")}};
    std::vector<Ranked> all;
    for (const auto& s : sections)
        for (const auto& r : s.results) all.push_back({&r, kKind.value(s.key), static_cast<int>(kOrder.indexOf(s.key))});
    // The best match, then yours (looted, killed), then by kind, then the shorter name.
    std::stable_sort(all.begin(), all.end(), [](const Ranked& a, const Ranked& b) {
        if (a.r->score != b.r->score) return a.r->score < b.r->score;
        if (a.r->yours != b.r->yours) return a.r->yours;
        if (a.section != b.section) return a.section < b.section;
        return a.r->title.size() < b.r->title.size();
    });
    for (const auto& x : all) {
        if (static_cast<int>(out.size()) == n) break;
        out.push_back({x.r->title, x.kind, x.r->link, x.r->icon});
    }
    return out;
}

void SearchPage::open(const QString& l) { clicked(QUrl(l)); }

void SearchPage::attach(QLineEdit* box) {
    auto* model = new QStandardItemModel(box);
    auto* c = new QCompleter(model, box);
    c->setWidget(box);  // (not setCompleter: the box's own text isn't replaced by what's picked)
    c->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
    c->setCompletionRole(kKeepRole);
    c->setMaxVisibleItems(10);
    c->popup()->setItemDelegate(new HitDelegate(c->popup()));
    c->popup()->setIconSize(QSize(20, 20));
    auto* hidden = new OnHide(c->popup());
    c->popup()->installEventFilter(hidden);
    auto show = [c, box] {
        if (c->completionModel()->rowCount() == 0) {
            c->popup()->hide();
            return;
        }
        c->complete(QRect(0, 0, box->width(), box->height()));  // as wide as the box: one piece
    };
    auto fill = [this, model, show, box] {
        model->clear();
        const QString t = box->text();
        if (t.trimmed().size() < 2) {
            if (t.trimmed().isEmpty() && box->hasFocus())  // empty: what you searched lately
                for (const QString& r : recent()) {
                    auto* it = new QStandardItem(r);
                    it->setData(tr("recent"), kKindRole);
                    it->setData("recent:" + r, kLinkRole);
                    it->setData(t, kKeepRole);
                    model->appendRow(it);
                }
            show();
            return;
        }
        for (const Hit& h : suggest(t, 8)) {
            auto* it = new QStandardItem(h.title);
            it->setData(h.kind, kKindRole);
            it->setData(h.link, kLinkRole);
            it->setData(t, kKeepRole);
            static const QIcon blank = [] {  // (rows without one line up with the rest)
                QPixmap px(20, 20);
                px.fill(Qt::transparent);
                return QIcon(px);
            }();
            it->setIcon(h.icon.isEmpty()                ? blank
                        : h.icon.startsWith("spell:") ? QIcon(abilityIcon(h.icon.mid(6)))
                                                       : QIcon(itemIcon(S(h.icon))));
            model->appendRow(it);
        }
        show();
    };
    auto* typing = new QTimer(box);
    typing->setSingleShot(true);
    typing->setInterval(120);
    connect(typing, &QTimer::timeout, this, fill);
    connect(box, &QLineEdit::textEdited, typing, qOverload<>(&QTimer::start));
    box->installEventFilter(new OnFocus(box, [box, fill, hidden] {
        // Not straight back after it closed: whatever closed it (a click, Escape) wasn't asking for it.
        // And only into the window you're using.
        if (box->text().trimmed().isEmpty() && hidden->since.elapsed() > 500 && QApplication::activeWindow() == box->window())
            fill();
    }));
    // Enter on a picked one opens it; the completer passes the Enter on to the box too, so that
    // one isn't also a full search.
    auto picked = std::make_shared<bool>(false);
    connect(c, qOverload<const QModelIndex&>(&QCompleter::activated), this, [this, box, picked](const QModelIndex& i) {
        *picked = true;
        QTimer::singleShot(0, box, [picked] { *picked = false; });
        const QString l = i.data(kLinkRole).toString();
        if (l.startsWith("recent:")) {
            box->setText(l.mid(7));
            emit searchRequested(l.mid(7));
        } else {
            open(l);
        }
    });
    connect(box, &QLineEdit::returnPressed, this, [this, box, picked, c] {
        if (*picked) return;
        c->popup()->hide();
        emit searchRequested(box->text());
    });
}

void SearchPage::run() {
    QElapsedTimer t;
    t.start();
    sections_ = query_.size() >= 2 ? gather(query_) : std::vector<Section>{};
    size_t n = 0;
    for (const auto& s : sections_) n += s.results.size();
    stats_->setText(query_.isEmpty() ? QString() : tr("%1 results · %2 ms").arg(n).arg(t.elapsed()));
    render();
}

std::vector<SearchPage::Section> SearchPage::gather(const QString& q) const {
    const QStringList words = wordsOf(q);
    // The store's filters take one string: the longest word; the rest are checked here.
    QString longest;
    for (const QString& w : words)
        if (w.size() > longest.size()) longest = w;
    const Knowledge& k = knowledge();
    std::unordered_map<std::string, QString> zoneNames;  // zone key -> the wiki's name
    std::vector<Knowledge::Zone> zones = k.zones();
    for (const auto& z : zones) zoneNames.emplace(Knowledge::zoneKey(z.name), U(z.name));
    auto zoneName = [&](const std::string& key) {
        auto it = zoneNames.find(key);
        return it != zoneNames.end() ? it->second : U(key);
    };
    std::vector<Section> out;

    // --- items: yours first (what you've looted, how often), then the wiki's ---
    {
        Section s{"items", tr("Items"), {}};
        struct Yours {
            int64_t qty = 0, last = 0;
            std::string asLooted;
        };
        std::map<std::string, Yours> yours;  // by item key
        if (logId_)
            for (const auto& l : db_.loot(logId_, S(longest), 5000)) {
                if (!matchesAll(U(l.item), words)) continue;
                Yours& y = yours[Gear::key(l.item)];
                y.qty += l.qty;
                if (l.ts > y.last) y.last = l.ts, y.asLooted = l.item;
            }
        std::map<std::string, std::string> names;  // key -> name to show (the wiki's, else as looted)
        for (const auto& [key, y] : yours) names[key] = y.asLooted;
        for (const auto& n : k.search(S(q), 40)) names.emplace(Gear::key(n), n);
        for (const auto& [key, name] : names) {
            Result r;
            const auto info = k.item(name);
            const QString shown = info ? U(info->name) : U(name);
            r.title = shown;
            r.link = link("item", U(name));
            r.score = scoreOf(shown, q);
            r.yours = yours.count(key) > 0;
            r.icon = U(name);
            QStringList tags;
            if (gear_.huntEntry(name)) tags << QString::fromUtf8("⚑ ") + tr("on your hunt");
            if (const Gear::Rank rk = gear_.bestRank(name); rk.place == 1)
                tags << tr("your kit's pick for %1 (%2)").arg(U(rk.slot), U(rk.role));
            else if (rk.place > 1)
                tags << tr("#%1 for %2 (%3)").arg(rk.place).arg(U(rk.slot), U(rk.role));
            if (auto y = yours.find(key); y != yours.end())
                tags << tr("you've looted %1, last %2").arg(y->second.qty).arg(dateTime(y->second.last));
            QString html;
            if (!tags.isEmpty()) html += tags.join(QStringLiteral(" · ")).toHtmlEscaped() + "<br>";
            if (const QString ex = exaltShort(name, &gear_); !ex.isEmpty())
                html += QStringLiteral("<span style='color:%1'>%2</span><br>")
                            .arg(exaltWanted(name, &gear_) ? exaltColour().name() : QStringLiteral("inherit"), ex.toHtmlEscaped());
            if (info) {
                QStringList from;
                for (const auto& d : info->drops) {
                    if (from.size() == 3) break;
                    from << (d.mob.empty() ? esc(d.zone) : tr("%1 (%2)").arg(esc(d.mob), esc(d.zone)));
                }
                if (!from.isEmpty())
                    html += tr("Drops from %1").arg(from.join(", ")) + (info->drops.size() > 3 ? tr(" +%1 more").arg(info->drops.size() - 3) : "");
                else if (!info->quests.empty()) html += tr("Quest: %1").arg(esc(info->quests.front()));
                else if (!info->crafts.empty()) html += tr("Crafted with %1").arg(esc(info->crafts.front().tradeskill));
                else if (const std::string src = k.trioSource(name); !src.empty()) html += esc(src);
            }
            r.html = html;
            if (!gear_.huntEntry(name)) r.hunt = link("hunt", U(info ? info->name : name));
            s.results.push_back(std::move(r));
        }
        out.push_back(std::move(s));
    }

    // --- mobs: what you've killed, and the wiki's named (where they spawn) ---
    {
        Section s{"mobs", tr("Mobs"), {}};
        std::map<std::string, size_t> byKey;
        if (logId_)
            for (const auto& m : db_.killsByMob(logId_, S(longest), 200)) {
                if (!matchesAll(U(m.mob), words)) continue;
                Result r;
                r.title = U(m.mob);
                r.link = link("mob", U(m.mob));
                r.score = scoreOf(r.title, q);
                r.yours = true;
                r.html = tr("Killed %1 times (%2 by you), last %3 in %4")
                             .arg(m.kills)
                             .arg(m.byYou)
                             .arg(dateTime(m.last), esc(m.zone));
                byKey[mobKey(m.mob)] = s.results.size();
                s.results.push_back(std::move(r));
            }
        for (const auto& n : k.searchNamed(S(q), 40)) {
            QString line = n.level.empty() ? QString() : tr("Level %1").arg(esc(n.level));
            line += (line.isEmpty() ? "" : " · ") + zoneName(n.zoneKey).toHtmlEscaped();
            if (!n.respawn.empty()) line += " · " + tr("respawn %1").arg(clip(U(n.respawn), 60).toHtmlEscaped());
            if (n.rare) line += " · " + tr("rare");
            const QString map = QStringLiteral(" · <a href='%1'>%2</a>").arg(link("map", zoneName(n.zoneKey), U(n.name)), tr("Show on map"));
            if (auto it = byKey.find(mobKey(n.name)); it != byKey.end()) {  // one you've killed: one result
                s.results[it->second].html += "<br>" + line + map;
                continue;
            }
            Result r;
            r.title = U(n.name);
            r.link = link("map", zoneName(n.zoneKey), U(n.name));
            r.score = scoreOf(r.title, q);
            r.html = line + map;
            byKey[mobKey(n.name)] = s.results.size();
            s.results.push_back(std::move(r));
        }
        out.push_back(std::move(s));
    }

    // --- zones ---
    {
        Section s{"zones", tr("Zones"), {}};
        std::set<std::string> seen;
        for (const auto& z : zones) {
            if (!matchesAll(U(z.name) + ' ' + U(z.shortName), words) || !seen.insert(Knowledge::zoneKey(z.name)).second) continue;
            Result r;
            r.title = U(z.name);
            r.link = link("map", U(z.name));
            r.score = std::min(scoreOf(r.title, q), scoreOf(U(z.shortName), q));
            QStringList bits;
            if (!z.levels.empty()) bits << tr("Levels %1").arg(esc(z.levels));
            if (!z.era.empty()) bits << esc(z.era);
            if (!z.shortName.empty()) bits << esc(z.shortName);
            r.html = bits.join(" · ");
            s.results.push_back(std::move(r));
        }
        out.push_back(std::move(s));
    }

    // --- quests ---
    {
        Section s{"quests", tr("Quests"), {}};
        for (const auto& qh : k.searchQuests(S(q), 40)) {
            Result r;
            r.title = U(qh.name);
            r.link = link("quest", U(qh.name));
            r.score = scoreOf(r.title, q);
            r.html = (qh.era.empty() ? QString() : esc(qh.era) + " · ") + clip(U(qh.text), 220).toHtmlEscaped();
            s.results.push_back(std::move(r));
        }
        out.push_back(std::move(s));
    }

    // --- exaltations: by effect, the items that give it ---
    {
        Section s{"exalts", tr("Exaltations"), {}};
        std::map<std::string, std::vector<const Knowledge::EffectItem*>> byEffect;
        for (const auto& e : k.exaltables())
            if (matchesAll(U(e.effect), words)) byEffect[e.effect].push_back(&e);
        for (const auto& [effect, items] : byEffect) {
            Result r;
            r.title = U(effect);
            r.link = link("exalt", U(effect));
            r.icon = U(items.front()->item);
            r.score = scoreOf(r.title, q);
            QStringList names;
            for (const auto* e : items)
                if (names.size() < 4) names << U(e->item).toHtmlEscaped();
            QString line = tr("%1 exaltation (a +%2 item takes it) · on %3")
                               .arg(QString::fromLatin1(exalt::kindName(items.front()->kind)))
                               .arg(exalt::slotLevel(items.front()->kind))
                               .arg(names.join(", ") + (items.size() > 4 ? tr(" +%1 more").arg(items.size() - 4) : QString()));
            switch (gear_.exaltHave({items.front()->kind, effect})) {
                case Gear::Have::New: line += QStringLiteral(" · <span style='color:%1'>%2</span>").arg(exaltColour().name(), tr("new to you")); break;
                case Gear::Have::Better: line += QStringLiteral(" · <span style='color:%1'>%2</span>").arg(exaltColour().name(), tr("better than yours")); break;
                case Gear::Have::Owned: line += " · " + tr("you have it"); break;
                case Gear::Have::Unknown: break;
            }
            r.html = line;
            s.results.push_back(std::move(r));
        }
        out.push_back(std::move(s));
    }

    // --- spells ---
    {
        Section s{"spells", tr("Spells"), {}};
        for (const auto& sp : k.searchSpells(S(q), 40)) {
            Result r;
            r.title = U(sp.name);
            r.link = wikiLink(U(sp.name));
            r.icon = "spell:" + U(sp.name);
            r.score = scoreOf(r.title, q);
            QStringList bits;
            if (!sp.classes.empty()) bits << esc(sp.classes);
            if (sp.mana > 0) bits << tr("%1 mana").arg(sp.mana);
            if (!sp.duration.empty()) bits << esc(sp.duration);
            r.html = bits.join(" · ") + (sp.description.empty() ? QString() : "<br>" + clip(U(sp.description), 220).toHtmlEscaped());
            s.results.push_back(std::move(r));
        }
        out.push_back(std::move(s));
    }

    // --- AAs ---
    {
        Section s{"aas", tr("AAs"), {}};
        for (const auto& aa : k.aas()) {
            if (!matchesAll(U(aa.name), words)) continue;
            Result r;
            r.title = U(aa.name);
            r.link = link("aa", U(aa.name));
            r.score = scoreOf(r.title, q);
            QStringList bits;
            if (!aa.className.empty()) bits << esc(aa.className);
            if (!aa.category.empty()) bits << esc(aa.category);
            if (aa.ranks > 0) bits << tr("%1 ranks").arg(aa.ranks);
            r.html = bits.join(" · ") + (aa.description.empty() ? QString() : "<br>" + clip(U(aa.description), 220).toHtmlEscaped());
            s.results.push_back(std::move(r));
        }
        out.push_back(std::move(s));
    }

    // Best matches first in each, then by name; empty sections go; the best section leads.
    for (auto& s : out)
        std::stable_sort(s.results.begin(), s.results.end(), [](const Result& a, const Result& b) {
            return a.score != b.score ? a.score < b.score : QString::compare(a.title, b.title, Qt::CaseInsensitive) < 0;
        });
    out.erase(std::remove_if(out.begin(), out.end(), [](const Section& s) { return s.results.empty(); }), out.end());
    std::stable_sort(out.begin(), out.end(), [](const Section& a, const Section& b) { return a.best() < b.best(); });
    return out;
}

void SearchPage::render() {
    const QPalette pal = palette();
    const QString dim = pal.color(QPalette::PlaceholderText).name();
    const QString linkColour = pal.color(QPalette::Link).name();
    QString html = QStringLiteral("<style>a{color:%1;text-decoration:none} .t{font-size:large} .s{color:%2;margin-top:2px} "
                                  ".k{color:%2;font-size:small;letter-spacing:1px} h3{margin-top:18px;margin-bottom:4px}</style>")
                       .arg(linkColour, dim);
    if (query_.isEmpty()) {
        html += "<p style='color:" + dim + "'>" +
                tr("Type in the box above, or the one at the right end of the menu bar (Ctrl+Shift+F), and press Enter. "
                   "It looks through items - what you've looted and what the wiki knows - mobs you've killed and named ones, "
                   "zones, quests, exaltations, spells and AAs.") +
                "</p>";
    } else if (sections_.empty()) {
        html += "<p>" + tr("Nothing matches <b>%1</b>.").arg(query_.toHtmlEscaped()) + "</p><p style='color:" + dim + "'>" +
                tr("Try fewer words, or part of a name.") + "</p>";
    } else {
        // A jump list, like a results page's tabs.
        QStringList jumps;
        for (const auto& s : sections_) jumps << QStringLiteral("<a href='#%1'>%2 (%3)</a>").arg(s.key, s.name).arg(s.results.size());
        html += "<p>" + jumps.join(QStringLiteral(" &nbsp;·&nbsp; ")) + "</p>";
        for (const auto& s : sections_) {
            html += QStringLiteral("<a name='%1'></a><h3>%2</h3>").arg(s.key, s.name.toHtmlEscaped());
            const bool all = expanded_.count(s.key) > 0;
            int shown = 0;
            for (const auto& r : s.results) {
                if (!all && shown == kShown) break;
                ++shown;
                html += QStringLiteral("<p style='margin-bottom:10px'><a class='t' href='%1'>%2</a>").arg(r.link.toHtmlEscaped(), r.title.toHtmlEscaped());
                if (!r.hunt.isEmpty()) html += QStringLiteral(" &nbsp;<a href='%1' style='font-size:small'>%2</a>").arg(r.hunt.toHtmlEscaped(), tr("+ Hunt"));
                if (!r.html.isEmpty()) html += "<br><span class='s'>" + r.html + "</span>";
                html += "</p>";
            }
            if (!all && static_cast<int>(s.results.size()) > kShown)
                html += QStringLiteral("<p><a href='%1'>%2</a></p>")
                            .arg(link("more", s.key), tr("Show all %1 %2").arg(s.results.size()).arg(s.name.toLower()));
        }
        html += "<p style='color:" + dim + ";font-size:small'>" +
                tr("Item, mob, zone, quest, spell and AA facts from the EverQuest Legends wiki (CC BY-SA 4.0); the rest from your log.") +
                "</p>";
    }
    const int scroll = view_->verticalScrollBar() ? view_->verticalScrollBar()->value() : 0;
    view_->setHtml(html);
    if (view_->verticalScrollBar()) view_->verticalScrollBar()->setValue(scroll);
}

void SearchPage::clicked(const QUrl& url) {
    if (url.scheme() == "http" || url.scheme() == "https") {
        QDesktopServices::openUrl(url);
        return;
    }
    if (url.scheme().isEmpty() && url.hasFragment()) {  // the jump list
        view_->scrollToAnchor(url.fragment());
        return;
    }
    if (url.scheme() != "cohort") return;
    const QUrlQuery q(url);
    const QString v = QUrl::fromPercentEncoding(q.queryItemValue("v", QUrl::FullyEncoded).toUtf8());
    const QString m = QUrl::fromPercentEncoding(q.queryItemValue("m", QUrl::FullyEncoded).toUtf8());
    const QString kind = url.host();
    if (kind == "item") emit openItem(v);
    else if (kind == "mob") emit openMob(v);
    else if (kind == "map") emit showOnMap(v, m);
    else if (kind == "quest") emit openQuest(v);
    else if (kind == "aa") emit openAA(v);
    else if (kind == "exalt") emit openExalt(v);
    else if (kind == "hunt") gear_.addHunt(S(v), S(tr("(added from search)")));  // reloads: the link goes
    else if (kind == "more") {
        expanded_.insert(v);
        render();
    }
}

}  // namespace eqb::ui
