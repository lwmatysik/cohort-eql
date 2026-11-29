#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "check.h"
#include "ui/LlmWire.h"

using namespace eqb::ui::llm;

namespace {

// Feed `bytes` in awkward pieces (every boundary lands mid-line somewhere) and fold the deltas.
struct Folded {
    QString text, reasoning, stop, error;
    int in = -1, out = -1;
    bool done = false;
};
Folded run(Wire w, const QByteArray& bytes, int piece = 7) {
    StreamParser p(w);
    Folded f;
    auto take = [&](const std::vector<Delta>& ds) {
        for (const Delta& d : ds) {
            f.text += d.text;
            f.reasoning += d.reasoning;
            if (!d.stopReason.isEmpty()) f.stop = d.stopReason;
            if (!d.error.isEmpty()) f.error = d.error;
            if (d.inTokens >= 0) f.in = d.inTokens;
            if (d.outTokens >= 0) f.out = d.outTokens;
            f.done |= d.done;
        }
    };
    for (qsizetype i = 0; i < bytes.size(); i += piece) take(p.feed(bytes.mid(i, piece)));
    take(p.finish());
    return f;
}

QString header(const HttpCall& c, const QByteArray& name) {
    for (const auto& [k, v] : c.headers)
        if (k.compare(name, Qt::CaseInsensitive) == 0) return QString::fromUtf8(v);
    return {};
}

Request request(Wire w, const QString& base) {
    Request r;
    r.wire = w;
    r.base = base;
    r.model = "m";
    r.key = "k3y";
    r.system = "SYS";
    r.messages = {{"user", "hi"}, {"assistant", "hello"}, {"user", "where is guk"}};
    r.maxTokens = 1000;
    r.contextTokens = 8192;
    return r;
}

}  // namespace

TEST(llm_claude_request_follows_the_messages_api) {
    const HttpCall c = chatCall(request(Wire::Claude, "https://api.anthropic.com/"));
    CHECK_EQ(c.url.toStdString(), "https://api.anthropic.com/v1/messages");
    CHECK_EQ(header(c, "x-api-key").toStdString(), "k3y");
    CHECK_EQ(header(c, "anthropic-version").toStdString(), "2026-10-21");
    const QJsonObject o = QJsonDocument::fromJson(c.body).object();
    CHECK_EQ(o["system"].toString().toStdString(), "SYS");  // top level, not a message
    CHECK_EQ(o["max_tokens"].toInt(), 1000);
    CHECK(o["stream"].toBool());
    CHECK(!o.contains("temperature"));  // rejected by API version 2026-10-21
    CHECK_EQ(o["messages"].toArray().size(), 3);
    CHECK_EQ(o["messages"].toArray()[0].toObject()["role"].toString().toStdString(), "user");
}

TEST(llm_openai_requests_fit_the_server) {
    // OpenAI itself: max_completion_tokens, usage in the stream.
    HttpCall c = chatCall(request(Wire::OpenAI, "https://api.openai.com/v1"));
    CHECK_EQ(c.url.toStdString(), "https://api.openai.com/v1/chat/completions");
    CHECK_EQ(header(c, "Authorization").toStdString(), "Bearer k3y");
    QJsonObject o = QJsonDocument::fromJson(c.body).object();
    CHECK_EQ(o["max_completion_tokens"].toInt(), 1000);
    CHECK(!o.contains("max_tokens"));
    CHECK(o["stream_options"].toObject()["include_usage"].toBool());
    CHECK_EQ(o["messages"].toArray()[0].toObject()["role"].toString().toStdString(), "system");
    CHECK_EQ(o["messages"].toArray().size(), 4);
    // A compatible server (llama.cpp): plain max_tokens, no extras it may not know.
    Request r = request(Wire::OpenAI, "http://homelab:8080/v1");
    r.key.clear();
    c = chatCall(r);
    o = QJsonDocument::fromJson(c.body).object();
    CHECK_EQ(o["max_tokens"].toInt(), 1000);
    CHECK(!o.contains("stream_options"));
    CHECK(header(c, "Authorization").isEmpty());
    // Thinking off: a local server gets its template switch, OpenAI itself gets nothing it doesn't know.
    r.think = false;
    o = QJsonDocument::fromJson(chatCall(r).body).object();
    CHECK(!o["chat_template_kwargs"].toObject()["enable_thinking"].toBool(true));
    Request cloud = request(Wire::OpenAI, "https://api.openai.com/v1");
    cloud.think = false;
    CHECK(!QJsonDocument::fromJson(chatCall(cloud).body).object().contains("chat_template_kwargs"));
    Request ol = request(Wire::Ollama, "http://homelab:11434");
    ol.think = false;
    CHECK(QJsonDocument::fromJson(chatCall(ol).body).object()["think"].isBool());
    CHECK(!QJsonDocument::fromJson(chatCall(request(Wire::Ollama, "http://homelab:11434")).body).object().contains("think"));
    // Ollama: its own endpoint, and a context window big enough for the notes.
    c = chatCall(request(Wire::Ollama, "http://homelab:11434"));
    CHECK_EQ(c.url.toStdString(), "http://homelab:11434/api/chat");
    o = QJsonDocument::fromJson(c.body).object();
    CHECK_EQ(o["options"].toObject()["num_ctx"].toInt(), 8192);
    CHECK_EQ(o["options"].toObject()["num_predict"].toInt(), 1000);
}

