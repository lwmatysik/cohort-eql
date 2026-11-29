#include "ui/LlmWire.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

namespace eqb::ui::llm {

namespace {

QString trimBase(QString b) {
    b = b.trimmed();
    while (b.endsWith('/')) b.chop(1);
    return b;
}

QByteArray toJson(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

QJsonArray chatMessages(const Request& r, bool systemInline) {
    QJsonArray a;
    if (systemInline && !r.system.isEmpty()) a.append(QJsonObject{{"role", "system"}, {"content", r.system}});
    for (const Message& m : r.messages) a.append(QJsonObject{{"role", m.role}, {"content", m.text}});
    return a;
}

int intOr(const QJsonValue& v, int fallback) { return v.isDouble() ? v.toInt() : fallback; }

}  // namespace

const std::vector<Preset>& presets() {
    static const std::vector<Preset> p = {
        {"ollama", QObject::tr("Ollama (local)"), Wire::Ollama, "http://localhost:11434", "", "", false,
         QObject::tr("Ollama's own API. Models run on your machine or network; nothing is billed.")},
        {"local", QObject::tr("llama.cpp / LM Studio / vLLM (local)"), Wire::OpenAI, "http://localhost:8080/v1", "", "", false,
         QObject::tr("Any local server with an OpenAI-compatible API (llama-server, LM Studio on :1234/v1, vLLM on :8000/v1...).")},
        {"claude", QObject::tr("Anthropic Claude"), Wire::Claude, "https://api.anthropic.com", "claude-sonnet-5-5",
         "ANTHROPIC_API_KEY", true, QObject::tr("Claude through Anthropic's Messages API. Billed per token to your API key.")},
        {"openai", QObject::tr("OpenAI"), Wire::OpenAI, "https://api.openai.com/v1", "", "OPENAI_API_KEY", true,
         QObject::tr("OpenAI's Chat Completions API. Billed per token to your API key.")},
        {"llama", QObject::tr("Meta Llama API"), Wire::OpenAI, "https://api.llama.com/compat/v1", "", "LLAMA_API_KEY", true,
         QObject::tr("Meta's hosted Llama models, through their OpenAI-compatible endpoint.")},
        {"custom", QObject::tr("Other OpenAI-compatible"), Wire::OpenAI, "", "", "", true,
         QObject::tr("OpenRouter, Groq, Together, a proxy... anything that speaks /chat/completions.")},
    };
    return p;
}

const Preset* presetById(const QString& id) {
    for (const Preset& p : presets())
        if (id == QLatin1String(p.id)) return &p;
    return nullptr;
}

HttpCall chatCall(const Request& r) {
    HttpCall c;
    const QString base = trimBase(r.base);
    c.headers.push_back({"Content-Type", "application/json"});
    switch (r.wire) {
        case Wire::OpenAI: {
            c.url = base + "/chat/completions";
            if (!r.key.isEmpty()) c.headers.push_back({"Authorization", "Bearer " + r.key.toUtf8()});
            QJsonObject o{{"model", r.model}, {"messages", chatMessages(r, true)}, {"stream", true}};
            // OpenAI's own newer models take max_completion_tokens and reject max_tokens; the
            // compatible servers mostly know only max_tokens.
            if (hostOf(base) == "api.openai.com") {
                o["max_completion_tokens"] = r.maxTokens;
                o["stream_options"] = QJsonObject{{"include_usage", true}};
            } else {
                o["max_tokens"] = r.maxTokens;
                if (!r.think && isLocal(base)) o["chat_template_kwargs"] = QJsonObject{{"enable_thinking", false}};
            }
            c.body = toJson(o);
            break;
        }
        case Wire::Ollama: {
            c.url = base + "/api/chat";
            if (!r.key.isEmpty()) c.headers.push_back({"Authorization", "Bearer " + r.key.toUtf8()});
            QJsonObject o{{"model", r.model},
                          {"messages", chatMessages(r, true)},
                          {"stream", true},
                          {"options", QJsonObject{{"num_predict", r.maxTokens}, {"num_ctx", r.contextTokens}}}};
            if (!r.think) o["think"] = false;
            c.body = toJson(o);
            break;
        }
        case Wire::Claude: {
            c.url = base + "/v1/messages";
            c.headers.push_back({"x-api-key", r.key.toUtf8()});
            c.headers.push_back({"anthropic-version", "2026-10-21"});
            // No temperature/top_p/top_k: API version 2026-10-21 rejects them.
            QJsonObject o{{"model", r.model}, {"max_tokens", r.maxTokens}, {"messages", chatMessages(r, false)}, {"stream", true}};
            if (!r.system.isEmpty()) o["system"] = r.system;
            c.body = toJson(o);
            break;
        }
    }
    return c;
}

HttpCall modelsCall(Wire wire, const QString& base, const QString& key) {
    HttpCall c;
    const QString b = trimBase(base);
    switch (wire) {
        case Wire::OpenAI:
            c.url = b + "/models";
            if (!key.isEmpty()) c.headers.push_back({"Authorization", "Bearer " + key.toUtf8()});
            break;
        case Wire::Ollama:
            c.url = b + "/api/tags";
            if (!key.isEmpty()) c.headers.push_back({"Authorization", "Bearer " + key.toUtf8()});
            break;
        case Wire::Claude:
            c.url = b + "/v1/models?limit=100";
            c.headers.push_back({"x-api-key", key.toUtf8()});
            c.headers.push_back({"anthropic-version", "2026-10-21"});
            break;
    }
    return c;
}

QStringList parseModels(Wire wire, const QByteArray& body) {
    QStringList out;
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    if (wire == Wire::Ollama) {
        for (const auto& m : o["models"].toArray()) out << m.toObject()["name"].toString();
    } else {
        for (const auto& m : o["data"].toArray()) out << m.toObject()["id"].toString();
        if (out.isEmpty())  // llama.cpp also answers in Ollama's shape
            for (const auto& m : o["models"].toArray()) out << m.toObject()["name"].toString();
    }
    out.removeAll(QString());
    out.removeDuplicates();
    return out;
}

QString errorText(const QByteArray& body) {
    const QJsonDocument d = QJsonDocument::fromJson(body);
    if (!d.isObject()) return QString::fromUtf8(body.left(300)).trimmed();
    const QJsonObject o = d.object();
    const QJsonValue e = o["error"];
    if (e.isObject()) {
        const QJsonObject eo = e.toObject();
        QString msg = eo["message"].toString();
        const QString type = eo["type"].toString();
        if (!type.isEmpty() && !msg.contains(type)) msg = type + ": " + msg;
        return msg;
    }
    if (e.isString()) return e.toString();
    if (o["detail"].isString()) return o["detail"].toString();
    if (o["message"].isString()) return o["message"].toString();
    return {};
}

std::vector<Delta> StreamParser::feed(const QByteArray& bytes) {
    std::vector<Delta> out;
    buf_ += bytes;
    qsizetype nl;
    while ((nl = buf_.indexOf('\n')) >= 0) {
        QByteArray ln = buf_.left(nl);
        buf_.remove(0, nl + 1);
        if (ln.endsWith('\r')) ln.chop(1);
        line(ln, out);
    }
    return out;
}

std::vector<Delta> StreamParser::finish() {
    std::vector<Delta> out;
    if (!buf_.trimmed().isEmpty()) line(buf_.trimmed(), out);
    buf_.clear();
    if (!held_.isEmpty()) {  // a "<thi" that never became a tag was just text
        Delta d;
        (inThink_ ? d.reasoning : d.text) = held_;
        held_.clear();
        out.push_back(d);
    }
    return out;
}

void StreamParser::line(const QByteArray& ln, std::vector<Delta>& out) {
    if (ln.isEmpty()) return;
    if (wire_ == Wire::Ollama) {
        json(ln, out);
        return;
    }
    if (!ln.startsWith("data:")) return;  // "event:" names, ": keep-alive" comments
    const QByteArray data = ln.mid(5).trimmed();
    if (data == "[DONE]") {
        Delta d;
        d.done = true;
        out.push_back(d);
        return;
    }
    json(data, out);
}

void StreamParser::text(const QString& t, Delta& d) {
    // Some servers leave a reasoning model's <think>...</think> in the answer text.
    static const QString open = QStringLiteral("<think>"), close = QStringLiteral("</think>");
    QString s = held_ + t;
    held_.clear();
    while (!s.isEmpty()) {
        const QString& tag = inThink_ ? close : open;
        const qsizetype at = s.indexOf(tag);
        if (at >= 0) {
            (inThink_ ? d.reasoning : d.text) += s.left(at);
            s.remove(0, at + tag.size());
            inThink_ = !inThink_;
            continue;
        }
        // Hold back a tail that could be the start of the tag, until the next chunk says.
        qsizetype keep = 0;
        for (qsizetype n = std::min<qsizetype>(tag.size() - 1, s.size()); n > 0; --n)
            if (tag.startsWith(s.right(n))) {
                keep = n;
                break;
            }
        (inThink_ ? d.reasoning : d.text) += s.left(s.size() - keep);
        held_ = s.right(keep);
        break;
    }
}

void StreamParser::json(const QByteArray& data, std::vector<Delta>& out) {
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(data, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) return;
    const QJsonObject o = doc.object();
    Delta d;
    if (const QJsonValue e = o["error"]; !e.isUndefined() && !e.isNull()) {
        d.error = e.isObject() ? e.toObject()["message"].toString() : e.toString();
        if (d.error.isEmpty()) d.error = QStringLiteral("error from the server");
        d.done = true;
        out.push_back(d);
        return;
    }
    switch (wire_) {
        case Wire::OpenAI: {
            const QJsonArray choices = o["choices"].toArray();
            if (!choices.isEmpty()) {
                const QJsonObject c = choices[0].toObject();
                const QJsonObject delta = c["delta"].toObject();
                d.reasoning = delta["reasoning_content"].toString();
                if (d.reasoning.isEmpty()) d.reasoning = delta["reasoning"].toString();
                text(delta["content"].toString(), d);
                if (c["finish_reason"].isString()) d.stopReason = c["finish_reason"].toString();
            }
            if (o["usage"].isObject()) {
                const QJsonObject u = o["usage"].toObject();
                d.inTokens = intOr(u["prompt_tokens"], -1);
                d.outTokens = intOr(u["completion_tokens"], -1);
            } else if (o["timings"].isObject()) {  // llama.cpp
                const QJsonObject t = o["timings"].toObject();
                d.inTokens = intOr(t["prompt_n"], -1);
                d.outTokens = intOr(t["predicted_n"], -1);
            }
            break;
        }
        case Wire::Ollama: {
            const QJsonObject m = o["message"].toObject();
            d.reasoning = m["thinking"].toString();
            text(m["content"].toString(), d);
            if (o["done"].toBool()) {
                d.done = true;
                d.stopReason = o["done_reason"].toString();
                d.inTokens = intOr(o["prompt_eval_count"], -1);
                d.outTokens = intOr(o["eval_count"], -1);
            }
            break;
        }
        case Wire::Claude: {
            const QString type = o["type"].toString();
            if (type == "content_block_delta") {
                const QJsonObject delta = o["delta"].toObject();
                const QString dt = delta["type"].toString();
                if (dt == "text_delta") text(delta["text"].toString(), d);
                else if (dt == "thinking_delta") d.reasoning = delta["thinking"].toString();
                // signature_delta, input_json_delta: nothing to show
            } else if (type == "message_start") {
                d.inTokens = intOr(o["message"].toObject()["usage"].toObject()["input_tokens"], -1);
            } else if (type == "message_delta") {
                const QJsonObject u = o["usage"].toObject();
                d.outTokens = intOr(u["output_tokens"], -1);  // cumulative
                if (u["input_tokens"].isDouble()) d.inTokens = u["input_tokens"].toInt();
                d.stopReason = o["delta"].toObject()["stop_reason"].toString();
            } else if (type == "message_stop") {
                d.done = true;
            } else {
                return;  // ping, content_block_start/stop, and any new event types
            }
            break;
        }
    }
    if (d.text.isEmpty() && d.reasoning.isEmpty() && !d.done && d.stopReason.isEmpty() && d.inTokens < 0 && d.outTokens < 0) return;
    out.push_back(d);
}

QString hostOf(const QString& base) { return QUrl(base.trimmed()).host().toLower(); }

bool isLocal(const QString& base) {
    const QString host = hostOf(base);
    if (host.isEmpty()) return false;
    if (host == "localhost" || host.endsWith(".local") || host.endsWith(".lan") || host.endsWith(".home.arpa") || !host.contains('.'))
        return true;  // "ai", "gpu-box": a name on your own network
    const QHostAddress a(host);
    if (a.isNull()) return false;
    if (a.isLoopback() || a.isLinkLocal()) return true;
    return a.isInSubnet(QHostAddress("10.0.0.0"), 8) || a.isInSubnet(QHostAddress("172.16.0.0"), 12) ||
           a.isInSubnet(QHostAddress("192.168.0.0"), 16) || a.isInSubnet(QHostAddress("100.64.0.0"), 10) ||  // CGNAT/Tailscale
           a.isInSubnet(QHostAddress("fc00::"), 7);
}

}  // namespace eqb::ui::llm
