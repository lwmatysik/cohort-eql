#pragma once
#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

#include <deque>
#include <string>
#include <vector>

#include "core/Engine.h"

class QLabel;
class QMenu;

namespace eqb::ui {

// Little live readouts for the status bar - the log, the parser, the database and the app
// itself - each one switched on or off from Settings > Status Bar.
class StatusStats : public QWidget {
    Q_OBJECT
public:
    StatusStats(Engine& engine, std::string dbPath, QWidget* parent = nullptr);
    // Add a checkable entry per readout to `menu`.
    void addToMenu(QMenu* menu);

private:
    struct Stat {
        const char* key;  // settings key, under StatusBar/
        QString name;     // menu text
        QString tip;
        bool byDefault;
        QLabel* label = nullptr;
    };
    enum Id { LogSize, LogRate, LastLine, Parsed, DbSize, Cpu, Mem, Uptime, Count };

    void refresh();
    void setShown(int id, bool on);

    Engine& engine_;
    std::string dbPath_;
    std::vector<Stat> stats_;
    QTimer timer_;
    QElapsedTimer up_;
    // CPU: process time at the last refresh.
    double lastCpu_ = -1;
    qint64 lastCpuAt_ = 0;
    // Lines a minute: (ms, lines seen) over the last minute.
    std::deque<std::pair<qint64, uint64_t>> lineHistory_;
    std::string lineLog_;  // the log those counts belong to
};

}  // namespace eqb::ui
