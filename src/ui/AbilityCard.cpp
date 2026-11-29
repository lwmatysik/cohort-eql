#include "ui/AbilityCard.h"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QScreen>
#include <QTextDocument>

#include <cmath>
#include <QVBoxLayout>

#include "core/Knowledge.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {

const QStringList kMelee = {"Melee", "Bash", "Kick", "Backstab", "Strike", "Smite", "Cleave", "Frenzy", "Flurry", "Ranged"};

QString secs(double s) {
    if (s <= 0) return QObject::tr("instant");
    return QString::number(s, 'f', s < 10 ? 1 : 0) + " s";
}

QString row(const QString& k, const QString& v) {
    return QString("<tr><td style='padding-right:14px; color:palette(placeholder-text)'>%1</td><td>%2</td></tr>")
        .arg(k.toHtmlEscaped(), v.toHtmlEscaped());
}

}  // namespace

AbilityCard::AbilityCard(QWidget* parent) : QFrame(parent, Qt::Popup) {
    setFrameShape(QFrame::StyledPanel);
    setFixedWidth(420);
    icon_ = new QLabel(this);
    icon_->setFixedSize(44, 44);
    icon_->setAlignment(Qt::AlignCenter);
    title_ = new QLabel(this);
    QFont tf = title_->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.25);
    title_->setFont(tf);
    subtitle_ = new QLabel(this);
    subtitle_->setEnabled(false);
    subtitle_->setWordWrap(true);  // "Detrimental · Lifetap · Alteration · wiki page: …" can be long
    auto* names = new QVBoxLayout;
    names->setSpacing(0);
    names->addWidget(title_);
    names->addWidget(subtitle_);
    auto* head = new QHBoxLayout;
    head->addWidget(icon_);
    head->addLayout(names, 1);

    fight_ = new QLabel(this);
    fight_->setWordWrap(true);
    fight_->setTextFormat(Qt::RichText);
    body_ = new QLabel(this);
    body_->setWordWrap(true);
    body_->setTextFormat(Qt::RichText);
    body_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(12, 10, 12, 12);
    v->setSpacing(8);
    v->addLayout(head);
    v->addWidget(fight_);
    v->addWidget(body_);
}

