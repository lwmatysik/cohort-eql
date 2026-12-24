#include "ui/StatusStats.h"

#include <QAction>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>

#include <filesystem>
#include <fstream>

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <sys/resource.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

#include "core/Paths.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {

// CPU time this process has used so far (every thread, user + kernel), in seconds.
double processCpuSeconds() {
#if defined(_WIN32)
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return -1;
    auto secs = [](const FILETIME& f) {
        return static_cast<double>((static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 1e7;
    };
    return secs(kernel) + secs(user);
#else
    rusage u{};
    if (getrusage(RUSAGE_SELF, &u) != 0) return -1;
    auto secs = [](const timeval& t) { return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_usec) / 1e6; };
    return secs(u.ru_utime) + secs(u.ru_stime);
#endif
}

// Memory the process has in RAM right now (resident set / working set), in bytes; 0 if unknown.
uint64_t processResidentBytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS pmc{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) return pmc.WorkingSetSize;
    return 0;
#elif defined(__APPLE__)
    mach_task_basic_info info{};
    mach_msg_type_number_t n = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &n) == KERN_SUCCESS)
        return info.resident_size;
    return 0;
#else
    std::ifstream f("/proc/self/statm");  // size resident shared ... (in pages)
    uint64_t size = 0, resident = 0;
    if (f >> size >> resident) return resident * static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
    return 0;
#endif
}

uint64_t fileSize(const std::string& path) {
    std::error_code ec;
    const auto n = std::filesystem::file_size(toPath(path), ec);
    return ec ? 0 : static_cast<uint64_t>(n);
}

QString bytes(uint64_t b) {
    const double mb = static_cast<double>(b) / (1024.0 * 1024.0);
    if (mb >= 1024) return QStringLiteral("%1 GB").arg(mb / 1024, 0, 'f', 2);
    return QStringLiteral("%1 MB").arg(mb, 0, 'f', mb < 100 ? 1 : 0);
}

QString ago(qint64 secs) {
    if (secs < 60) return QStringLiteral("%1s").arg(std::max<qint64>(0, secs));
    if (secs < 3600) return QStringLiteral("%1m").arg(secs / 60);
    if (secs < 86400) return QStringLiteral("%1h %2m").arg(secs / 3600).arg(secs % 3600 / 60);
    return QStringLiteral("%1d").arg(secs / 86400);
}

}  // namespace

StatusStats::StatusStats(Engine& engine, std::string dbPath, QWidget* parent)
    : QWidget(parent), engine_(engine), dbPath_(std::move(dbPath)) {
    stats_ = {
        {"Net", tr("Network use (phone sharing)"),
         tr("Data going to and coming from phones and tablets, a second. \"Net off\": sharing is off, and no port is open. "
            "(The update check and the assistant aren't counted.)"),
         true},
        {"LogSize", tr("Log file size"), tr("Size of the EverQuest log file being read"), true},
        {"LogRate", tr("Log lines per minute"), tr("How fast the game is writing to the log, over the last minute"), true},
        {"LastLine", tr("Time since the last log line"),
         tr("How long ago the game last wrote to the log. If this keeps climbing while you play, logging is off: "
            "type /log in game."),
         true},
        {"Parsed", tr("Lines understood"),
         tr("Share of the log lines read this run that the parser recognised (the rest are on the Unparsed tab)"), true},
        {"DbSize", tr("Database size"), tr("Size of this app's own database (everything parsed from your logs)"), true},
        {"Cpu", tr("App CPU usage"), tr("CPU this app is using, as a share of one core (all its threads)"), true},
        {"Mem", tr("App memory usage"), tr("Memory this app has in RAM (resident set)"), true},
        {"Uptime", tr("App uptime"), tr("How long the app has been running"), false},
    };
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 12, 0);
    row->setSpacing(18);
    const QFontMetrics fm(font());
    // Widths for the widest each will get, so the bar doesn't jiggle as numbers change.
    const char* widest[Count] = {"Net ^ 999.9 v 99.9 KB/s", "Log 999.9 MB", "9999 lines/min", "Last line 23h 59m ago", "Parsed 100.0%",
                                 "DB 999.9 MB", "CPU 100.0%", "RAM 999.9 MB", "Up 23h 59m"};
    for (int i = 0; i < Count; ++i) {
        Stat& s = stats_[static_cast<size_t>(i)];
        s.label = new QLabel(this);
        s.label->setToolTip(s.tip);
        s.label->setMinimumWidth(fm.horizontalAdvance(QString::fromLatin1(widest[i])));
        s.label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        row->addWidget(s.label);
        s.label->setVisible(settings().value(QStringLiteral("StatusBar/%1").arg(QLatin1String(s.key)), s.byDefault).toBool());
    }
    up_.start();
    connect(&timer_, &QTimer::timeout, this, &StatusStats::refresh);
    timer_.start(2000);
    refresh();
}

