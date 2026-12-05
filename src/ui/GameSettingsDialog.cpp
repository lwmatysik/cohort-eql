#include "ui/GameSettingsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QVBoxLayout>

#include <map>
#include <set>

#include "core/GameSettings.h"
#include "ui/Util.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace eqb {

using namespace ui;
namespace gs = gamesettings;

namespace {

// The zip's own note: what it is and how to put it back without Cohort.
constexpr const char* kManifest = "cohort-backup.txt";

QString characterName(const std::string& character, const std::string& server) {
    return QStringLiteral("%1 (%2)").arg(U(character), U(server));
}

QString gameDir(QWidget* parent, const std::string& logPath) {
    if (std::string d = gs::gameDirFromLog(logPath); !d.empty()) return U(d);
    const QString saved = settings().value("GameSettings/GameDir").toString();
    if (gs::looksLikeGameDir(S(saved))) return saved;
    QMessageBox::information(parent, QObject::tr("Game folder"),
                             QObject::tr("Where is EverQuest Legends installed? Choose the folder with eqgame.exe and "
                                         "eqclient.ini in it."));
    const QString picked = QFileDialog::getExistingDirectory(parent, QObject::tr("EverQuest Legends folder"), saved);
    if (picked.isEmpty()) return {};
    if (!gs::looksLikeGameDir(S(picked))) {
        QMessageBox::warning(parent, QObject::tr("Game folder"),
                             QObject::tr("%1 doesn't look like the EverQuest Legends folder: there's no eqgame.exe or "
                                         "eqclient.ini in it.").arg(QDir::toNativeSeparators(picked)));
        return {};
    }
    settings().setValue("GameSettings/GameDir", picked);
    return picked;
}

bool readFile(const QString& path, std::string& out) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray b = f.readAll();
    out.assign(b.constData(), static_cast<size_t>(b.size()));
    return true;
}

// Every settings file in `dir`, plus the note, zipped to `zip`.
bool zipSettings(const QString& dir, const QString& zip, int& count, QString& err) {
    const auto entries = gs::find(S(dir));
    std::vector<gs::ZipFile> files;
    std::set<QString> characters, skins;
    for (const auto& e : entries) {
        gs::ZipFile f{e.path, {}};
        if (!readFile(dir + "/" + U(e.path), f.data)) {
            err = QObject::tr("Couldn't read %1").arg(QDir::toNativeSeparators(dir + "/" + U(e.path)));
            return false;
        }
        if (e.group == gs::Group::Character) characters.insert(characterName(e.character, e.server));
        if (e.group == gs::Group::Skin) skins.insert(U(e.skin));
        files.push_back(std::move(f));
    }
    count = static_cast<int>(files.size());
    if (files.empty()) return true;
    const QString note = QStringLiteral(
                             "EverQuest Legends settings, backed up by Cohort.\r\n"
                             "made=%1\r\nfrom=%2\r\ncohort=%3\r\ncharacters=%4\r\nskins=%5\r\n\r\n"
                             "Restore with Cohort (File > Restore Game Settings), or copy the other files into the "
                             "EverQuest Legends folder while the game isn't running.\r\n")
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODate), QSysInfo::prettyProductName(),
                                  QCoreApplication::applicationVersion(), QStringList(characters.begin(), characters.end()).join(", "),
                                  QStringList(skins.begin(), skins.end()).join(", "));
    files.insert(files.begin(), gs::ZipFile{kManifest, S(note)});
    std::string why;
    if (!gs::writeZip(S(zip), files, QDateTime::currentSecsSinceEpoch(), why)) {
        err = U(why);
        return false;
    }
    return true;
}

QString safetyDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/game-settings";
}

}  // namespace

bool gameIsRunning() {
#ifdef _WIN32
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe))
        found = lstrcmpiW(pe.szExeFile, L"eqgame.exe") == 0;
    CloseHandle(snap);
    return found;
#elif defined(__linux__)
    // Wine runs it as a process named eqgame.exe.
    const QStringList pids = QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& pid : pids) {
        bool num = false;
        pid.toInt(&num);
        if (!num) continue;
        QFile comm("/proc/" + pid + "/comm");
        if (comm.open(QIODevice::ReadOnly) && comm.readAll().trimmed().compare("eqgame.exe", Qt::CaseInsensitive) == 0)
            return true;
        QFile cmd("/proc/" + pid + "/cmdline");  // the program, not its arguments: "tail eqgame.exe.log" isn't it
        if (cmd.open(QIODevice::ReadOnly) && cmd.read(4096).split('\0').value(0).toLower().endsWith("eqgame.exe")) return true;
    }
    return false;