void AbilityCard::showFor(const QPoint& globalPos, const QString& ability, const SkillStat& s, int64_t actorTotal,
                          int64_t seconds, bool incoming) {
    const QString base = abilityBase(ability);
    icon_->setPixmap(abilityIcon(ability).scaled(40, 40, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    title_->setText(ability);

    // This fight.
    const double share = actorTotal > 0 ? 100.0 * static_cast<double>(s.total) / static_cast<double>(actorTotal) : 0;
    QStringList parts;
    parts << tr("<b>%1</b> %2 (%3%)").arg(grouped(s.total), incoming ? tr("taken") : tr("total")).arg(share, 0, 'f', 0);
    parts << tr("%1 dps").arg(compact(static_cast<double>(s.total) / static_cast<double>(std::max<int64_t>(1, seconds))));
    parts << tr("%1 hits").arg(s.hits);
    if (s.hits) parts << tr("avg %1").arg(grouped(s.total / s.hits));
    parts << tr("max %1").arg(grouped(s.max));
    if (s.hits) parts << tr("%1% crit").arg(100.0 * s.crits / s.hits, 0, 'f', 0);
    fight_->setText(tr("This fight:  ") + parts.join("  ·  "));

    // What the wiki knows.
    const auto sp = incoming ? std::nullopt : knowledge().spell(S(base));
    if (sp) {
        QStringList sub;
        if (!sp->spellType.empty()) sub << U(sp->spellType);
        if (!sp->targetType.empty()) sub << U(sp->targetType);
        if (!sp->skill.empty()) sub << U(sp->skill);
        subtitle_->setText(sub.join("  ·  ") + (U(sp->name) != base ? tr("  ·  wiki page: %1").arg(U(sp->name)) : QString()));
        QString html;
        if (!sp->description.empty()) html += "<p>" + U(sp->description).toHtmlEscaped() + "</p>";
        html += "<table cellspacing='0' cellpadding='1'>";
        if (sp->mana > 0) html += row(tr("Mana"), QString::number(sp->mana, 'f', 0));
        html += row(tr("Cast"), secs(sp->castTime));
        if (sp->recastTime > 0) html += row(tr("Recast"), secs(sp->recastTime));
        if (!sp->duration.empty()) html += row(tr("Duration"), U(sp->duration));
        if (sp->range > 0) html += row(tr("Range"), QString::number(sp->range, 'f', 0));
        if (!sp->resist.empty()) html += row(tr("Resist"), U(sp->resist));
        if (!sp->classes.empty()) html += row(tr("Classes"), U(sp->classes).replace("; ", ", "));
        html += "</table>";
        if (!sp->effects.empty())
            html += "<p style='margin-top:6px'><b>" + tr("Effects") + "</b><br><span style='font-family:monospace'>" +
                    U(sp->effects).toHtmlEscaped().replace("\n", "<br>") + "</span></p>";
        QStringList msgs;
        if (!sp->msgYou.empty()) msgs << tr("On you: %1").arg(U(sp->msgYou).toHtmlEscaped());
        if (!sp->msgOther.empty()) msgs << tr("On others: %1").arg(U(sp->msgOther).toHtmlEscaped());
        if (!sp->msgFades.empty()) msgs << tr("Wears off: %1").arg(U(sp->msgFades).toHtmlEscaped());
        if (!msgs.isEmpty()) html += "<p style='color:palette(placeholder-text)'>" + msgs.join("<br>") + "</p>";
        html += "<p style='color:palette(placeholder-text)'><small>" + tr("From the EverQuest Legends Wiki") + "</small></p>";
        body_->setText(html);
    } else if (incoming) {
        subtitle_->setText(tr("Damage source"));
        body_->setText(QString());
    } else if (kMelee.contains(base)) {
        subtitle_->setText(tr("Melee skill"));
        body_->setText(QString());
    } else if (base == "Damage Shield") {
        subtitle_->setText(tr("Damage shield"));
        body_->setText(tr("Damage your shields returned to attackers that hit you."));
    } else {
        subtitle_->setText(tr("Spell or effect"));
        body_->setText(knowledge().isOpen()
                           ? tr("The wiki has no spell page for this. It's likely a weapon proc, an item effect or an AA.")
                           : tr("Item and spell knowledge isn't installed."));
    }

    fitToContent();
    // Keep it on screen: open below-right of the click, flip if it would run off the edge.
    QPoint at = globalPos + QPoint(8, 8);
    if (const QScreen* sc = QGuiApplication::screenAt(globalPos)) {
        const QRect g = sc->availableGeometry();
        if (at.x() + width() > g.right()) at.setX(globalPos.x() - width() - 8);
        if (at.y() + height() > g.bottom()) at.setY(std::max(g.top(), g.bottom() - height()));
    }
    move(at);
    show();
}

// QLabel's height estimate for rich text (a table, several paragraphs) at a fixed width is
// unreliable, so the card used to cut its last lines off. Lay each label's text out at the width it
// will really have, pin that height, then size the card from its layout.
void AbilityCard::fitToContent() {
    const QMargins m = layout()->contentsMargins();
    const int inner = width() - m.left() - m.right();
    for (QLabel* l : {fight_, body_}) {
        if (l->text().isEmpty()) {
            l->setMinimumHeight(0);
            continue;
        }
        QTextDocument doc;
        doc.setDefaultFont(l->font());
        doc.setDocumentMargin(0);
        if (l->textFormat() == Qt::RichText) doc.setHtml(l->text());
        else doc.setPlainText(l->text());
        doc.setTextWidth(inner);
        l->setMinimumHeight(static_cast<int>(std::ceil(doc.size().height())) + 2);
    }
    subtitle_->setMinimumHeight(subtitle_->heightForWidth(inner - icon_->width() - layout()->spacing()));
    layout()->activate();
    int h = layout()->totalHeightForWidth(width());
    if (h <= 0) h = layout()->totalMinimumSize().height();
    // Never taller than the screen it opens on.
    if (const QScreen* sc = screen()) h = std::min(h, sc->availableGeometry().height() - 20);
    setFixedHeight(std::max(h, layout()->totalMinimumSize().height()));
}

void AbilityCard::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) {
        close();
        return;
    }
    QFrame::keyPressEvent(e);
}

}  // namespace eqb::ui