void StatusStats::addToMenu(QMenu* menu) {
    for (int i = 0; i < Count; ++i) {
        Stat& s = stats_[static_cast<size_t>(i)];
        QAction* a = menu->addAction(s.name, this, [this, i](bool on) { setShown(i, on); });
        a->setCheckable(true);
        a->setChecked(s.label->isVisibleTo(this));
        a->setToolTip(s.tip);
    }
    menu->setToolTipsVisible(true);
}

void StatusStats::setShown(int id, bool on) {
    Stat& s = stats_[static_cast<size_t>(id)];
    s.label->setVisible(on);
    settings().setValue(QStringLiteral("StatusBar/%1").arg(QLatin1String(s.key)), on);
    if (on) refresh();
}

void StatusStats::refresh() {
    auto shown = [&](Id id) { return stats_[id].label->isVisibleTo(this); };
    auto set = [&](Id id, const QString& text) { stats_[id].label->setText(text); };
    const qint64 nowMs = up_.elapsed();

    // CPU is a rate, so sample it every time even while hidden: turning it on shows a real figure.
    const double cpu = processCpuSeconds();
    if (shown(Cpu)) {
        if (lastCpu_ >= 0 && cpu >= 0 && nowMs > lastCpuAt_)
            set(Cpu, tr("CPU %1%").arg(100.0 * (cpu - lastCpu_) / (static_cast<double>(nowMs - lastCpuAt_) / 1000.0), 0, 'f', 1));
        else
            set(Cpu, tr("CPU -"));
    }
    lastCpu_ = cpu, lastCpuAt_ = nowMs;
    const auto net = traffic ? traffic() : std::nullopt;
    if (shown(Net)) {
        const double secs = static_cast<double>(nowMs - lastNetAt_) / 1000.0;
        if (!net) set(Net, tr("Net off"));
        else if (!lastNet_ || secs <= 0 || net->first < lastNet_->first) set(Net, tr("Net -"));  // (just turned on)
        else
            set(Net, tr("Net ↑ %1 ↓ %2 KB/s")
                         .arg(static_cast<double>(net->first - lastNet_->first) / 1000.0 / secs, 0, 'f', 1)
                         .arg(static_cast<double>(net->second - lastNet_->second) / 1000.0 / secs, 0, 'f', 1));
    }
    lastNet_ = net, lastNetAt_ = nowMs;
    if (shown(Mem)) {
        const uint64_t rss = processResidentBytes();
        set(Mem, rss ? tr("RAM %1").arg(bytes(rss)) : tr("RAM -"));
    }
    if (shown(Uptime)) set(Uptime, tr("Up %1").arg(ago(nowMs / 1000)));
    if (shown(DbSize)) set(DbSize, tr("DB %1").arg(bytes(fileSize(dbPath_) + fileSize(dbPath_ + "-wal"))));

    const Snapshot snap = engine_.snapshot();
    const EngineStatus& st = snap.status;
    const bool haveLog = !st.path.empty() && !st.missing;
    if (shown(LogSize)) set(LogSize, haveLog ? tr("Log %1").arg(bytes(st.size - (st.archives ? st.archives->base() : 0))) : tr("Log -"));

    // Lines a minute, from the engine's running count (reset when it opens another log).
    if (st.path != lineLog_) lineHistory_.clear(), lineLog_ = st.path;
    lineHistory_.emplace_back(nowMs, st.lines);
    while (lineHistory_.size() > 2 && nowMs - lineHistory_[1].first >= 60000) lineHistory_.pop_front();
    if (shown(LogRate)) {
        const auto& [t0, n0] = lineHistory_.front();
        if (st.catchingUp) set(LogRate, tr("importing"));
        else if (nowMs - t0 < 4000) set(LogRate, tr("- lines/min"));
        else set(LogRate, tr("%1 lines/min").arg(static_cast<double>(st.lines - n0) * 60000.0 / static_cast<double>(nowMs - t0), 0, 'f', 0));
    }
    if (shown(LastLine)) {
        const int64_t last = snap.session.lastTs;
        if (!haveLog || last <= 0) set(LastLine, tr("Last line -"));
        else if (st.catchingUp) set(LastLine, tr("Last line (importing)"));
        else set(LastLine, tr("Last line %1 ago").arg(ago(QDateTime::currentSecsSinceEpoch() - last)));
    }
    if (shown(Parsed)) {
        if (st.lines == 0) set(Parsed, tr("Parsed -"));
        else
            set(Parsed, tr("Parsed %1%").arg(100.0 * static_cast<double>(st.lines - st.unknown) / static_cast<double>(st.lines), 0, 'f', 1));
    }
}

}  // namespace eqb::ui
