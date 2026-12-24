#pragma once
// File > Archive Old Log Lines: the log's older part moved into zips in Cohort's data folder.

class QWidget;

namespace eqb {
class Engine;
}

namespace eqb::ui {
void archiveOldLines(QWidget* parent, Engine& engine);
}
