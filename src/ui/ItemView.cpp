#include "ui/ItemView.h"

#include <QTimer>

#include <cstdio>
#include <cstdlib>

#include <QDate>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QScrollArea>
#include <QTableView>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

#include "core/Knowledge.h"
#include "ui/BarList.h"
#include "ui/Charts.h"
#include "ui/Exalts.h"
#include "ui/Util.h"
#include "core/Tiers.h"

namespace eqb::ui {

namespace {

QString hm(int64_t s) {
    if (s >= 3600) return QString("%1h %2m").arg(s / 3600).arg(s / 60 % 60);
    if (s >= 60) return QString("%1m").arg(s / 60);
    return QString("%1s").arg(std::max<int64_t>(0, s));
}

QTableView* listTable(FnModel* m, QWidget* parent, int stretch, int rows) {
    QTableView* t = makeTable(m, {}, parent);
    t->horizontalHeader()->setStretchLastSection(false);
    for (int c = 0; c < m->columnCount(); ++c)
        t->horizontalHeader()->setSectionResizeMode(c, c == stretch ? QHeaderView::Stretch : QHeaderView::ResizeToContents);
    t->setMinimumHeight(t->verticalHeader()->defaultSectionSize() * rows + t->horizontalHeader()->sizeHint().height() + 4);
    return t;
}

}  // namespace

ItemView::ItemView(Store& db, QWidget* parent) : QWidget(parent), db_(db) {
    auto* content = new QWidget;
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(10, 8, 10, 10);
    v->setSpacing(10);

    // Header: back, icon, name, wiki link.
    back_ = new QToolButton(content);
    back_->setText(tr("← Loot"));
    back_->setAutoRaise(true);
    connect(back_, &QToolButton::clicked, this, [this] {
        if (onBack) onBack();
    });
    icon_ = new QLabel(content);
    icon_->setFixedSize(44, 44);
    icon_->setAlignment(Qt::AlignCenter);
    title_ = new QLabel(content);
    QFont tf = title_->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.4);
    title_->setFont(tf);
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    wikiLink_ = new QLabel(content);
    wikiLink_->setOpenExternalLinks(true);
    auto* head = new QHBoxLayout;
    head->addWidget(back_);
    head->addSpacing(6);
    head->addWidget(icon_);
    head->addWidget(title_);
    head->addStretch(1);
    head->addWidget(wikiLink_);
    v->addLayout(head);

    // Row 1: the item card (wiki) | your numbers and what it's for.
    auto* row1 = new QHBoxLayout;
    row1->setSpacing(10);
    card_ = new Card(tr("Item"), content);
    card_->setNote(tr("from the wiki"));
    facts_ = new QLabel(card_);
    facts_->setTextFormat(Qt::RichText);
    facts_->setWordWrap(true);
    facts_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    facts_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    card_->body()->addWidget(facts_);
    card_->body()->addStretch(1);
    card_->setMinimumWidth(300);
    card_->setMaximumWidth(380);

    auto* rightCol = new QVBoxLayout;
    auto* tiles = new QHBoxLayout;
    tiles->setSpacing(6);
    for (auto*& t : tiles_) {
        t = new StatTile(content);
        tiles->addWidget(t);
    }
    rightCol->addLayout(tiles);
    auto* usesCard = new Card(tr("What it's for"), content);
    usesCard->setNote(tr("from the wiki"));
    uses_ = new QLabel(usesCard);
    uses_->setWordWrap(true);
    uses_->setTextFormat(Qt::RichText);
    uses_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    usesCard->body()->addWidget(uses_);
    usesCard->body()->addStretch(1);
    rightCol->addWidget(usesCard, 1);
    row1->addWidget(card_);
    row1->addLayout(rightCol, 1);
    v->addLayout(row1);

