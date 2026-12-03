#include "ui/UpdateCheck.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QUrl>
#include <QVBoxLayout>

#include <functional>
#include <memory>

#include "ui/UpdateWire.h"

namespace eqb::ui {

namespace {

QString thisOs() {
#if defined(Q_OS_WIN)
    return "windows";
#elif defined(Q_OS_MACOS)
    return "macos";
#elif defined(EQB_DEB)
    return QStringLiteral("deb:" EQB_DEB);  // installed from a .deb: the same distribution's next one
#else
    return "linux";
#endif
}

QString hashCommand(const QString& os, const QString& file) {
    if (os == "windows") return QString("Get-FileHash -Algorithm SHA256 %1").arg(file);
    if (os == "macos") return QString("shasum -a 256 %1").arg(file);
    return QString("sha256sum %1").arg(file);
}

void showResult(QWidget* parent, const update::Version& current, const QList<update::Release>& all) {
    const QList<update::Release> newer = update::newerThan(all, current);
    if (newer.isEmpty()) {
        QMessageBox::information(parent, QObject::tr("Check for Updates"),
                                 all.isEmpty() ? QObject::tr("GitHub lists no releases of Cohort yet.")
                                               : QObject::tr("You have the latest version, %1.").arg(update::versionText(current)));
        return;
    }
    const update::Release& latest = newer.front();
    auto* dlg = new QDialog(parent);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowTitle(QObject::tr("Cohort %1 is out").arg(update::versionText(latest.version)));
    dlg->resize(640, 520);
    auto* v = new QVBoxLayout(dlg);
    auto* head = new QLabel(QObject::tr("<b>Cohort %1 is out.</b> You have %2. What's changed since:")
                                .arg(update::versionText(latest.version).toHtmlEscaped(), update::versionText(current)));
    v->addWidget(head);
    // The notes as plain text only: nothing in them is a link, an image or markup that could load
    // or run anything.
    QString notes;
    for (const update::Release& r : newer) {
        notes += QString("%1%2\n\n").arg(update::versionText(r.version), r.published.isEmpty() ? QString() : "  (" + r.published + ")");
        notes += (r.notes.isEmpty() ? QObject::tr("(no notes)") : r.notes) + "\n\n";
    }
    auto* text = new QPlainTextEdit(notes.trimmed());
    text->setReadOnly(true);
    v->addWidget(text, 1);

    const QString os = thisOs();
    if (const update::Asset* a = update::assetFor(latest, os)) {
        QString info = QObject::tr("Your download: %1 (%2 MB)").arg(a->name).arg(a->size / 1048576.0, 0, 'f', 1);
        if (!a->sha256.isEmpty())
            info += "\n" + QObject::tr("SHA-256: %1\nCheck it after downloading, before you run it - the result should match:\n  %2")
                               .arg(a->sha256, hashCommand(os, a->name));
        else
            info += "\n" + QObject::tr("GitHub gave no SHA-256 for it.");
        auto* lbl = new QLabel(info);
        lbl->setTextFormat(Qt::PlainText);
        lbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        lbl->setWordWrap(true);
        v->addWidget(lbl);
    }
    auto* note = new QLabel(os.startsWith("deb:")
                                ? QObject::tr("Cohort doesn't download or install anything itself. Get the new .deb from the "
                                              "release page, check its SHA-256, and install it over this one with\n"
                                              "  sudo apt install ./%1\nYour data and settings stay.")
                                      .arg(update::assetFor(latest, os) ? update::assetFor(latest, os)->name : QStringLiteral("Cohort-*.deb"))
                                : QObject::tr("Cohort doesn't download or install anything itself. Get the new version from the "
                                              "release page, check its SHA-256, and replace this one; your data and settings stay."));
    note->setWordWrap(true);
    v->addWidget(note);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto* open = buttons->addButton(QObject::tr("Open the Release Page"), QDialogButtonBox::AcceptRole);
    const QString url = latest.url;  // checked: https://github.com/<repo>/releases/tag/vX.Y.Z
    QObject::connect(open, &QPushButton::clicked, dlg, [url] { QDesktopServices::openUrl(QUrl(url, QUrl::StrictMode)); });
    if (const update::Asset* a = update::assetFor(latest, os); a && !a->sha256.isEmpty()) {
        auto* copy = buttons->addButton(QObject::tr("Copy SHA-256"), QDialogButtonBox::ActionRole);
        const QString sum = a->sha256;
        QObject::connect(copy, &QPushButton::clicked, dlg, [sum] { QApplication::clipboard()->setText(sum); });
    }
    QObject::connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::close);
    v->addWidget(buttons);
    dlg->show();
}

}  // namespace

