#include "ui/DesktopEntry.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCoreApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include <cstdlib>

#include "ui/UpdateWire.h"
#include "ui/Util.h"

namespace eqb::ui::desktop {

namespace {
constexpr const char* kMark = "X-Cohort-AppImage=true";  // ours: never touch an entry a package installed

QString dataHome() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation); }
QString entryPath() { return dataHome() + "/applications/cohort-eql.desktop"; }
QString iconPath() { return dataHome() + "/icons/hicolor/256x256/apps/cohort-eql.png"; }

// A path a desktop entry can hold plainly, quoted in Exec and bare in TryExec: none of the
// characters its quoting and escaping rules treat specially.
bool plainPath(const QString& p) {
    for (const QChar c : p)
        if (c == '"' || c == '`' || c == '$' || c == '\\' || c == '%' || c == '\n' || c == '\r' || c.category() == QChar::Other_Control)
            return false;
    return true;
}

QString entryText(const QString& appImagePath) {
    return QStringLiteral(
               "[Desktop Entry]\n"
               "Type=Application\n"
               "Name=Cohort\n"
               "GenericName=EverQuest Legends companion\n"
               "Comment=Meters, checklists, alerts and answers from your EverQuest Legends log\n"
               "Exec=%1\n"
               "TryExec=%2\n"
               "Icon=cohort-eql\n"
               "Terminal=false\n"
               "Categories=Game;Utility;\n"
               "Keywords=EverQuest;Legends;EQ;EQL;log;parser;DPS;meter;overlay;leveling;\n"
               "StartupWMClass=cohort-eql\n"
               "X-Cohort-Version=%4\n"
               "%3\n")
        .arg('"' + appImagePath + '"', appImagePath, QString::fromLatin1(kMark), QCoreApplication::applicationVersion());
}

// What our entry says now: the AppImage it runs (TryExec) and that AppImage's version.
struct Current {
    QString app;
    std::optional<update::Version> version;
};
Current current() {
    Current c;
    QFile f(entryPath());
    if (!f.open(QIODevice::ReadOnly)) return c;
    for (const QString& line : QString::fromUtf8(f.readAll()).split('\n')) {
        if (line.startsWith("TryExec=")) c.app = line.mid(8).trimmed();
        else if (line.startsWith("X-Cohort-Version=")) c.version = update::parseVersion(line.mid(17).trimmed());
    }
    return c;
}

std::optional<update::Version> running() { return update::parseVersion(QCoreApplication::applicationVersion()); }

// A Cohort AppImage's version from its download name ("Cohort-0.3.0-x86_64.AppImage").
std::optional<update::Version> versionInName(const QString& fileName) {
    static const QRegularExpression re(R"(^Cohort-(\d+\.\d+\.\d+)-[^/]*\.AppImage$)", QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(fileName);
    return m.hasMatch() ? update::parseVersion(m.captured(1)) : std::nullopt;
}

bool ours() {
    QFile f(entryPath());
    return f.open(QIODevice::ReadOnly) && f.readAll().contains(kMark);
}

// KDE keeps a cache of the desktop entries (ksycoca) and finds a window's icon through it: brought
// up to date now, a window shown next has its icon at once. Elsewhere there's nothing to do.
void tellDesktop() {
    const QString tool = QStandardPaths::findExecutable("kbuildsycoca6");
    if (tool.isEmpty()) return;
    QProcess p;
    p.setProgram(tool);
    p.setStandardOutputFile(QProcess::nullDevice());
    p.setStandardErrorFile(QProcess::nullDevice());
    p.start();
    if (!p.waitForFinished(8000)) p.kill();
}

bool write(const QString& path, const QByteArray& bytes, QString* err) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit()) {
        if (err) *err = f.errorString();
        return false;
    }
    return true;
}
}  // namespace

QString appImage() {
#ifdef Q_OS_LINUX
    const QString p = qEnvironmentVariable("APPIMAGE");
    const QFileInfo fi(p);
    if (!p.isEmpty() && fi.isAbsolute() && fi.isFile()) return fi.absoluteFilePath();
#endif
    return {};
}

bool installed() { return ours(); }

bool install(QString* err) {
    const QString app = appImage();
    if (app.isEmpty()) {
        if (err) *err = QObject::tr("Cohort isn't running from an AppImage.");
        return false;
    }
    if (!plainPath(app)) {
        if (err) *err = QObject::tr("The AppImage's path has a character a desktop entry can't hold plainly (\" ` $ \\ %): "
                                    "move or rename it, then try again.");
        return false;
    }
    if (QFile::exists(entryPath()) && !ours()) {
        if (err) *err = QObject::tr("%1 is already there, from something else; it's left as it is.").arg(entryPath());
        return false;
    }
    QFile icon(":/icons/cohort-eql.png");
    if (!icon.open(QIODevice::ReadOnly) || !write(iconPath(), icon.readAll(), err)) return false;
    if (!write(entryPath(), entryText(app).toUtf8(), err)) return false;
    tellDesktop();
    return true;
}