    // Row 2: looted from (you) | where it drops (you).
    auto* row2 = new QHBoxLayout;
    row2->setSpacing(10);
    auto* fromCard = new Card(tr("Looted from"), content);
    fromCard->setNote(tr("your loot"));
    fromMobs_ = new BarList(fromCard);
    fromMobs_->setBackground(colours::surface());
    fromMobs_->setMinimumHeight(220);
    fromCard->body()->addWidget(fromMobs_, 1);
    auto* zoneCard = new Card(tr("Where it drops"), content);
    zoneCard->setNote(tr("your loot, per hour of fighting there"));
    zonesModel_ = new FnModel({{tr("Zone")}, {tr("Drops"), true}, {tr("Fighting"), true}, {tr("Per hour"), true}}, this);
    zonesModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(zones_.size())) return {};
        const auto& z = zones_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return z.zone.empty() ? tr("(unknown zone)") : U(z.zone);
            case 1: return QString::number(z.drops);
            case 2: return z.fightSeconds ? hm(z.fightSeconds) : QString("-");
            case 3:
                return z.fightSeconds > 0 ? QString::number(static_cast<double>(z.drops) * 3600.0 / static_cast<double>(z.fightSeconds), 'f', 1)
                                          : QString("-");
        }
        return {};
    };
    zoneCard->body()->addWidget(listTable(zonesModel_, zoneCard, 0, 6), 1);
    row2->addWidget(fromCard, 1);
    row2->addWidget(zoneCard, 1);
    v->addLayout(row2);

    // Row 3: drops from (wiki) | looted over time (you).
    auto* row3 = new QHBoxLayout;
    row3->setSpacing(10);
    wikiDropsCard_ = new Card(tr("Drops from"), content);
    wikiDropsCard_->setNote(tr("from the wiki"));
    wikiDropsModel_ = new FnModel({{tr("Mob")}, {tr("Zone")}}, this);
    wikiDropsModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(wikiDrops_.size())) return {};
        const auto& d = wikiDrops_[static_cast<size_t>(row)];
        return col == 0 ? U(d.second) : U(d.first);
    };
    wikiDropsCard_->body()->addWidget(listTable(wikiDropsModel_, wikiDropsCard_, 0, 8), 1);
    auto* timeCard = new Card(tr("Looted over time"), content);
    timeCard->setNote(tr("your loot, per day"));
    overTime_ = new MiniBars(timeCard);
    overTime_->setMinimumHeight(140);
    overTimeRange_ = new QLabel(timeCard);
    overTimeRange_->setEnabled(false);
    timeCard->body()->addWidget(overTime_, 1);
    timeCard->body()->addWidget(overTimeRange_);
    row3->addWidget(wikiDropsCard_, 1);
    row3->addWidget(timeCard, 1);
    v->addLayout(row3);
    v->addStretch(1);

    auto* scroll = new QScrollArea(this);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);
}

void ItemView::setBackText(const QString& where) { back_->setText(tr("← %1").arg(where)); }

QString itemCardHtml(const Knowledge::Item& info, bool full, const Gear* gear) {
    QString html = "<div style='line-height:135%'>";
    if (!info.flags.empty()) html += "<b>" + U(info.flags).toHtmlEscaped().replace("\n", " &middot; ") + "</b><br>";
    QStringList lines = U(info.statsText).split('\n', Qt::SkipEmptyParts);
    // The flags line(s) already lead the card.
    lines.erase(std::remove_if(lines.begin(), lines.end(),
                               [&](const QString& l) { return U(info.flags).split('\n').contains(l.trimmed()); }),
                lines.end());
    // At the item's upgrade tier: the numbers the rules give, the wiki's base in brackets.
    const QString card = info.tier > 0 ? U(tiers::scaledText(S(lines.join("\n")), info.tier)) : lines.join("\n");
    html += "<span style='font-family:monospace'>" + card.toHtmlEscaped().replace("\n", "<br>") + "</span>";
    QStringList extra;
    if (info.tier > 0)
        extra << (full ? QObject::tr("At +%1 by TrioForge's measured tier rules (the wiki's base values in brackets); sockets open: %2")
                             .arg(info.tier)
                             .arg(U(tiers::socketsOpen(info.tier)))
                       : QObject::tr("At +%1 (the wiki's base values in brackets)").arg(info.tier));
    // What it can give up as an exaltation (its focus among them), else the wiki's focus line.
    if (const QString ex = exaltHtml(info.name, gear, full); !ex.isEmpty()) extra << ex;
    else if (!info.focus.empty()) extra << QObject::tr("Focus: %1").arg(U(info.focus).toHtmlEscaped());
    if (full && info.merchantCopper > 0) extra << QObject::tr("Merchant value: %1").arg(coin(info.merchantCopper));
    if (full && !info.era.empty()) extra << QObject::tr("Era: %1").arg(U(info.era).toHtmlEscaped());
    if (full && !info.notes.empty()) extra << "<i>" + U(info.notes).toHtmlEscaped().replace("\n", "<br>") + "</i>";
    if (!extra.isEmpty()) html += "<br><br>" + extra.join("<br>");
    return html + "</div>";
}

