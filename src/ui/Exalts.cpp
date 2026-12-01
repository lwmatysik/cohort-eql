#include "ui/Exalts.h"

#include <QObject>

#include "core/Exalt.h"
#include "core/Knowledge.h"
#include "ui/Gear.h"
#include "ui/Util.h"

namespace eqb::ui {

QColor exaltColour() { return QColor(110, 200, 120); }

QString exaltShort(std::string_view item, const Gear* gear) {
    QStringList out;
    for (const auto& e : knowledge().effectsOf(item)) {
        QString s = QStringLiteral("%1: %2").arg(QString::fromLatin1(exalt::kindName(e.kind)), U(e.name));
        if (gear) {
            const Gear::Have h = gear->exaltHave(e);
            if (h == Gear::Have::New) s += QString::fromUtf8(" ★");
            else if (h == Gear::Have::Better) s += QString::fromUtf8(" ▲");
        }
        out << s;
    }
    return out.join(QStringLiteral("; "));
}

bool exaltWanted(std::string_view item, const Gear* gear) {
    if (!gear) return false;
    for (const auto& e : knowledge().effectsOf(item))
        if (const Gear::Have h = gear->exaltHave(e); h == Gear::Have::New || h == Gear::Have::Better) return true;
    return false;
}

QString exaltHtml(std::string_view item, const Gear* gear, bool full) {
    const auto effects = knowledge().effectsOf(item);
    if (effects.empty()) return {};
    QStringList lines;
    for (const auto& e : effects) {
        QString line = QObject::tr("%1 exaltation: <b>%2</b>").arg(QString::fromLatin1(exalt::kindName(e.kind)), U(e.name).toHtmlEscaped());
        if (full) line += QStringLiteral(" <small>") + QObject::tr("(goes in a +%1 item or better)").arg(exalt::slotLevel(e.kind)) + "</small>";
        if (gear) {
            const Gear::HaveEffect* mine = nullptr;
            switch (gear->exaltHave(e, &mine)) {
                case Gear::Have::New:
                    line += QStringLiteral(" · <span style='color:%1'>%2</span>").arg(exaltColour().name(), QObject::tr("new to you"));
                    break;
                case Gear::Have::Better:
                    line += QStringLiteral(" · <span style='color:%1'>%2</span>")
                                .arg(exaltColour().name(), QObject::tr("better than your %1").arg(U(mine->effect).toHtmlEscaped()));
                    break;
                case Gear::Have::Owned:
                    line += " · " + (mine->effect == e.name ? QObject::tr("you have it (%1)").arg(U(mine->item).toHtmlEscaped())
                                                            : QObject::tr("you have %1 (%2)").arg(U(mine->effect).toHtmlEscaped(),
                                                                                                  U(mine->item).toHtmlEscaped()));
                    break;
                case Gear::Have::Unknown: break;
            }
        }
        lines << line;
    }
    return lines.join("<br>");
}

}  // namespace eqb::ui