void remove() {
    if (!ours()) return;
    QFile::remove(entryPath());
    QFile::remove(iconPath());
    tellDesktop();
}

void refresh() {
    const QString app = appImage();
    if (app.isEmpty() || !ours() || !plainPath(app)) return;
    // An older copy run by mistake doesn't take the entry from a newer one that's still there.
    const Current was = current();
    const auto now = running();
    if (was.app != app && QFileInfo::exists(was.app) && was.version && now && *was.version > *now) return;
    QFile f(entryPath());
    if (f.open(QIODevice::ReadOnly) && QString::fromUtf8(f.readAll()) == entryText(app)) return;
    f.close();
    if (write(entryPath(), entryText(app).toUtf8(), nullptr)) tellDesktop();
}

// Older Cohort AppImages that would only cause confusion now: the one the menu entry ran (if this
// one is newer), and older ones beside this one (where a browser saves each download). Offered to
// the trash, never deleted; a "no" isn't asked about again.
void offerOldCopies(QWidget* parent) {
    const QString app = appImage();
    const auto now = running();
    if (app.isEmpty() || !now) return;
    QSettings& cfg = settings();
    const QStringList kept = cfg.value("Desktop/KeptOld").toStringList();
    QList<QPair<QString, QString>> old;  // path, version
    auto consider = [&](const QString& path, std::optional<update::Version> v) {
        const QFileInfo fi(path);
        if (path.isEmpty() || !fi.isFile() || fi.absoluteFilePath() == app || kept.contains(fi.absoluteFilePath())) return;
        if (!v || !(*v < *now)) return;  // only ones known to be older
        for (const auto& o : old)
            if (o.first == fi.absoluteFilePath()) return;
        old.append({fi.absoluteFilePath(), update::versionText(*v)});
    };
    if (ours()) {
        const Current was = current();
        consider(was.app, was.version ? was.version : versionInName(QFileInfo(was.app).fileName()));
    }
    for (const QFileInfo& f : QFileInfo(app).absoluteDir().entryInfoList({"Cohort-*.AppImage", "cohort-*.AppImage"}, QDir::Files))
        consider(f.absoluteFilePath(), versionInName(f.fileName()));
    if (old.isEmpty()) return;
    QString list;
    for (const auto& [path, version] : old) list += QStringLiteral("<li>%1 <i>(%2)</i></li>").arg(path.toHtmlEscaped(), version);
    QMessageBox box(QMessageBox::Question, QObject::tr("Older Cohort found"),
                    QObject::tr("<p>This is Cohort %1. These older copies are still here:</p><ul>%2</ul>"
                                "<p>Move them to the trash? Your data and settings aren't in them - they stay.</p>")
                        .arg(QCoreApplication::applicationVersion(), list),
                    QMessageBox::NoButton, parent);
    QPushButton* trash = box.addButton(QObject::tr("Move to Trash"), QMessageBox::AcceptRole);
    box.addButton(QObject::tr("Keep Them"), QMessageBox::RejectRole);
    box.setDefaultButton(trash);
    box.exec();
    QStringList failed;
    QStringList keep = kept;
    for (const auto& [path, version] : old) {
        if (box.clickedButton() != trash) keep << path;
        else if (!QFile::moveToTrash(path)) failed << path;
    }
    cfg.setValue("Desktop/KeptOld", keep);
    if (!failed.isEmpty())
        QMessageBox::warning(parent, QObject::tr("Older Cohort found"),
                             QObject::tr("Couldn't move these to the trash; they're as they were:\n%1").arg(failed.join('\n')));
}

void offerOnce(QWidget* parent) {
    if (appImage().isEmpty() || std::getenv("EQB_SCREENSHOT") || std::getenv("EQB_QUIET")) return;
    offerOldCopies(parent);  // (before refresh: it reads where the entry pointed)
    if (installed()) {
        refresh();
        return;
    }
    QSettings& cfg = settings();
    if (cfg.value("Desktop/Asked", false).toBool()) return;
    cfg.setValue("Desktop/Asked", true);
    const auto answer = QMessageBox::question(
        parent, QObject::tr("Add Cohort to your applications?"),
        QObject::tr("<p>Add Cohort to your applications menu?</p>"
                    "<p>An AppImage installs nothing, so your desktop doesn't know it: no menu entry, and on Wayland no "
                    "icon on its windows. This writes two files - <tt>%1</tt> and its icon - pointing at this AppImage.</p>"
                    "<p>Settings &gt; Applications Menu Entry adds or removes them any time.</p>")
            .arg(entryPath().toHtmlEscaped()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (answer != QMessageBox::Yes) return;
    QString err;
    if (!install(&err)) QMessageBox::warning(parent, QObject::tr("Applications menu"), err);
}

}  // namespace eqb::ui::desktop