#else
    QProcess p;
    p.start("pgrep", {"-if", "eqgame.exe"});
    return p.waitForFinished(3000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
#endif
}

void backUpGameSettings(QWidget* parent, const std::string& logPath) {
    const QString dir = gameDir(parent, logPath);
    if (dir.isEmpty()) return;
    QString start = settings().value("GameSettings/LastDir").toString();
    if (start.isEmpty() || !QDir(start).exists()) start = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString suggested = start + "/" + QObject::tr("EQ Legends settings %1.zip").arg(QDate::currentDate().toString(Qt::ISODate));
    QString zip = QFileDialog::getSaveFileName(parent, QObject::tr("Back Up Game Settings"), suggested, QObject::tr("Zip files (*.zip)"));
    if (zip.isEmpty()) return;
    if (!zip.endsWith(".zip", Qt::CaseInsensitive)) zip += ".zip";
    settings().setValue("GameSettings/LastDir", QFileInfo(zip).absolutePath());

    int count = 0;
    QString err;
    if (!zipSettings(dir, zip, count, err)) {
        QMessageBox::warning(parent, QObject::tr("Back Up Game Settings"), QObject::tr("The backup failed: %1").arg(err));
        return;
    }
    if (count == 0) {
        QMessageBox::information(parent, QObject::tr("Back Up Game Settings"),
                                 QObject::tr("There are no settings in %1 yet: play a character first.").arg(QDir::toNativeSeparators(dir)));
        return;
    }
    QString done = QObject::tr("Backed up %n file(s) to %1.", nullptr, count).arg(QDir::toNativeSeparators(zip));
    done += "\n\n" + QObject::tr("To use them on another computer, copy the zip there and choose File > Restore Game "
                                 "Settings in Cohort.");
    if (gameIsRunning())
        done += "\n\n" + QObject::tr("The game is running: it saves its settings when you camp, so anything changed since "
                                     "you logged in isn't in this backup yet.");
    QMessageBox::information(parent, QObject::tr("Back Up Game Settings"), done);
}