void checkForUpdates(QWidget* parent) {
    const auto current = update::parseVersion(QCoreApplication::applicationVersion());
    if (!current) {
        QMessageBox::warning(parent, QObject::tr("Check for Updates"),
                             QObject::tr("This build's version (%1) isn't a release version, so there's nothing to compare.")
                                 .arg(QCoreApplication::applicationVersion()));
        return;
    }
    // Every time, before anything touches the network.
    const auto ok = QMessageBox::question(
        parent, QObject::tr("Check for Updates"),
        QObject::tr("<p>Check GitHub for a newer version of Cohort?</p>"
                    "<p>This makes one encrypted request to <b>api.github.com</b> for the list of Cohort's releases, "
                    "then closes the connection. Nothing about you or your play is sent (GitHub sees your IP address, "
                    "as with any website).</p>"
                    "<p>Cohort never downloads or installs anything by itself.</p>"),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (ok != QMessageBox::Yes) return;
    if (!QSslSocket::supportsSsl()) {
        QMessageBox::warning(parent, QObject::tr("Check for Updates"),
                             QObject::tr("No TLS support is available, so Cohort won't make the request."));
        return;
    }

    QPointer<QProgressDialog> progress = new QProgressDialog(QObject::tr("Asking GitHub for Cohort's releases..."),
                                                             QObject::tr("Cancel"), 0, 0, parent);
    progress->setWindowTitle(QObject::tr("Check for Updates"));
    progress->setMinimumDuration(300);
    progress->setAttribute(Qt::WA_DeleteOnClose);
    QPointer<QWidget> owner(parent);
    const std::function<void()> cancel = fetchReleases(parent, [progress, owner, current](QList<update::Release> releases, QString err) {
        if (progress) progress->close();
        if (!owner || err == "cancelled") return;
        if (!err.isEmpty()) {
            QMessageBox::warning(owner, QObject::tr("Check for Updates"), QObject::tr("Couldn't check for updates.\n\n%1").arg(err));
            return;
        }
        showResult(owner, *current, releases);
    });
    QObject::connect(progress, &QProgressDialog::canceled, progress, [cancel] { cancel(); });
}

std::function<void()> fetchReleases(QObject* owner, std::function<void(QList<update::Release>, QString)> done) {
    auto* net = new QNetworkAccessManager(owner);
    QNetworkRequest req(QUrl(QString("https://api.github.com/repos/%1/releases?per_page=30").arg(update::kRepo)));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    req.setRawHeader("User-Agent", "Cohort-update-check");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);  // follow none
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setTransferTimeout(20000);
    QSslConfiguration ssl = QSslConfiguration::defaultConfiguration();
    ssl.setPeerVerifyMode(QSslSocket::VerifyPeer);  // the default for clients; said here so it stays so
    ssl.setProtocol(QSsl::TlsV1_2OrLater);
    req.setSslConfiguration(ssl);

    QNetworkReply* reply = net->get(req);
    auto failure = std::make_shared<QString>();
    // A certificate problem is never waved through: the request ends there.
    QObject::connect(reply, &QNetworkReply::sslErrors, reply, [reply, failure](const QList<QSslError>& errors) {
        QStringList why;
        for (const QSslError& e : errors) why << e.errorString();
        *failure = QObject::tr("The connection's certificate didn't check out, so Cohort stopped: %1").arg(why.join("; "));
        reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [reply, failure](qint64 got, qint64 total) {
        if (got > update::kMaxBytes || total > update::kMaxBytes) {
            *failure = QObject::tr("The answer was far larger than a list of releases should be, so Cohort stopped reading it.");
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::finished, net, [net, reply, failure, done] {
        QString err = *failure;
        QByteArray body;
        if (err.isEmpty()) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QUrl at = reply->url();
            if (reply->error() != QNetworkReply::NoError) err = reply->errorString();
            else if (status != 200) err = QObject::tr("GitHub answered with status %1.").arg(status);
            else if (at.scheme() != "https" || at.host() != "api.github.com")
                err = QObject::tr("The answer came from somewhere other than api.github.com.");
            else if (reply->sslConfiguration().peerCertificate().isNull())
                err = QObject::tr("The connection had no verified certificate.");
            else if (!reply->header(QNetworkRequest::ContentTypeHeader).toString().startsWith("application/json"))
                err = QObject::tr("The answer wasn't JSON.");
            else body = reply->read(update::kMaxBytes + 1);
        }
        // Done with the network: drop the reply, its connections and the manager.
        reply->deleteLater();
        net->clearConnectionCache();
        net->clearAccessCache();
        net->deleteLater();
        QList<update::Release> releases;
        if (err.isEmpty()) releases = update::parseReleases(body, &err);
        done(std::move(releases), std::move(err));
    });
    QPointer<QNetworkReply> r(reply);
    return [r, failure] {
        if (!r) return;
        *failure = "cancelled";
        r->abort();
    };
}

}  // namespace eqb::ui
