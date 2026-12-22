#pragma once
#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <utility>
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
    // Bytes sent to and received from phones and tablets so far; nullopt while sharing is off.
    std::function<std::optional<std::pair<qint64, qint64>>()> traffic;

private:
    struct Stat {
        const char* key;  // settings key, under StatusBar/
        QString name;     // menu text
        QString tip;
        bool byDefault;
        QLabel* label = nullptr;
    };
    enum Id { Net, LogSize, LogRate, LastLine, Parsed, DbSize, Cpu, Mem, Uptime, Count };

    void refresh();
    void setShown(int id, bool on);

    Engine& engine_;
    std::string dbPath_;
    std::vector<Stat> stats_;
    QTimer timer_;
    QElapsedTimer up_;
    std::optional<std::pair<qint64, qint64>> lastNet_;  // the traffic at the last refresh
    qint64 lastNetAt_ = 0;
    // CPU: process time at the last refresh.
    double lastCpu_ = -1;
    qint64 lastCpuAt_ = 0;
    // Lines a minute: (ms, lines seen) over the last minute.
    std::deque<std::pair<qint64, uint64_t>> lineHistory_;
    std::string lineLog_;  // the log those counts belong to
};

}  // namespace eqb::ui
