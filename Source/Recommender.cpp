#include "Recommender.h"
#include <juce_events/juce_events.h>

namespace chordeley
{
    static juce::String jp (const char* text) { return juce::String (juce::CharPointer_UTF8 (text)); }

    const std::vector<RecommendModel>& recommendModels()
    {
        // アプリの画面（static/index.html の Model）と同じ並び・同じ既定
        static const std::vector<RecommendModel> list {
            { "pitch12_full_v1_epoch2",             "Pitch12 full epoch2" },
            { "replacement_rerank_v0",              "Replacement rerank" },
            { "masked_label_pitch_v1",              "Masked Label+Pitch" },
            { "masked_pitch_only_v1",               "Masked Pitch-only" },
            { "pitchclass2vec_transformer_v1",      "Pitchclass2vec Transformer" },
            { "pitchclass2vec_bilstm_attention_v1", "Pitchclass2vec BiLSTM+Attention" },
            { "context_bigram_baseline",            "Context count" },
            { "next_chord_gpt2_label",              "Next-chord GPT-2" },
            { "pitch_neighbor_baseline",            "Pitch neighbor" },
        };
        return list;
    }

    //==========================================================================
    static const char* thirdNames[]   { "maj", "min", "sus2", "sus4", "no3d" };
    static const char* fifthNames[]   { "perfect", "dim", "aug" };
    static const char* seventhNames[] { "none", "min7", "maj7" };

    juce::var chordToAppVar (const Chord& chord)
    {
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("root", chord.isBlank() ? juce::String() : rootNames()[chord.root]);
        obj->setProperty ("third", thirdNames[(int) chord.third]);
        obj->setProperty ("fifth", fifthNames[(int) chord.fifth]);
        obj->setProperty ("seventh", seventhNames[(int) chord.seventh]);
        juce::Array<juce::var> tensions;
        for (int t = 0; t < numTensions; ++t)
            if (chord.hasTension ((Tension) t))
                tensions.add (tensionNames()[t]);
        obj->setProperty ("tensions", tensions);
        return juce::var (obj);
    }

    static int indexOf (const char* const* names, int count, const juce::String& value)
    {
        for (int i = 0; i < count; ++i)
            if (value == names[i])
                return i;
        return -1;
    }

    bool chordFromParts (const juce::var& parts, Chord& out)
    {
        if (! parts.isObject())
            return false;
        const auto rootVar = parts.getProperty ("root_pc", {});
        if (! (rootVar.isInt() || rootVar.isInt64() || rootVar.isDouble()))
            return false;

        Chord c;
        c.root = (int) rootVar;
        const int third = indexOf (thirdNames, 5, parts.getProperty ("third", "maj").toString());
        const int fifth = indexOf (fifthNames, 3, parts.getProperty ("fifth", "perfect").toString());
        const int seventh = indexOf (seventhNames, 3, parts.getProperty ("seventh", "none").toString());
        if (c.root < 0 || c.root > 11 || third < 0 || fifth < 0 || seventh < 0)
            return false;
        c.third = (Third) third;
        c.fifth = (Fifth) fifth;
        c.seventh = (Seventh) seventh;

        if (auto* list = parts.getProperty ("tensions", {}).getArray())
        {
            for (auto& t : *list)
            {
                const int bit = tensionNames().indexOf (t.toString());
                if (bit < 0)
                    return false;   // VST で扱えないテンション
                c.tensions |= 1 << bit;
            }
        }
        out = c;
        return true;
    }

    juce::String buildRecommendRequest (const std::vector<Chord>& chords, int selectedIndex, const RecommendSettings& s)
    {
        auto* obj = new juce::DynamicObject();
        juce::Array<juce::var> list;
        for (auto& c : chords)
            list.add (chordToAppVar (c));
        obj->setProperty ("chords", list);
        obj->setProperty ("selected_index", selectedIndex);
        obj->setProperty ("top_k", juce::jlimit (1, 100, s.topK));
        obj->setProperty ("model_id", s.modelId);
        obj->setProperty ("gamma", juce::jlimit (0.0, 1.0, s.adventure));
        obj->setProperty ("min_frequency", 0);
        obj->setProperty ("root_filter", juce::var());
        return juce::JSON::toString (juce::var (obj), true);
    }

    RecommendResult parseRecommendResponse (const juce::String& json)
    {
        RecommendResult result;
        const auto parsed = juce::JSON::parse (json);
        auto* list = parsed.getProperty ("recommendations", {}).getArray();
        if (list == nullptr)
        {
            result.error = jp ("アプリの返事を読めませんでした（アプリを最新にしてください）");
            return result;
        }

        int index = 0;
        for (auto& item : *list)
        {
            ++index;
            Recommendation r;
            r.label = item.getProperty ("chord", {}).toString();
            r.probability = (double) item.getProperty ("probability", 0.0);
            const auto rank = item.getProperty ("original_rank", {});
            r.rank = rank.isVoid() || (int) rank <= 0 ? index : (int) rank;
            r.usable = chordFromParts (item.getProperty ("parts", {}), r.chord);
            if (r.usable)
                r.label = chordLabel (r.chord);   // VST と同じ書き方（例：Am7、Cadd9）
            result.items.push_back (r);
        }
        return result;
    }

    int rerollEndRank (double adventure)
    {
        return (int) std::round (10.0 + juce::jlimit (0.0, 1.0, adventure) * 90.0);
    }

