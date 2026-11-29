#pragma once
#include <QFrame>

#include "core/Tracker.h"

class QLabel;

namespace eqb::ui {

// A popup about one ability: what the wiki knows about the spell, and how it did in this fight.
// Melee skills and procs without a wiki page get the fight numbers and a plain note.
class AbilityCard : public QFrame {
public:
    explicit AbilityCard(QWidget* parent);
    void showFor(const QPoint& globalPos, const QString& ability, const SkillStat& s, int64_t actorTotal, int64_t seconds,
                 bool incoming);

protected:
    void keyPressEvent(QKeyEvent* e) override;

private:
    void fitToContent();

private:
    QLabel *icon_, *title_, *subtitle_, *fight_, *body_;
};

}  // namespace eqb::ui