void restoreGameSettings(QWidget* parent, const std::string& logPath) {
    const QString dir = gameDir(parent, logPath);
    if (dir.isEmpty()) return;
    const QString start = settings().value("GameSettings/LastDir", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
    const QString zip = QFileDialog::getOpenFileName(parent, QObject::tr("Restore Game Settings"), start, QObject::tr("Zip files (*.zip)"));
    if (zip.isEmpty()) return;
    settings().setValue("GameSettings/LastDir", QFileInfo(zip).absolutePath());

    std::vector<gs::ZipFile> files;
    std::string why;
    if (!gs::readZip(S(zip), files, why)) {
        QMessageBox::warning(parent, QObject::tr("Restore Game Settings"), QObject::tr("Can't use %1: %2").arg(QFileInfo(zip).fileName(), U(why)));
        return;
    }
    // What's in it, sorted into what the player can pick.
    struct Item {
        gs::Entry entry;
        const std::string* data;
    };
    std::vector<Item> items;
    QString made, from;
    std::map<std::pair<std::string, std::string>, int> characters;  // (name, server) -> files
    std::set<std::string> skins;
    bool hasOptions = false, hasLogin = false, hasContacts = false;
    for (const auto& f : files) {
        if (f.name == kManifest) {
            for (const QString& l : U(f.data).split(QRegularExpression("\r?\n"))) {
                if (l.startsWith("made=")) made = QDateTime::fromString(l.mid(5), Qt::ISODate).toString("yyyy-MM-dd hh:mm");
                if (l.startsWith("from=")) from = l.mid(5);
            }
            continue;
        }
        gs::Entry e;
        if (!gs::classify(f.name, e)) continue;  // not something a backup holds: left alone
        hasOptions |= e.group == gs::Group::Options;
        hasLogin |= e.group == gs::Group::Login;
        hasContacts |= e.group == gs::Group::Contacts;
        if (e.group == gs::Group::Character) ++characters[{e.character, e.server}];
        if (e.group == gs::Group::Skin) skins.insert(e.skin);
        items.push_back({std::move(e), &f.data});
    }
    if (items.empty()) {
        QMessageBox::warning(parent, QObject::tr("Restore Game Settings"), QObject::tr("There are no game settings in %1.").arg(QFileInfo(zip).fileName()));
        return;
    }
    // The characters already on this computer: a backup's character can become one of them.
    std::set<std::pair<std::string, std::string>> here;
    const auto present = gs::find(S(dir));
    bool optionsHere = false;
    for (const auto& e : present) {
        if (e.group == gs::Group::Character) here.insert({e.character, e.server});
        optionsHere |= e.group == gs::Group::Options;
    }

    QDialog dlg(parent);
    dlg.setWindowTitle(QObject::tr("Restore Game Settings"));
    auto* v = new QVBoxLayout(&dlg);
    QString about = QObject::tr("From <b>%1</b>").arg(QFileInfo(zip).fileName().toHtmlEscaped());
    if (!made.isEmpty()) about += QObject::tr(", made %1").arg(made);
    if (!from.isEmpty()) about += QObject::tr(" on %1").arg(from.toHtmlEscaped());
    about += QObject::tr(", into %1.").arg(QDir::toNativeSeparators(dir).toHtmlEscaped());
    auto* head = new QLabel(about, &dlg);
    head->setWordWrap(true);
    v->addWidget(head);
    const bool running = gameIsRunning();
    if (running) {
        auto* warn = new QLabel(QObject::tr("<b>EverQuest Legends is running.</b> It saves its settings when you camp, over "
                                            "what's restored now - camp to the desktop or quit the game first."),
                                &dlg);
        warn->setWordWrap(true);
        warn->setStyleSheet("color: #d9534f;");
        v->addWidget(warn);
    }

    QCheckBox* options = nullptr;
    QCheckBox* keepScreen = nullptr;
    if (hasOptions) {
        options = new QCheckBox(QObject::tr("Game options (eqclient.ini)"), &dlg);
        options->setChecked(true);
        v->addWidget(options);
        keepScreen = new QCheckBox(QObject::tr("Keep this computer's screen and graphics settings"), &dlg);
        keepScreen->setToolTip(QObject::tr("Resolution, full screen or windowed, window position, graphics quality, frame "
                                           "rate caps and UI scale stay as they are here; everything else comes from the backup."));
        keepScreen->setChecked(optionsHere);
        keepScreen->setEnabled(optionsHere);
        auto* indent = new QHBoxLayout;
        indent->addSpacing(24);
        indent->addWidget(keepScreen, 1);
        v->addLayout(indent);
        QObject::connect(options, &QCheckBox::toggled, keepScreen, [keepScreen, optionsHere](bool on) { keepScreen->setEnabled(on && optionsHere); });
    }

    struct CharacterRow {
        std::pair<std::string, std::string> from;
        QCheckBox* box;
        QComboBox* as;
    };
    std::vector<CharacterRow> rows;
    if (!characters.empty()) {
        auto* box = new QGroupBox(QObject::tr("Characters: hot buttons, window layout, chat windows, socials"), &dlg);
        auto* grid = new QGridLayout(box);
        int r = 0;
        for (const auto& [who, n] : characters) {
            auto* check = new QCheckBox(characterName(who.first, who.second), box);
            check->setChecked(true);
            auto* as = new QComboBox(box);
            as->addItem(characterName(who.first, who.second) + (here.contains(who) || here.empty() ? QString() : QObject::tr(" - new here")),
                        QStringList{U(who.first), U(who.second)});
            for (const auto& h : here)
                if (h != who) as->addItem(characterName(h.first, h.second), QStringList{U(h.first), U(h.second)});
            as->setToolTip(QObject::tr("Restore as this character - another one of yours on this computer takes on the layout."));
            grid->addWidget(check, r, 0);
            grid->addWidget(new QLabel(QObject::tr("as"), box), r, 1);
            grid->addWidget(as, r, 2);
            QObject::connect(check, &QCheckBox::toggled, as, &QWidget::setEnabled);
            rows.push_back({who, check, as});
            ++r;
        }
        grid->setColumnStretch(2, 1);
        v->addWidget(box);
    }
    QCheckBox* login = nullptr;
    if (hasLogin) {
        login = new QCheckBox(QObject::tr("Login screen: last server, chat colours"), &dlg);
        login->setChecked(true);
        v->addWidget(login);
    }
    QCheckBox* contacts = nullptr;
    if (hasContacts) {
        contacts = new QCheckBox(QObject::tr("Address book and ignore list"), &dlg);
        contacts->setChecked(true);
        v->addWidget(contacts);
    }
    std::map<std::string, QCheckBox*> skinBoxes;
    for (const auto& s : skins) {
        auto* b = new QCheckBox(QObject::tr("UI skin: %1").arg(U(s)), &dlg);
        b->setChecked(true);
        v->addWidget(b);
        skinBoxes[s] = b;
    }
    auto* note = new QLabel(QObject::tr("The settings there now are backed up first, so you can go back: restore the newest "
                                        "\"before restore\" zip in %1.").arg(QDir::toNativeSeparators(safetyDir()).toHtmlEscaped()),
                            &dlg);
    note->setWordWrap(true);
    note->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dlg);
    buttons->addButton(QObject::tr("Restore"), QDialogButtonBox::AcceptRole);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(buttons);
    dlg.resize(560, dlg.sizeHint().height());
    if (dlg.exec() != QDialog::Accepted) return;

    // Two of the backup's characters onto one of these would mix their files.
    std::map<std::pair<std::string, std::string>, std::pair<std::string, std::string>> target;
    std::set<std::pair<std::string, std::string>> taken;
    for (const auto& row : rows) {
        if (!row.box->isChecked()) continue;
        const QStringList t = row.as->currentData().toStringList();
        const std::pair<std::string, std::string> to{S(t.value(0)), S(t.value(1))};
        if (!taken.insert(to).second) {
            QMessageBox::warning(parent, QObject::tr("Restore Game Settings"),
                                 QObject::tr("Two characters are set to restore as %1 - pick one.").arg(characterName(to.first, to.second)));
            return;
        }
        target[row.from] = to;
    }
    if (running && gameIsRunning() &&
        QMessageBox::warning(parent, QObject::tr("Restore Game Settings"),
                             QObject::tr("The game is still running, and will save over these when you camp. Restore anyway?"),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;

    // What's chosen, and where it goes.
    std::vector<std::pair<QString, std::string>> writes;  // relative path, contents
    for (const auto& it : items) {
        const gs::Entry& e = it.entry;
        std::string rel = e.path;
        std::string data = *it.data;
        switch (e.group) {
            case gs::Group::Options:
                if (!options || !options->isChecked()) continue;
                if (keepScreen && keepScreen->isChecked()) {
                    std::string mine;
                    if (readFile(dir + "/" + U(e.path), mine)) data = gs::keepLocalDisplay(data, mine);
                }
                break;
            case gs::Group::Character: {
                auto t = target.find({e.character, e.server});
                if (t == target.end()) continue;
                rel = gs::renamedFor(e, t->second.first, t->second.second);
                break;
            }
            case gs::Group::Login:
                if (!login || !login->isChecked()) continue;
                break;
            case gs::Group::Contacts:
                if (!contacts || !contacts->isChecked()) continue;
                break;
            case gs::Group::Skin: {
                auto b = skinBoxes.find(e.skin);
                if (b == skinBoxes.end() || !b->second->isChecked()) continue;
                break;
            }
        }
        writes.emplace_back(U(rel), std::move(data));
    }
    if (writes.empty()) return;

    // First, what's there now.
    QDir().mkpath(safetyDir());
    const QString safety = safetyDir() + "/" + QObject::tr("before restore %1.zip").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd hh.mm.ss"));
    int saved = 0;
    QString err;
    if (!zipSettings(dir, safety, saved, err)) {
        QMessageBox::warning(parent, QObject::tr("Restore Game Settings"),
                             QObject::tr("Nothing was restored: the settings there now couldn't be backed up first (%1).").arg(err));
        return;
    }
    int done = 0;
    QStringList failed;
    for (const auto& [rel, data] : writes) {
        const QString path = dir + "/" + rel;
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile f(path);
        if (f.open(QIODevice::WriteOnly) && f.write(data.data(), static_cast<qint64>(data.size())) == static_cast<qint64>(data.size()) &&
            f.commit())
            ++done;
        else
            failed << rel;
    }
    QString msg = QObject::tr("Restored %n file(s).", nullptr, done);
    if (saved > 0) msg += "\n\n" + QObject::tr("What was there before is in:\n%1").arg(QDir::toNativeSeparators(safety));
    if (!failed.isEmpty())
        msg += "\n\n" + QObject::tr("Couldn't write: %1").arg(failed.join(", "));
    if (failed.isEmpty())
        QMessageBox::information(parent, QObject::tr("Restore Game Settings"), msg);
    else
        QMessageBox::warning(parent, QObject::tr("Restore Game Settings"), msg);
}

}  // namespace eqb