    //==========================================================================
    // 返事の本文を取り出す（Content-Length と chunked の両方に対応）
    static juce::String bodyOf (const juce::MemoryBlock& raw, int& status, juce::String& error)
    {
        const std::string text ((const char*) raw.getData(), raw.getSize());
        const auto split = text.find ("\r\n\r\n");
        if (split == std::string::npos || text.rfind ("HTTP/", 0) != 0)
        {
            error = jp ("アプリの返事を読めませんでした");
            return {};
        }

        const auto head = juce::String::fromUTF8 (text.data(), (int) split);
        status = head.fromFirstOccurrenceOf (" ", false, false).getIntValue();
        std::string body = text.substr (split + 4);

        if (head.toLowerCase().contains ("transfer-encoding: chunked"))
        {
            // 「大きさ（16進）\r\n 中身 \r\n」の繰り返し。大きさ 0 で終わり
            std::string joined;
            size_t pos = 0;
            while (pos < body.size())
            {
                const auto lineEnd = body.find ("\r\n", pos);
                if (lineEnd == std::string::npos)
                    break;
                const auto size = (size_t) juce::String (body.substr (pos, lineEnd - pos)).getHexValue32();
                if (size == 0)
                    break;
                joined += body.substr (lineEnd + 2, size);
                pos = lineEnd + 2 + size + 2;
            }
            body = joined;
        }
        return juce::String::fromUTF8 (body.data(), (int) body.size());
    }

    HttpReply httpPostJson (const juce::String& host, int port, const juce::String& path, const juce::String& body,
                            int timeoutMs, const std::function<bool()>& shouldStop)
    {
        HttpReply reply;
        juce::StreamingSocket socket;
        if (! socket.connect (host, port, juce::jmin (timeoutMs, 1500)))
        {
            reply.error = jp ("アプリが起動していません（起動すると候補が出ます）");
            return reply;
        }

        const std::string payload = body.toStdString();
        const std::string head = ("POST " + path + " HTTP/1.1\r\n"
                                  "Host: " + host + ":" + juce::String (port) + "\r\n"
                                  "Content-Type: application/json\r\n"
                                  "Content-Length: " + juce::String ((int) payload.size()) + "\r\n"
                                  "Connection: close\r\n\r\n").toStdString();
        const std::string all = head + payload;
        for (size_t sent = 0; sent < all.size();)
        {
            const int n = socket.write (all.data() + sent, (int) (all.size() - sent));
            if (n <= 0)
            {
                reply.error = jp ("アプリへ送れませんでした");
                return reply;
            }
            sent += (size_t) n;
        }

        juce::MemoryBlock raw;
        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
        char buffer[4096];
        for (;;)
        {
            if (shouldStop && shouldStop())
                return reply;   // 取りやめ（error も空のまま）

            const int ready = socket.waitUntilReady (true, 100);
            if (ready < 0)
                break;
            if (ready == 0)
            {
                if (juce::Time::getMillisecondCounter() > deadline)
                {
                    reply.error = jp ("アプリから返事がありません（時間切れ）");
                    return reply;
                }
                continue;
            }
            const int n = socket.read (buffer, (int) sizeof (buffer), false);
            if (n <= 0)
                break;   // 相手が閉じた＝返事が全部届いた
            raw.append (buffer, (size_t) n);
        }

        reply.body = bodyOf (raw, reply.status, reply.error);
        return reply;
    }

    //==========================================================================
    RecommendClient::RecommendClient()
        : juce::Thread ("Chordeley recommend"), alive (std::make_shared<std::atomic<bool>> (true))
    {
        startThread (juce::Thread::Priority::low);
    }

    RecommendClient::~RecommendClient()
    {
        alive->store (false);
        signalThreadShouldExit();
        notify();
        stopThread (4000);
    }

    int RecommendClient::request (const juce::String& body)
    {
        const juce::ScopedLock sl (lock);
        pendingBody = body;
        pendingId = ++nextId;
        hasPending = true;
        notify();
        return pendingId;
    }

    void RecommendClient::run()
    {
        while (! threadShouldExit())
        {
            juce::String body;
            int id = 0;
            {
                const juce::ScopedLock sl (lock);
                if (hasPending)
                {
                    body = pendingBody;
                    id = pendingId;
                    hasPending = false;
                }
            }
            if (id == 0)
            {
                wait (-1);
                continue;
            }

            auto newer = [this]
            {
                const juce::ScopedLock sl (lock);
                return hasPending;
            };
            const auto reply = httpPostJson (host, port, "/recommend", body, timeoutMs,
                                             [this, newer] { return threadShouldExit() || newer(); });
            if (threadShouldExit() || newer())
                continue;   // 新しい依頼がある：この結果は捨てる

            RecommendResult result;
            if (reply.error.isNotEmpty())
                result.error = reply.error;
            else if (reply.status != 200)
                result.error = jp ("推薦に失敗しました（アプリの返事 ") + juce::String (reply.status) + jp ("）");
            else
                result = parseRecommendResponse (reply.body);

            auto deliver = [flag = alive, this, id, result]
            {
                if (flag->load() && onResult)
                    onResult (id, result);
            };
            if (post)
                post (deliver);
            else
                juce::MessageManager::callAsync (deliver);
        }
    }
}
