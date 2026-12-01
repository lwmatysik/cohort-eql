#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>

#include <memory>

#include "ui/LlmWire.h"

class QNetworkAccessManager;
class QNetworkReply;

namespace eqb::ui {

// Streams one chat answer at a time from whichever API the request names.
class LlmClient : public QObject {
    Q_OBJECT
public:
    explicit LlmClient(QObject* parent = nullptr);
    void send(const llm::Request& r);
    void cancel();
    bool busy() const;
    void listModels(llm::Wire wire, const QString& base, const QString& key);

    struct Usage {
        int inTokens = -1, outTokens = -1;
        double seconds = 0;
        QString stopReason;
    };

signals:
    void text(const QString& chunk);
    void reasoning(const QString& chunk);
    void finished(const eqb::ui::LlmClient::Usage& usage, const QString& error);  // error empty on success
    void models(const QStringList& names, const QString& error);

private:
    void onData();
    void onDone();

    QNetworkAccessManager* net();
    QNetworkAccessManager* net_ = nullptr;
    QPointer<QNetworkReply> reply_;
    std::unique_ptr<llm::StreamParser> parser_;
    QByteArray errorBody_;
    bool failed_ = false;
    QString streamError_;
    Usage usage_;
    QElapsedTimer clock_;
};

}  // namespace eqb::ui