TEST(llm_parses_a_llamacpp_openai_stream) {
    // As llama-server streams a reasoning model: reasoning_content, then content, then timings.
    const QByteArray s =
        "data: {\"choices\":[{\"finish_reason\":null,\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":null}}]}\n\n"
        "data: {\"choices\":[{\"finish_reason\":null,\"index\":0,\"delta\":{\"reasoning_content\":\"The user\"}}]}\n\n"
        "data: {\"choices\":[{\"finish_reason\":null,\"index\":0,\"delta\":{\"reasoning_content\":\" wants hi.\"}}]}\n\n"
        "data: {\"choices\":[{\"finish_reason\":null,\"index\":0,\"delta\":{\"content\":\"Hi there\"}}]}\n\n"
        "data: {\"choices\":[{\"finish_reason\":null,\"index\":0,\"delta\":{\"content\":\" friend.\"}}]}\n\n"
        "data: {\"choices\":[{\"finish_reason\":\"stop\",\"index\":0,\"delta\":{}}],\"timings\":{\"prompt_n\":62,\"predicted_n\":100}}\n\n"
        "data: [DONE]\n\n";
    const Folded f = run(Wire::OpenAI, s);
    CHECK_EQ(f.reasoning.toStdString(), "The user wants hi.");
    CHECK_EQ(f.text.toStdString(), "Hi there friend.");
    CHECK_EQ(f.in, 62);
    CHECK_EQ(f.out, 100);
    CHECK_EQ(f.stop.toStdString(), "stop");
    CHECK(f.done);
    // OpenAI's own usage chunk, CRLF line ends.
    const QByteArray u = "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":11,\"completion_tokens\":5}}\r\n\r\ndata: [DONE]\r\n";
    const Folded g = run(Wire::OpenAI, u, 3);
    CHECK_EQ(g.in, 11);
    CHECK_EQ(g.out, 5);
}

TEST(llm_parses_an_ollama_stream) {
    const QByteArray s =
        "{\"model\": \"qwen3.8:27b\", \"message\": {\"role\": \"assistant\", \"content\": \"\", \"thinking\": \"The\"}, \"done\": false}\n"
        "{\"model\": \"qwen3.8:27b\", \"message\": {\"role\": \"assistant\", \"content\": \"\", \"thinking\": \" user\"}, \"done\": false}\n"
        "{\"model\": \"qwen3.8:27b\", \"message\": {\"role\": \"assistant\", \"content\": \"Hi\"}, \"done\": false}\n"
        "{\"model\": \"qwen3.8:27b\", \"message\": {\"role\": \"assistant\", \"content\": \" there\"}, \"done\": false}\n"
        "{\"model\": \"qwen3.8:27b\", \"message\": {\"role\": \"assistant\", \"content\": \"\"}, \"done\": true, \"done_reason\": \"length\", "
        "\"prompt_eval_count\": 62, \"eval_count\": 94}";  // no final newline: finish() flushes it
    const Folded f = run(Wire::Ollama, s, 11);
    CHECK_EQ(f.reasoning.toStdString(), "The user");
    CHECK_EQ(f.text.toStdString(), "Hi there");
    CHECK_EQ(f.in, 62);
    CHECK_EQ(f.out, 94);
    CHECK_EQ(f.stop.toStdString(), "length");
    CHECK(f.done);
    CHECK_EQ(run(Wire::Ollama, "{\"error\":\"model 'x' not found\"}\n").error.toStdString(), "model 'x' not found");
}

