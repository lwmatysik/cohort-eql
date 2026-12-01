#include "ui/LlmClient.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

namespace eqb::ui {

// Here, not in the header: comparing a QPointer needs the complete type (older compilers insist).
bool LlmClient::busy() const { return reply_ != nullptr; }

namespace {
QNetworkRequest toRequest(const llm::HttpCall& c, int timeoutMs) {
    QNetworkRequest q{QUrl(c.url)};
    for (const auto& [k, v] : c.headers) q.setRawHeader(k, v);
    q.setTransferTimeout(timeoutMs);  // no bytes for this long: give up
    q.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    return q;
}

QString networkError(QNetworkReply* r) {
    switch (r->error()) {
        case QNetworkReply::ConnectionRefusedError: return QObject::tr("Connection refused - is the server running at %1?").arg(r->url().authority());
        case QNetworkReply::HostNotFoundError: return QObject::tr("Host not found: %1").arg(r->url().host());
        case QNetworkReply::TimeoutError:
        case QNetworkReply::OperationCanceledError: return QObject::tr("The server stopped responding.");
        default: return r->errorString();
    }
}
}  // namespace

LlmClient::LlmClient(QObject* parent) : QObject(parent) {}

// Made on the first question: Qt's network stack (and its TLS library) loads with it, and most runs
// never ask anything.
QNetworkAccessManager* LlmClient::net() {
    if (!net_) net_ = new QNetworkAccessManager(this);
    return net_;
}

void LlmClient::send(const llm::Request& r) {
    cancel();
    const llm::HttpCall c = llm::chatCall(r);
    parser_ = std::make_unique<llm::StreamParser>(r.wire);
    errorBody_.clear();
    failed_ = false;
    streamError_.clear();
    usage_ = {};
    clock_.start();
    // A local model can think for minutes before its first word; the cloud ones answer quickly.
    reply_ = net()->post(toRequest(c, llm::isLocal(r.base) ? 600000 : 180000), c.body);
    connect(reply_, &QNetworkReply::readyRead, this, &LlmClient::onData);
    connect(reply_, &QNetworkReply::finished, this, &LlmClient::onDone);
}

void LlmClient::cancel() {
    if (!reply_) return;
    QNetworkReply* r = reply_;
    reply_ = nullptr;
    r->disconnect(this);
    r->abort();
    r->deleteLater();
}

void LlmClient::onData() {
    if (!reply_) return;
    const int status = reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status >= 400) {  // an error page, not a stream
        failed_ = true;
        errorBody_ += reply_->readAll();
        return;
    }
    for (const llm::Delta& d : parser_->feed(reply_->readAll())) {
        if (!d.reasoning.isEmpty()) emit reasoning(d.reasoning);
        if (!d.text.isEmpty()) emit text(d.text);
        if (d.inTokens >= 0) usage_.inTokens = d.inTokens;
        if (d.outTokens >= 0) usage_.outTokens = d.outTokens;
        if (!d.stopReason.isEmpty()) usage_.stopReason = d.stopReason;
        if (!d.error.isEmpty()) streamError_ = d.error;
    }
}

void LlmClient::onDone() {
    QNetworkReply* r = reply_;
    if (!r) return;
    onData();
    reply_ = nullptr;
    r->deleteLater();
    for (const llm::Delta& d : parser_->finish()) {
        if (!d.reasoning.isEmpty()) emit reasoning(d.reasoning);
        if (!d.text.isEmpty()) emit text(d.text);
    }
    usage_.seconds = static_cast<double>(clock_.elapsed()) / 1000.0;
    QString error = streamError_;
    const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (failed_ || status >= 400) {
        const QString detail = llm::errorText(errorBody_);
        error = tr("HTTP %1%2").arg(status).arg(detail.isEmpty() ? QString() : ": " + detail);
        if (status == 401 || status == 403) error += tr(" (check the API key)");
    } else if (error.isEmpty() && r->error() != QNetworkReply::NoError) {
        error = networkError(r);
    }
    emit finished(usage_, error);
}

void LlmClient::listModels(llm::Wire wire, const QString& base, const QString& key) {
    const llm::HttpCall c = llm::modelsCall(wire, base, key);
    QNetworkReply* r = net()->get(toRequest(c, 15000));
    connect(r, &QNetworkReply::finished, this, [this, r, wire] {
        r->deleteLater();
        const QByteArray body = r->readAll();
        const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status >= 400) {
            emit models({}, tr("HTTP %1: %2").arg(status).arg(llm::errorText(body)));
            return;
        }
        if (r->error() != QNetworkReply::NoError) {
            emit models({}, networkError(r));
            return;
        }
        emit models(llm::parseModels(wire, body), QString());
    });
}

}  // namespace eqb::ui
