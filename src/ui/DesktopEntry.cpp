#include "ui/DesktopEntry.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

#include <cstdlib>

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
               "%3\n")
        .arg('"' + appImagePath + '"', appImagePath, QString::fromLatin1(kMark));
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
    QFile f(entryPath());
    if (f.open(QIODevice::ReadOnly) && QString::fromUtf8(f.readAll()) == entryText(app)) return;
    f.close();
    if (write(entryPath(), entryText(app).toUtf8(), nullptr)) tellDesktop();
}

void offerOnce(QWidget* parent) {
    if (appImage().isEmpty() || std::getenv("EQB_SCREENSHOT") || std::getenv("EQB_QUIET")) return;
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