TEST(llm_parses_a_claude_stream) {
    const QByteArray s =
        "event: message_start\n"
        "data: {\"type\": \"message_start\", \"message\": {\"id\": \"msg_1\", \"type\": \"message\", \"role\": \"assistant\", "
        "\"content\": [], \"model\": \"claude-sonnet-5-5\", \"usage\": {\"input_tokens\": 25, \"output_tokens\": 1}}}\n\n"
        "event: content_block_start\n"
        "data: {\"type\": \"content_block_start\", \"index\": 0, \"content_block\": {\"type\": \"thinking\", \"thinking\": \"\"}}\n\n"
        "event: content_block_delta\n"
        "data: {\"type\": \"content_block_delta\", \"index\": 0, \"delta\": {\"type\": \"thinking_delta\", \"thinking\": \"Guk is...\"}}\n\n"
        "event: content_block_delta\n"
        "data: {\"type\": \"content_block_delta\", \"index\": 0, \"delta\": {\"type\": \"signature_delta\", \"signature\": \"EqQB\"}}\n\n"
        "event: ping\n"
        "data: {\"type\": \"ping\"}\n\n"
        "event: content_block_delta\n"
        "data: {\"type\": \"content_block_delta\", \"index\": 1, \"delta\": {\"type\": \"text_delta\", \"text\": \"Hello\"}}\n\n"
        "event: content_block_delta\n"
        "data: {\"type\": \"content_block_delta\", \"index\": 1, \"delta\": {\"type\": \"text_delta\", \"text\": \"!\"}}\n\n"
        "event: some_future_event\n"
        "data: {\"type\": \"some_future_event\", \"x\": 1}\n\n"
        "event: message_delta\n"
        "data: {\"type\": \"message_delta\", \"delta\": {\"stop_reason\": \"end_turn\", \"stop_sequence\":null}, \"usage\": {\"output_tokens\": 15}}\n\n"
        "event: message_stop\n"
        "data: {\"type\": \"message_stop\"}\n\n";
    const Folded f = run(Wire::Claude, s, 13);
    CHECK_EQ(f.reasoning.toStdString(), "Guk is...");
    CHECK_EQ(f.text.toStdString(), "Hello!");
    CHECK_EQ(f.in, 25);
    CHECK_EQ(f.out, 15);
    CHECK_EQ(f.stop.toStdString(), "end_turn");
    CHECK(f.done);
    const QByteArray err = "event: error\ndata: {\"type\": \"error\", \"error\": {\"type\": \"overloaded_error\", \"message\": \"Overloaded\"}}\n\n";
    CHECK_EQ(run(Wire::Claude, err).error.toStdString(), "Overloaded");
}

TEST(llm_inline_think_tags_become_reasoning) {
    // A server that leaves <think> in the content, with the tags split across chunks.
    QByteArray s;
    for (const char* piece : {"<thi", "nk>pondering", " more</th", "ink>\\n\\nThe answer", " is 42 < 50."})
        s += QByteArray("data: {\"choices\":[{\"delta\":{\"content\":\"") + piece + "\"}}]}\n\n";
    const Folded f = run(Wire::OpenAI, s, 5);
    CHECK_EQ(f.reasoning.toStdString(), "pondering more");
    CHECK_EQ(f.text.toStdString(), "\n\nThe answer is 42 < 50.");
}

TEST(llm_models_errors_and_locality) {
    CHECK_EQ(parseModels(Wire::Ollama, R"({"models":[{"name":"qwen3.8:27b"},{"name":"llama3.1:8b"}]})").join(",").toStdString(),
             "qwen3.8:27b,llama3.1:8b");
    CHECK_EQ(parseModels(Wire::OpenAI, R"({"object":"list","data":[{"id":"qwen3.8:27b"}]})").join(",").toStdString(), "qwen3.8:27b");
    CHECK_EQ(parseModels(Wire::Claude, R"({"data":[{"id":"claude-sonnet-5-5"},{"id":"claude-opus-5-5"}]})").size(), 2);
    CHECK_EQ(modelsCall(Wire::Claude, "https://api.anthropic.com", "k").url.toStdString(), "https://api.anthropic.com/v1/models?limit=100");

    CHECK_EQ(errorText(R"({"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key"}})").toStdString(),
             "authentication_error: invalid x-api-key");
    CHECK_EQ(errorText(R"({"error":{"message":"Incorrect API key provided","type":"invalid_request_error"}})").toStdString(),
             "invalid_request_error: Incorrect API key provided");
    CHECK_EQ(errorText(R"({"error":"model not found"})").toStdString(), "model not found");
    CHECK_EQ(errorText(R"({"detail":"Not Found"})").toStdString(), "Not Found");

    CHECK(isLocal("http://localhost:11434"));
    CHECK(isLocal("http://homelab:8080/v1"));  // a bare name on your network
    CHECK(isLocal("http://192.168.1.20:1234/v1"));
    CHECK(isLocal("http://10.1.1.13:8080"));
    CHECK(!isLocal("https://api.anthropic.com"));
    CHECK(!isLocal("https://api.openai.com/v1"));
    CHECK(!isLocal("http://8.8.8.8:8080"));
    CHECK_EQ(hostOf("https://api.llama.com/compat/v1").toStdString(), "api.llama.com");
}