void ItemView::showItem(int64_t logId, const std::string& lootedName) {
    item_ = lootedName;
    const auto info = knowledge().item(lootedName);
    const Store::ItemHistory h = logId ? db_.itemHistory(logId, lootedName) : Store::ItemHistory{};

    title_->setText(U(lootedName));
    const QPixmap px = info ? iconPixmap(info->iconId) : QPixmap();
    icon_->setPixmap(px);
    icon_->setVisible(!px.isNull());

    // --- the item card ---
    if (info) {
        const QString page = U(info->page.empty() ? info->name : info->page);
        wikiLink_->setText(QString("<a href=\"https://eqlwiki.com/%1\">%2</a>")
                               .arg(QString(QUrl::toPercentEncoding(QString(page).replace(' ', '_'), "/:")), tr("Wiki page")));
        facts_->setText(itemCardHtml(*info, true, gear_));
        // A wrapped label doesn't pass its height up through the card: reserve it (at the card's
        // narrowest), or the lines after the stats get cut off.
        facts_->setMinimumHeight(facts_->heightForWidth(card_->minimumWidth() - 30));
        // ...and the row's height-for-width pass doesn't ask the card either: pin the card to the
        // label plus its own title and margins.
        const QMargins m = card_->layout()->contentsMargins();
        card_->setMinimumHeight(facts_->minimumHeight() + m.top() + m.bottom() + card_->layout()->spacing() +
                                fontMetrics().height() + 4);

        QStringList uses;
        for (const auto& q : info->quests) uses << tr("Quest: %1").arg(U(q).toHtmlEscaped());
        for (const auto& c : info->crafts)
            uses << (c.trivial > 0 ? tr("Crafted with %1 (trivial %2)").arg(U(c.tradeskill).toHtmlEscaped()).arg(c.trivial)
                                   : tr("Crafted with %1").arg(U(c.tradeskill).toHtmlEscaped()));
        uses_->setText(uses.isEmpty() ? tr("No quest or crafting use listed.") : uses.join("<br>"));

        wikiDrops_.clear();
        for (const auto& d : info->drops) wikiDrops_.emplace_back(d.zone, d.mob);
        wikiDropsCard_->setNote(tr("from the wiki  ·  %1").arg(wikiDrops_.size()));
    } else {
        wikiLink_->clear();
        facts_->setText(knowledge().isOpen() ? tr("The wiki has no page for this item.")
                                             : tr("Item knowledge isn't installed (knowledge.sqlite was not found)."));
        uses_->setText(QString("-"));
        wikiDrops_.clear();
        wikiDropsCard_->setNote(tr("from the wiki"));
    }
    wikiDropsModel_->setRows(static_cast<int>(wikiDrops_.size()));

    // --- your history ---
    // Items vs drops: one loot line can carry several ("You looted 2 Phosphorous Powder").
    QStringList soldNotes;
    if (h.sold) soldNotes << tr("%1 sold straight from the corpse").arg(grouped(h.sold));
    if (h.auctioned) soldNotes << tr("%1 sold on the Auction House for %2").arg(grouped(h.auctioned), coin(h.auctionCopper));
    tiles_[0]->set(grouped(h.looted), h.lines != h.looted ? tr("looted, in %1 drops").arg(grouped(h.lines)) : tr("times looted"),
                   soldNotes.join(QStringLiteral("; ")));
    tiles_[1]->set(QString::number(h.byMob.size()), tr("mobs"));
    tiles_[2]->set(QString::number(h.byZone.size()), tr("zones"));
    tiles_[3]->set(h.last ? dateTime(h.last) : QString("-"), tr("last looted"));

    std::vector<BarList::Row> rows;
    int rank = 0;
    for (const auto& [mob, n] : h.byMob) {
        BarList::Row r;
        r.key = U(mob);
        r.value = static_cast<double>(n);
        r.left = QString("%1. %2").arg(++rank).arg(U(mob));
        r.right = QString("%1×").arg(n);
        r.colour = colours::textDim();  // one series: the names carry identity
        rows.push_back(std::move(r));
    }
    fromMobs_->setRows(std::move(rows));
    zones_ = h.byZone;
    zonesModel_->setRows(static_cast<int>(zones_.size()));

    // Per day from first to last loot; past ~4 months, per week so the bars stay readable.
    std::vector<MiniBars::Bar> bars;
    if (!h.byDay.empty()) {
        std::map<QDate, int64_t> perDay;
        for (const auto& [d, n] : h.byDay) perDay[QDate::fromString(U(d), Qt::ISODate)] = n;
        const QDate first = perDay.begin()->first, last = perDay.rbegin()->first;
        const int step = first.daysTo(last) > 120 ? 7 : 1;
        for (QDate d = first; d <= last; d = d.addDays(step)) {
            int64_t n = 0;
            for (int k = 0; k < step; ++k)
                if (auto it = perDay.find(d.addDays(k)); it != perDay.end()) n += it->second;
            bars.push_back({static_cast<double>(n), (step == 1 ? d.toString("ddd MMM d") : tr("Week of %1").arg(d.toString("MMM d"))) +
                                                        "\n" + tr("%1 looted").arg(n)});
        }
        overTimeRange_->setText(tr("%1 to %2%3").arg(first.toString("MMM d"), last.toString("MMM d yyyy"),
                                                     step == 7 ? tr("  (per week)") : QString()));
    } else {
        overTimeRange_->setText(tr("You haven't looted this yet."));
    }
    overTime_->setBars(std::move(bars), colours::textDim());
}

}  // namespace eqb::ui
