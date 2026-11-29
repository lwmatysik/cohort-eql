#pragma once
#include <QHash>
#include <QTimer>

#include <string>
#include <vector>

#include "core/Rag.h"
#include "ui/LlmClient.h"
#include "ui/Pages.h"

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTextBrowser;
class QThread;
class QToolButton;

namespace eqb::ui {

class CrawlTracker;

// Ask questions about the game. Each question pulls the most relevant wiki notes from a local
// search index (and, if you allow it, a summary of your own character from the log), and sends
// them with the question to the model you choose: one on your own machine or network (Ollama,
// llama.cpp, LM Studio) or a paid API (Claude, OpenAI, Meta's Llama API).
class Gear;

class AssistantPage : public Page {
    Q_OBJECT
public:
    AssistantPage(Engine& engine, CrawlTracker& crawl, std::string ragPath, QWidget* parent = nullptr);
    ~AssistantPage() override;
    void updatePage(const Snapshot& s, bool dbChanged) override;
    // Your trio, kit, treasure hunt and factions, for the player summary and gear questions.
    void setGear(Gear* gear) { gear_ = gear; }
    // Screenshot runs (EQB_ASK): ask a question as if typed; busy() while it's answering.
    void askForCapture(const QString& question);
    bool busy() const { return client_->busy() || builder_ != nullptr; }

protected:
    void showEvent(QShowEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Source { QString title, url; };
    struct Turn {
        QString question, answer, reasoning, meta, error;
        QString notice;  // something the app did along the way ("asked again without thinking")
        std::vector<Source> sources;
        bool streaming = false;
    };
    struct Conn {  // the chosen provider's settings
        QString preset, base, model, key;
        llm::Wire wire = llm::Wire::OpenAI;
    };

    void ensureIndex();
    void loadConnection();
    Conn connection() const;
    QString keyFor(const QString& preset) const;
    void connectionDialog();
    void refreshModels();
    void updateDestination();
    void send();
    void newChat();
    void scheduleRender();
    void render();
    QString playerContext() const;
    QString buildSystem(const QString& question, std::vector<Source>& sources) const;

    Engine& engine_;
    CrawlTracker& crawl_;
    Gear* gear_ = nullptr;
    std::string ragPath_;
    rag::Index index_;
    QThread* builder_ = nullptr;
    QString indexState_;

    LlmClient* client_ = nullptr;
    std::vector<Turn> turns_;
    QHash<QString, QString> sessionKeys_;  // keys typed this run but not remembered
    int64_t tokensIn_ = 0, tokensOut_ = 0;
    bool sendWhenModels_ = false;  // a question is waiting for the model list (no model was chosen)
    llm::Request last_;            // the request being answered, to ask again without thinking

    QComboBox* preset_ = nullptr;
    QComboBox* model_ = nullptr;
    QToolButton* refresh_ = nullptr;
    QTextBrowser* view_ = nullptr;
    QPlainTextEdit* input_ = nullptr;
    QPushButton* send_ = nullptr;
    QLabel* dest_ = nullptr;
    QLabel* status_ = nullptr;
    QTimer renderTimer_;
};

}  // namespace eqb::ui
