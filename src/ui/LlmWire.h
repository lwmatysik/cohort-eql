#pragma once
// The three chat APIs the assistant speaks, as plain data in and out (no networking here, so
// it's testable):
//   OpenAI   POST {base}/chat/completions, SSE "data:" chunks. OpenAI itself, and the
//            OpenAI-compatible servers: llama.cpp, LM Studio, vLLM, Meta's Llama API, OpenRouter...
//   Ollama   POST {base}/api/chat, one JSON object per line.
//   Claude   POST {base}/v1/messages (Anthropic's Messages API), SSE named events.
// Reasoning ("thinking") text is kept apart from the answer whichever way a server sends it:
// a separate field (reasoning_content, message.thinking, thinking_delta) or <think> tags inline.

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <utility>
#include <vector>

namespace eqb::ui::llm {

enum class Wire { OpenAI, Ollama, Claude };

struct Preset {
    const char* id;
    QString name;
    Wire wire;
    QString base;     // default base URL
    QString model;    // default model ("" = pick one from the list)
    QString keyEnv;   // environment variable that can hold the key
    bool needsKey;
    QString note;
};
const std::vector<Preset>& presets();
const Preset* presetById(const QString& id);

struct Message {
    QString role;  // "user" or "assistant"
    QString text;
};

struct Request {
    Wire wire = Wire::OpenAI;
    QString base, model, key;
    QString system;
    std::vector<Message> messages;
    int maxTokens = 4096;
    int contextTokens = 16384;  // Ollama only: its default window is small enough to cut prompts off
    // false: ask a local reasoning model (Qwen3, DeepSeek-R1...) to answer straight away - many
    // times faster. Sent to Ollama ("think") and local OpenAI-compatible servers
    // (chat_template_kwargs, which llama.cpp and vLLM pass to the model's template).
    bool think = true;
};

struct HttpCall {
    QString url;
    std::vector<std::pair<QByteArray, QByteArray>> headers;
    QByteArray body;  // empty = GET
};

HttpCall chatCall(const Request& r);
HttpCall modelsCall(Wire wire, const QString& base, const QString& key);
QStringList parseModels(Wire wire, const QByteArray& body);
// A readable message from an error response body ("" if it isn't one).
QString errorText(const QByteArray& body);

struct Delta {
    QString text;       // answer text
    QString reasoning;  // thinking text
    bool done = false;
    QString stopReason;  // "length"/"max_tokens" when cut off by the token limit
    QString error;
    int inTokens = -1, outTokens = -1;  // usage, when the server reports it
};

// Feed the response bytes as they arrive; get back what they meant.
class StreamParser {
public:
    explicit StreamParser(Wire wire) : wire_(wire) {}
    std::vector<Delta> feed(const QByteArray& bytes);
    std::vector<Delta> finish();  // the end of the response: flush whatever is pending

private:
    void line(const QByteArray& line, std::vector<Delta>& out);
    void json(const QByteArray& data, std::vector<Delta>& out);
    void text(const QString& t, Delta& d);  // answer text, routing <think> blocks to reasoning

    Wire wire_;
    QByteArray buf_;
    bool inThink_ = false;
    QString held_;  // the start of what may be a <think> tag split across chunks
};

// The host a base URL points at, and whether it's on this machine or the local network (no
// per-token bill) rather than out on the internet.
QString hostOf(const QString& base);
bool isLocal(const QString& base);

}  // namespace eqb::ui::llm
