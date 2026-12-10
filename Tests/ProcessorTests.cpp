/*
  プラグイン本体の動作確認（DAWの再生を真似して、出てくるMIDIを調べる）
  ビルド：cmake -DCHORDELEY_BUILD_TESTS=ON …  → ChordeleyTests を実行
*/
#include "../Source/PluginProcessor.h"
#include "../Source/MidiExport.h"
#include "../Source/PluginEditor.h"
#include "../Source/StudioOneLink.h"
#include "../Source/Recommender.h"
#include <iostream>

using namespace chordeley;

namespace
{
    struct FakePlayHead : juce::AudioPlayHead
    {
        juce::AudioPlayHead::PositionInfo info;
        juce::Optional<PositionInfo> getPosition() const override { return info; }
    };

    int failures = 0;
    void check (bool ok, const juce::String& what)
    {
        std::cout << (ok ? "  OK   " : "  FAIL ") << what << std::endl;
        if (! ok) ++failures;
    }

    Chord chord (int root, Third third = Third::maj, Seventh seventh = Seventh::none)
    {
        Chord c; c.root = root; c.third = third; c.seventh = seventh; return c;
    }

    // 音域を C2〜B2 にした本体（これまでの確認と同じ高さ・48 からで比べるため。既定は C3〜B3）
    struct C2Processor : ChordeleyProcessor
    {
        C2Processor() { parameters.getParameter ("register")->setValueNotifyingHost (0.0f); }
    };

    struct Event { juce::int64 sample; bool on; int note; };

    // 再生を numBlocks ブロック分進め、出てきたMIDIを全体の位置付きで返す
    std::vector<Event> run (ChordeleyProcessor& p, FakePlayHead& head, double startPpq, int numBlocks,
                            double sampleRate, int blockSize, double bpm, bool playing = true)
    {
        std::vector<Event> events;
        juce::AudioBuffer<float> buffer (2, blockSize);
        const double samplesPerBeat = sampleRate * 60.0 / bpm;
        for (int b = 0; b < numBlocks; ++b)
        {
            const juce::int64 blockStart = (juce::int64) b * blockSize;
            head.info.setIsPlaying (playing);
            head.info.setBpm (bpm);
            head.info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
            head.info.setPpqPosition (startPpq + (double) blockStart / samplesPerBeat);
            juce::MidiBuffer midi;
            p.processBlock (buffer, midi);
            for (const auto m : midi)
            {
                auto msg = m.getMessage();
                if (msg.isNoteOn()) events.push_back ({ blockStart + m.samplePosition, true, msg.getNoteNumber() });
                else if (msg.isNoteOff()) events.push_back ({ blockStart + m.samplePosition, false, msg.getNoteNumber() });
            }
        }
        return events;
    }

    std::vector<int> notesOnAt (const std::vector<Event>& events, juce::int64 sample)
    {
        std::vector<int> out;
        for (auto& e : events) if (e.on && e.sample == sample) out.push_back (e.note);
        std::sort (out.begin(), out.end());
        return out;
    }

    // 推薦の確認用：Chordeley アプリの代わりに、決まった返事を返す小さなサーバー
    struct FakeApp : juce::Thread
    {
        juce::StreamingSocket listener;
        std::string response;          // 返す内容（HTTP の返事まるごと）
        juce::String lastRequest;      // 受け取った依頼（本文）
        std::atomic<int> served { 0 };
        int delayMs = 0;
        juce::CriticalSection lock;

        FakeApp() : juce::Thread ("fake app")
        {
            listener.createListener (0, "127.0.0.1");
            startThread();
        }
        ~FakeApp() override { signalThreadShouldExit(); listener.close(); stopThread (3000); }
        int port() const { return listener.getBoundPort(); }

        static std::string ok (const std::string& body, bool chunked = false)
        {
            if (! chunked)
                return "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                       + std::to_string (body.size()) + "\r\n\r\n" + body;
            // 2つに分けて送る（大きさは16進のバイト数）
            const auto half = body.size() / 2;
            auto hex = [] (size_t n) { return juce::String::toHexString ((int) n).toStdString(); };
            return "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                   + hex (half) + "\r\n" + body.substr (0, half) + "\r\n"
                   + hex (body.size() - half) + "\r\n" + body.substr (half) + "\r\n0\r\n\r\n";
        }

        void run() override
        {
            while (! threadShouldExit())
            {
                if (listener.waitUntilReady (true, 50) <= 0)
                    continue;
                std::unique_ptr<juce::StreamingSocket> client (listener.waitForNextConnection());
                if (client == nullptr)
                    continue;
                std::string got;
                char buf[4096];
                for (int guard = 0; guard < 200; ++guard)
                {
                    if (client->waitUntilReady (true, 50) <= 0) continue;
                    const int n = client->read (buf, (int) sizeof buf, false);
                    if (n <= 0) break;
                    got.append (buf, (size_t) n);
                    const auto split = got.find ("\r\n\r\n");
                    if (split != std::string::npos)
                    {
                        const auto lenAt = got.find ("Content-Length: ");
                        const size_t len = lenAt == std::string::npos ? 0 : (size_t) std::atoi (got.c_str() + lenAt + 16);
                        if (got.size() >= split + 4 + len) break;
                    }
                }
                {
                    const juce::ScopedLock sl (lock);
                    lastRequest = juce::String::fromUTF8 (got.data(), (int) got.size()).fromFirstOccurrenceOf ("\r\n\r\n", false, false);
                }
                if (delayMs > 0) juce::Thread::sleep (delayMs);
                client->write (response.data(), (int) response.size());
                client->close();
                ++served;
            }
        }
    };

    juce::String str (const std::vector<int>& v)
    {
        juce::StringArray s; for (auto n : v) s.add (juce::String (n)); return "[" + s.joinIntoString (",") + "]";
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;

    // 画面の確認用：ChordeleyTests --snapshot 出力.png
    if (argc >= 3 && juce::String (argv[1]) == "--snapshot")
    {
        ChordeleyProcessor p;
        p.setTitle (juce::String (juce::CharPointer_UTF8 ("サビ進行")));
        if (argc >= 4 && juce::String (argv[3]) == "rhythm")   // リズム入力の画面
        {
            p.parameters.getParameter ("length")->setValueNotifyingHost (p.parameters.getParameterRange ("length").convertTo0to1 (5));
            p.setRhythmStartBeat (8.0);
        }
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
        juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]));
        out.deleteFile();
        juce::FileOutputStream stream (out);
        juce::PNGImageFormat().writeImageToStream (image, stream);
        std::cout << "snapshot " << out.getFullPathName() << std::endl;
        return 0;
    }

    std::cout << "1. chordToNotes (midi_export.py と同じ音)" << std::endl;
    check (chordToNotes (chord (0)) == std::vector<int> { 48, 52, 55 }, "C -> 48,52,55");
    check (chordToNotes (chord (7, Third::maj, Seventh::min7)) == std::vector<int> { 55, 59, 62, 65 }, "G7 -> 55,59,62,65");
    {
        Chord d = chord (2, Third::maj, Seventh::min7); d.toggleTension (t9); d.toggleTension (t13);
        check (chordToNotes (d) == std::vector<int> { 50, 54, 57, 60, 64, 71 }, "D7(9,13) -> 50,54,57,60,64,71");
        check (chordLabel (d) == "D7(9,13)", "label D7(9,13): " + chordLabel (d));
    }
    {
        Chord h = chord (11, Third::min, Seventh::min7); h.fifth = Fifth::dim;
        check (chordLabel (h) == "Bm7b5", "label Bm7b5: " + chordLabel (h));
    }

    const double sr = 48000.0, bpm = 120.0;
    const int block = 512;
    const juce::int64 bar = (juce::int64) (sr * 2.0);   // 120BPM・4/4 の1小節 = 2秒

    std::cout << "2. 1小節ずつ再生（C, G, Am, 空, F）" << std::endl;
    {
        C2Processor p;
        FakePlayHead head;
        p.setPlayHead (&head);
        p.setRateAndBufferSizeDetails (sr, block);
        p.prepareToPlay (sr, block);
        p.setProgression ({ chord (0), chord (7), chord (9, Third::min), Chord(), chord (5) });

        auto ev = run (p, head, 0.0, (int) (bar * 6 / block) + 1, sr, block, bpm);
        check (notesOnAt (ev, 0) == std::vector<int> { 48, 52, 55 }, juce::String (juce::CharPointer_UTF8 ("1小節目の頭で C: ")) + str (notesOnAt (ev, 0)));
        check (notesOnAt (ev, bar) == std::vector<int> { 55, 59, 62 }, juce::String (juce::CharPointer_UTF8 ("2小節目の頭で G: ")) + str (notesOnAt (ev, bar)));
        check (notesOnAt (ev, bar * 2) == std::vector<int> { 57, 60, 64 }, juce::String (juce::CharPointer_UTF8 ("3小節目の頭で Am: ")) + str (notesOnAt (ev, bar * 2)));
        check (notesOnAt (ev, bar * 3).empty(), juce::String (juce::CharPointer_UTF8 ("4小節目は休符")));
        check (notesOnAt (ev, bar * 4) == std::vector<int> { 53, 57, 60 }, juce::String (juce::CharPointer_UTF8 ("5小節目の頭で F: ")) + str (notesOnAt (ev, bar * 4)));

        int ons = 0, offs = 0; juce::int64 lastOff = 0;
        for (auto& e : ev) { if (e.on) ++ons; else { ++offs; lastOff = e.sample; } }
        check (ons == offs, juce::String (juce::CharPointer_UTF8 ("鳴らした数と止めた数が同じ (")) + juce::String (ons) + "/" + juce::String (offs) + ")");
        check (lastOff == bar * 5, juce::String (juce::CharPointer_UTF8 ("最後の音は6小節目の頭で止まる（繰り返さない）")));
    }

    std::cout << "3. 1/4小節ずつ・開始小節3" << std::endl;
    {
        C2Processor p;
        FakePlayHead head;
        p.setPlayHead (&head);
        p.setRateAndBufferSizeDetails (sr, block);
        p.prepareToPlay (sr, block);
        p.parameters.getParameter ("length")->setValueNotifyingHost (p.parameters.getParameterRange ("length").convertTo0to1 (0)); // 1/4
        p.parameters.getParameter ("startBar")->setValueNotifyingHost (p.parameters.getParameterRange ("startBar").convertTo0to1 (3));
        p.setProgression ({ chord (0), chord (7), chord (9, Third::min), chord (5), chord (2, Third::min) });

        auto ev = run (p, head, 0.0, (int) (bar * 5 / block) + 1, sr, block, bpm);
        check (notesOnAt (ev, 0).empty() && notesOnAt (ev, bar).empty(), juce::String (juce::CharPointer_UTF8 ("1・2小節目は鳴らない")));
        const juce::int64 q = bar / 4;
        check (notesOnAt (ev, bar * 2) == std::vector<int> { 48, 52, 55 }, juce::String (juce::CharPointer_UTF8 ("3小節目の頭で C")));
        check (notesOnAt (ev, bar * 2 + q) == std::vector<int> { 55, 59, 62 }, juce::String (juce::CharPointer_UTF8 ("1拍後に G")));
        check (notesOnAt (ev, bar * 2 + q * 4) == std::vector<int> { 50, 53, 57 }, juce::String (juce::CharPointer_UTF8 ("4小節目の頭で5つ目の Dm")));
        juce::int64 lastOff = 0; for (auto& e : ev) if (! e.on) lastOff = e.sample;
        check (lastOff == bar * 2 + q * 5, juce::String (juce::CharPointer_UTF8 ("5つ目の後（1と1/4小節分の後）で止まる")));
    }

    std::cout << "4. 再生中にコードを変えると、その場で鳴り直す" << std::endl;
    {
        C2Processor p;
        FakePlayHead head;
        p.setPlayHead (&head);
        p.setRateAndBufferSizeDetails (sr, block);
        p.prepareToPlay (sr, block);
        p.setProgression ({ chord (0), chord (7) });
        run (p, head, 0.0, 10, sr, block, bpm);                       // C が鳴っている
        p.setProgression ({ chord (0, Third::maj, Seventh::maj7), chord (7) }); // Cmaj7 に変える
        const double ppqAt10 = 10.0 * block / (sr * 60.0 / bpm);
        auto ev = run (p, head, ppqAt10, 1, sr, block, bpm);
        check (notesOnAt (ev, 0) == std::vector<int> { 48, 52, 55, 59 }, juce::String (juce::CharPointer_UTF8 ("Cmaj7 で鳴り直す: ")) + str (notesOnAt (ev, 0)));

        auto stopEv = run (p, head, ppqAt10, 1, sr, block, bpm, false);
        int offs = 0; for (auto& e : stopEv) if (! e.on) ++offs;
        check (offs == 4, juce::String (juce::CharPointer_UTF8 ("停止すると4音とも止まる")));
    }

    std::cout << "5. 状態の保存と読み込み（曲ファイルに残る）" << std::endl;
    {
        ChordeleyProcessor a, b;
        a.setProgression ({ chord (2, Third::min, Seventh::min7), Chord(), chord (7) });
        a.setTitle (juce::String (juce::CharPointer_UTF8 ("サビ進行")));
        juce::MemoryBlock data;
        a.getStateInformation (data);
        b.setStateInformation (data.getData(), (int) data.getSize());
        check (b.getProgression() == a.getProgression(), juce::String (juce::CharPointer_UTF8 ("コード進行が同じ")));
        check (b.getTitle() == a.getTitle(), juce::String (juce::CharPointer_UTF8 ("タイトルが同じ")));
    }

    std::cout << "6. MIDIファイル書き出し" << std::endl;
    {
        MidiExportSettings s;
        s.title = juce::String (juce::CharPointer_UTF8 ("カノン"));
        auto file = writeProgressionToTempFile ({ chord (0), chord (7), Chord(), chord (9, Third::min), Chord() }, s);
        check (file.existsAsFile(), juce::String (juce::CharPointer_UTF8 ("書き出せた: ")) + file.getFullPathName());
        std::cout << "MIDIFILE " << file.getFullPathName() << std::endl;
    }


    std::cout << "7. Studio One への書き込み依頼（request.json）" << std::endl;
    {
        auto u8 = [] (const char* t) { return juce::String (juce::CharPointer_UTF8 (t)); };

        LinkTiming t;   // 120BPM・4/4・1コード1小節・開始1小節目
        auto r = buildLinkRequest ({ chord (0), Chord(), chord (7), Chord(), Chord() }, t);
        check (r.startSeconds == 0.0 && r.endSeconds == 6.0, u8 ("範囲は0〜6秒（末尾の空白2つは書かない）: ")
                                                             + juce::String (r.startSeconds) + "-" + juce::String (r.endSeconds));
        check (r.notes.size() == 6, u8 ("ノートは C の3音 + G の3音 = 6: ") + juce::String ((int) r.notes.size()));
        check (r.notes[3].pitch == 55 && r.notes[3].beat == 8.0 && r.notes[3].length == 4.0, u8 ("G は8拍目から4拍（間の空白は休符）"));

        t.chordBars = 0.25; t.startBar = 3; t.bpm = 90.0;
        r = buildLinkRequest ({ chord (0), chord (7) }, t);
        check (std::abs (r.startSeconds - 8.0 * 60.0 / 90.0) < 1e-9 && r.notes[3].beat == 1.0 && r.notes[3].length == 1.0,
               u8 ("90BPM・1/4小節・3小節目から：開始 8拍 = 5.333秒、G は1拍目から1拍"));

        auto json = linkRequestToJson (r, "id1", u8 ("ピアノ"), { { 1.0, 2.0 } });
        auto parsed = juce::JSON::parse (json);
        check (! json.containsChar ('\n') && parsed.getProperty ("target", {}).toString() == u8 ("ピアノ")
               && parsed["notes"].size() == 6 && parsed["clear"][0][1] == juce::var (2.0),
               u8 ("1行のJSONで読み戻せる: ") + json.substring (0, 80));

        // Studio One の代わり：合図が来たら result.json を書く
        auto box = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("chordeley-link-test");
        box.deleteRecursively();
        StudioOneLink link;
        link.setMailbox (box);
        std::vector<Chord> source { chord (0), chord (7) };
        LinkTiming timing;
        link.readSource = [&] (std::vector<Chord>& c, LinkTiming& tm) { c = source; tm = timing; return true; };
        int rings = 0;
        bool studioOneAnswers = true;
        juce::var lastRequest;
        link.ringDoorbell = [&]
        {
            ++rings;
            lastRequest = juce::JSON::parse (box.getChildFile ("request.json").loadFileAsString());
            if (studioOneAnswers)
                box.getChildFile ("result.json").replaceWithText (
                    "{\"id\":\"" + lastRequest["id"].toString() + "\",\"ok\":true,\"track\":\"Piano\",\"added\":"
                    + juce::String (lastRequest["notes"].size()) + ",\"message\":\"\"}\n");
            return juce::String();
        };

        double now = 0.0;
        auto advance = [&] (double ms) { for (double e = 0; e < ms; e += 100.0) { now += 100.0; link.tick (now); } };

        link.setEnabled (true);
        advance (1000);
        check (rings == 0, u8 ("オンにしただけでは書かない（書き込み先が未定）"));
        link.useSelectedTrack();
        advance (200);
        check (rings == 1 && link.getState() == StudioOneLink::State::done && link.getTargetName() == "Piano",
               u8 ("「選択中のトラックへ」ですぐ書き、書き込み先が「Piano」に決まる: ") + link.getStatusText());
        check (lastRequest["target"].toString().isEmpty() && lastRequest["clear"].size() == 1,
               u8 ("1回目は「選択中のトラック」宛て、消すのは今回の範囲だけ"));

        advance (1000);
        check (rings == 1, u8 ("変わっていなければ送らない"));

        source.push_back (chord (9, Third::min));
        advance (200);
        check (rings == 1, u8 ("変更直後はまだ送らない（0.3秒待つ）"));
        advance (400);
        check (rings == 2 && lastRequest["target"].toString() == "Piano" && lastRequest["clear"].size() == 2
               && lastRequest["clear"][1][1] == juce::var (4.0),
               u8("コードを足すと送り直す：宛先 Piano、消す範囲は今回(0〜6秒)と前回(0〜4秒)"));

        // 保存→読み込みで、同じ内容を書き直さない
        auto saved = link.saveState();
        StudioOneLink reloaded;
        reloaded.setMailbox (box);
        reloaded.readSource = link.readSource;
        int reloadedRings = 0;
        reloaded.ringDoorbell = [&] { ++reloadedRings; return juce::String(); };
        reloaded.loadState (saved);
        for (int i = 0; i < 20; ++i) reloaded.tick (i * 100.0);
        check (reloaded.isEnabled() && reloaded.getTargetName() == "Piano" && reloadedRings == 0,
               u8 ("曲を開き直しても同じ内容なら書かない"));

        // Studio One が返事をしないとき
        studioOneAnswers = false;
        source.push_back (chord (5));
        advance (500 + 800 * 5);
        check (rings == 2 + StudioOneLink::maxRings && link.getState() == StudioOneLink::State::failed,
               u8 ("返事がなければ4回で諦めてエラー表示: ") + link.getStatusText());
        advance (2000);
        check (rings == 2 + StudioOneLink::maxRings, u8 ("失敗した内容は勝手に送り直さない"));
        studioOneAnswers = true;
        link.writeNow();
        advance (200);
        check (link.getState() == StudioOneLink::State::done, u8 ("「もう一度書く」で送り直せる"));

        link.useSelectedTrack();
        advance (100);
        check (lastRequest["target"].toString().isEmpty() && lastRequest["clear"].size() == 1,
               u8 ("「選択中のトラックへ」：宛先を空にし、前のトラックの範囲は消さない"));

        // プラグイン本体の保存にも残る
        ChordeleyProcessor a, b;
        a.setLinkEnabled (true);
        juce::MemoryBlock data;
        a.getStateInformation (data);
        b.setStateInformation (data.getData(), (int) data.getSize());
        check (b.isLinkEnabled(), u8 ("「Studio One に反映」のオン・オフが曲ファイルに残る"));

        // リズム入力：再生で覚えた位置が少し変わっただけでは書き直さない
        {
            StudioOneLink rl;
            rl.setMailbox (box);
            LinkTiming rt; rt.rhythm = true; rt.rhythmPitch = 12; rt.rhythmMap = { { 0.0, 0.5 }, { 1.0, 2.0 } };
            std::vector<Chord> rc { chord (0), chord (7) };
            rl.readSource = [&] (std::vector<Chord>& c, LinkTiming& tm) { c = rc; tm = rt; return true; };
            int rr = 0;
            juce::String source = "song";
            rl.ringDoorbell = [&]
            {
                ++rr;
                auto req = juce::JSON::parse (box.getChildFile ("request.json").loadFileAsString());
                box.getChildFile ("result.json").replaceWithText ("{\"id\":\"" + req["id"].toString()
                    + "\",\"ok\":true,\"track\":\"Piano\",\"added\":6,\"message\":\"\",\"range\":[0,1],\"rhythmSource\":\"" + source + "\"}\n");
                return juce::String();
            };
            double t = 0.0;
            auto run = [&] (double ms) { for (double e = 0; e < ms; e += 100.0) { t += 100.0; rl.tick (t); } };
            rl.setEnabled (true);
            rl.useSelectedTrack();
            run (200);
            rt.rhythmMap = { { 0.0, 0.25 }, { 1.0, 1.999 } };   // 再生して覚え直した（途中で止めた等）
            run (1000);
            check (rr == 1, u8 ("Studio One が C-1 を読めるときは、再生で覚えた位置が変わっても書き直さない"));
            rc[1] = chord (5);
            run (600);
            check (rr == 2, u8 ("コードを変えたときは書き直す"));

            source = "playback";   // Studio One が読めず、覚えた位置で書いたとき
            rl.writeNow();
            run (200);
            rt.rhythmMap = { { 0.0, 0.5 }, { 1.5, 2.0 } };
            run (600);
            check (rr == 4, u8 ("覚えた位置で書いていたときは、位置が変われば書き直す: ") + juce::String (rr));
        }

        // 変えたコードの場所だけ書き直す
        {
            const std::vector<std::vector<int>> before { { 48, 52, 55 }, { 43, 50, 59 }, { 45, 48, 52 }, { 41, 45, 48 } };
            auto after = before;
            after[3] = { 38, 41, 45 };
            check (changedChords (before, after) == std::vector<int> { 3 }, u8 ("4番目だけ違う → {3}"));
            check (changedChords (before, { before[0], before[1] }) == std::vector<int> { 2, 3 }, u8 ("後ろ2つを消した → {2, 3}"));
            check (changedChords (before, before).empty(), u8 ("同じなら空"));

            StudioOneLink pl;
            pl.setMailbox (box);
            std::vector<Chord> pc { chord (0), chord (7), chord (9, Third::min), chord (5) };
            LinkTiming pt;   // 120BPM・1コード1小節（2秒）
            pl.readSource = [&] (std::vector<Chord>& c, LinkTiming& tm) { c = pc; tm = pt; return true; };
            juce::var req, res;
            juce::String extra;
            pl.ringDoorbell = [&]
            {
                req = juce::JSON::parse (box.getChildFile ("request.json").loadFileAsString());
                box.getChildFile ("result.json").replaceWithText ("{\"id\":\"" + req["id"].toString()
                    + "\",\"ok\":true,\"track\":\"Piano\",\"added\":3,\"message\":\"\"" + extra + "}\n");
                return juce::String();
            };
            double t = 0.0;
            auto run = [&] (double ms) { for (double e = 0; e < ms; e += 100.0) { t += 100.0; pl.tick (t); } };
            pl.setEnabled (true);
            pl.useSelectedTrack();
            run (200);
            check (req["changed"].isVoid() && req["notes"][9]["chord"] == juce::var (3),
                   u8 ("1回目は全部書く（ノートには何番目のコードかが付く）"));

            pc[3] = chord (2, Third::min);   // F → Dm
            extra = ",\"partial\":[3]";
            run (600);
            check (req["changed"].size() == 1 && req["changed"][0] == juce::var (3) && req["slots"].size() == 1
                   && req["slots"][0][1] == juce::var (6.0) && req["slots"][0][2] == juce::var (8.0)
                   && req["clear"].size() == 2,
                   u8 ("F → Dm：4番目（6〜8秒）だけ書き直す依頼。全部書くときの消す範囲も一緒に送る: ") + juce::JSON::toString (req["slots"], true));
            check (pl.getStatusText().contains (juce::String::fromUTF8 ("4 番目のコードだけ")),
                   u8 ("画面に「4 番目のコードだけ」と出る: ") + pl.getStatusText());

            extra = {};
            pc.pop_back();   // 最後のコードを消す
            run (600);
            check (req["changed"].size() == 1 && req["changed"][0] == juce::var (3) && req["slots"][0][1] == juce::var (6.0),
                   u8 ("最後のコードを消すと、その場所（6〜8秒）だけ消す依頼"));

            pt.bpm = 100.0;   // テンポが変わると全部の位置が変わる
            run (600);
            check (req["changed"].isVoid(), u8 ("テンポを変えたら全部書き直す"));

            pc[0] = chord (2);
            pc[1] = chord (9);
            pc[2] = chord (4);
            run (600);
            check (req["changed"].isVoid(), u8 ("全部のコードが変わったら、場所ごとではなく全部書く"));

            pc[1] = chord (7);
            pl.writeNow();
            run (200);
            check (req["changed"].isVoid(), u8 ("「もう一度書く」は全部書き直す"));

            // 曲を開き直しても、前回書いた音を覚えている
            StudioOneLink pl2;
            pl2.setMailbox (box);
            pl2.readSource = pl.readSource;
            pl2.ringDoorbell = pl.ringDoorbell;
            pl2.loadState (pl.saveState());
            pc[2] = chord (5);
            for (int i = 0; i < 10; ++i) pl2.tick (i * 100.0);
            check (req["changed"].size() == 1 && req["changed"][0] == juce::var (2),
                   u8 ("曲を開き直した後も、変えた3番目だけ書き直す"));

            // リズム入力：前回のリズム音の位置と、多い方のコード数を送る
            StudioOneLink rl2;
            rl2.setMailbox (box);
            LinkTiming rt2; rt2.rhythm = true;
            std::vector<Chord> rc2 { chord (0), chord (7), chord (5) };
            rl2.readSource = [&] (std::vector<Chord>& c, LinkTiming& tm) { c = rc2; tm = rt2; return true; };
            rl2.ringDoorbell = pl.ringDoorbell;
            extra = ",\"range\":[0,3],\"rhythmSource\":\"song\",\"rhythm\":[[0,2],[2,4],[4,6]]";
            double t2 = 0.0;
            rl2.setEnabled (true);
            rl2.useSelectedTrack();
            for (int i = 0; i < 2; ++i) rl2.tick (t2 += 100.0);
            rc2[1] = chord (2, Third::min);
            for (int i = 0; i < 6; ++i) rl2.tick (t2 += 100.0);
            check (req["changed"].size() == 1 && req["changed"][0] == juce::var (1) && req["span"] == juce::var (3)
                   && req["writtenRhythm"].size() == 3 && req["writtenRhythm"][1][0] == juce::var (2.0) && req["slots"].isVoid(),
                   u8 ("リズム入力：2番目だけ。前回のリズム音の位置（Studio One が確かめる）を付ける"));
        }

        box.deleteRecursively();
    }


    std::cout << "8. よく使うコードと表記" << std::endl;
    {
        auto withPreset = [] (int root, const char* label)
        {
            Chord c; c.root = root;
            for (auto& p : presets()) if (juce::String (p.label) == label) applyPreset (c, p);
            return c;
        };
        check (chordLabel (withPreset (0, "6")) == "C6" && chordToNotes (withPreset (0, "6")) == std::vector<int> { 48, 52, 55, 69 }, "6 -> C6 (48,52,55,69)");
        check (chordLabel (withPreset (9, "m6")) == "Am6", "m6 -> Am6: " + chordLabel (withPreset (9, "m6")));
        check (chordLabel (withPreset (11, "dim7")) == "Bdim7", "dim7 -> Bdim7: " + chordLabel (withPreset (11, "dim7")));
        check (chordLabel (withPreset (0, "add9")) == "Cadd9", "add9 -> Cadd9: " + chordLabel (withPreset (0, "add9")));
        check (chordLabel (withPreset (7, "7sus4")) == "G7sus4", "7sus4 -> G7sus4: " + chordLabel (withPreset (7, "7sus4")));
        check (chordLabel (withPreset (4, "aug")) == "Eaug", "aug -> Eaug");
        Chord blank; applyPreset (blank, presets()[1]);
        check (chordLabel (blank) == "Cm", juce::String (juce::CharPointer_UTF8 ("空のセルに押すと C になる: ")) + chordLabel (blank));
    }

    std::cout << "9. リズム入力（C-1 のノートに合わせて鳴らす）" << std::endl;
    {
        auto u8 = [] (const char* t) { return juce::String (juce::CharPointer_UTF8 (t)); };
        const double spb = sr * 60.0 / bpm;   // 1拍のサンプル数
        // ご要望の例：C → G → C、C-1 が [0,0.5] [1,2] [3.5,4] 拍
        const std::vector<std::pair<double, double>> rhythmNotes { { 0.0, 0.5 }, { 1.0, 2.0 }, { 3.5, 4.0 } };

        auto play = [&] (ChordeleyProcessor& p, FakePlayHead& head, double fromBeat, int numBlocks)
        {
            std::vector<Event> events;
            juce::AudioBuffer<float> buffer (2, block);
            for (int b = 0; b < numBlocks; ++b)
            {
                const double blockBeat = fromBeat + (double) b * block / spb;
                const double blockEndBeat = blockBeat + block / spb;
                head.info.setIsPlaying (true);
                head.info.setBpm (bpm);
                head.info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
                head.info.setPpqPosition (blockBeat);
                juce::MidiBuffer midi;
                for (auto& r : rhythmNotes)
                {
                    if (r.first >= blockBeat && r.first < blockEndBeat)
                        midi.addEvent (juce::MidiMessage::noteOn (1, 12, (juce::uint8) 100), (int) std::round ((r.first - blockBeat) * spb));
                    if (r.second >= blockBeat && r.second < blockEndBeat)
                        midi.addEvent (juce::MidiMessage::noteOff (1, 12), (int) std::round ((r.second - blockBeat) * spb));
                }
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);   // リズム音以外は無視される
                p.processBlock (buffer, midi);
                for (const auto m : midi)
                {
                    auto msg = m.getMessage();
                    const auto at = (juce::int64) std::round (blockBeat * spb) + m.samplePosition;
                    if (msg.isNoteOn()) events.push_back ({ at, true, msg.getNoteNumber() });
                    else if (msg.isNoteOff()) events.push_back ({ at, false, msg.getNoteNumber() });
                }
            }
            return events;
        };
        auto offsAt = [] (const std::vector<Event>& ev, juce::int64 sample)
        {
            std::vector<int> out; for (auto& e : ev) if (! e.on && e.sample == sample) out.push_back (e.note);
            std::sort (out.begin(), out.end()); return out;
        };
        auto beat = [&] (double b) { return (juce::int64) std::round (b * spb); };

        auto setup = [&] (ChordeleyProcessor& p, FakePlayHead& head)
        {
            p.setPlayHead (&head);
            p.setRateAndBufferSizeDetails (sr, block);
            p.prepareToPlay (sr, block);
            p.parameters.getParameter ("length")->setValueNotifyingHost (p.parameters.getParameterRange ("length").convertTo0to1 (5));
            p.setProgression ({ chord (0), chord (7), chord (0) });
        };

        C2Processor p;
        FakePlayHead head;
        setup (p, head);
        auto ev = play (p, head, 0.0, (int) (beat (4.5) / block) + 1);
        check (notesOnAt (ev, 0) == std::vector<int> { 48, 52, 55 } && offsAt (ev, beat (0.5)) == std::vector<int> { 48, 52, 55 },
               u8 ("C は 0〜1/8小節"));
        check (notesOnAt (ev, beat (1)) == std::vector<int> { 55, 59, 62 } && offsAt (ev, beat (2)) == std::vector<int> { 55, 59, 62 },
               u8 ("G は 1/4〜1/2小節"));
        check (notesOnAt (ev, beat (3.5)) == std::vector<int> { 48, 52, 55 } && offsAt (ev, beat (4)) == std::vector<int> { 48, 52, 55 },
               u8 ("C は 7/8〜1小節"));
        int ons = 0; for (auto& e : ev) if (e.on) ++ons;
        check (ons == 9, u8 ("鳴らした音は 3コード×3音 = 9（C3 の入力は無視）: ") + juce::String (ons));

        // 再生したリズム音を覚える（Studio One から読めないときの代わり）
        {
            juce::AudioBuffer<float> buf (2, block);
            juce::MidiBuffer m;
            head.info.setIsPlaying (false);
            p.processBlock (buf, m);   // 止める → 覚えた区間を渡す
            for (int i = 0; i < 2; ++i) p.mergeLearnedRhythmForTest();
            auto learned = p.getRhythmMap();
            check (learned == rhythmNotes, u8 ("再生した C-1 の位置を覚える: ") + juce::String ((int) learned.size()) + u8 (" 個"));
        }

        // 鳴っている途中で止めたノートは覚えない（その位置の前の情報を残す）
        {
            C2Processor h;
            FakePlayHead headH;
            setup (h, headH);
            h.setRhythmMap (rhythmNotes);
            play (h, headH, 0.0, (int) (beat (1.5) / block));   // 2つ目のノート [1,2] の途中で止める
            juce::AudioBuffer<float> buf (2, block);
            juce::MidiBuffer m;
            headH.info.setIsPlaying (false);
            h.processBlock (buf, m);
            for (int i = 0; i < 2; ++i) h.mergeLearnedRhythmForTest();
            auto kept = h.getRhythmMap();
            check (kept == rhythmNotes, u8 ("途中で止めても、2つ目のノートの長さ（1〜2拍）は変わらない: ")
                       + juce::String (kept.size() > 1 ? kept[1].second : -1.0));
        }

        // 途中から再生：Studio One から読んだ位置（map）で何番目かを数える
        C2Processor q;
        FakePlayHead head2;
        setup (q, head2);
        q.setRhythmMap (rhythmNotes);
        ev = play (q, head2, 2.0, (int) (beat (2.5) / block) + 1);
        check (notesOnAt (ev, beat (3.5)) == std::vector<int> { 48, 52, 55 }, u8 ("2拍目から再生しても、3つ目のノートで3つ目のコード C"));

        // カーソル位置（開始）を1拍目にすると、1拍目のノートから1つ目のコード
        C2Processor r;
        FakePlayHead head3;
        setup (r, head3);
        r.setProgression ({ chord (9, Third::min), chord (5) });
        head3.info.setIsPlaying (false); head3.info.setPpqPosition (1.0); head3.info.setBpm (bpm);
        { juce::AudioBuffer<float> buf (2, block); juce::MidiBuffer m; r.processBlock (buf, m); }   // 止まっている＝カーソル位置
        r.setRhythmStartToCursor();
        check (std::abs (r.getRhythmStartBeat() - 1.0) < 1e-9, u8 ("カーソル位置（1拍目）を開始として覚える"));
        ev = play (r, head3, 0.0, (int) (beat (4.5) / block) + 1);
        check (notesOnAt (ev, 0).empty() && notesOnAt (ev, beat (1)) == std::vector<int> { 57, 60, 64 }
               && notesOnAt (ev, beat (3.5)) == std::vector<int> { 53, 57, 60 },
               u8 ("開始前のノートは使わず、1拍目に Am、3.5拍目に F（コードが尽きたら行けるところまで）"));

        // 保存に残る
        juce::MemoryBlock data;
        q.setRhythmStartBeat (8.0);
        q.getStateInformation (data);
        ChordeleyProcessor restored;
        restored.setStateInformation (data.getData(), (int) data.getSize());
        check (restored.isRhythmMode() && restored.getRhythmStartBeat() == 8.0 && restored.getRhythmMap().size() == 3,
               u8 ("リズム入力・開始位置・読んだ位置が曲ファイルに残る"));

        // MIDI ドラッグもリズムの位置で
        MidiExportSettings s;
        s.timings = { { 0.0, 0.5 }, { 1.0, 1.0 }, { 3.5, 0.5 } };
        auto file = progressionToMidiFile ({ chord (0), chord (7), chord (0), chord (5) }, s);
        auto* track = file.getTrack (1);
        std::vector<double> starts;
        for (auto* e : *track) if (e->message.isNoteOn()) starts.push_back (e->message.getTimeStamp() / 480.0);
        check (starts.size() == 9 && starts[3] == 1.0 && starts[8] == 3.5, u8 ("MIDIファイルもリズムの位置（あふれた4つ目は書かない）"));

        // Studio One への依頼
        LinkTiming t; t.rhythm = true; t.rhythmPitch = 12; t.rhythmStartBeat = 8.0; t.selfTrack = "Chordeley";
        auto req = buildLinkRequest ({ chord (0), Chord(), chord (7), Chord() }, t);
        auto parsed = juce::JSON::parse (linkRequestToJson (req, "x", "Piano", {}));
        check (parsed["mode"].toString() == "rhythm" && parsed["rhythm"]["track"].toString() == "Chordeley"
               && (double) parsed["rhythm"]["startBeat"] == 8.0 && parsed["chords"].size() == 3 && parsed["chords"][1].size() == 0,
               u8 ("依頼：リズム入力・Chordeley のトラック・8拍目から・コード3つ（末尾の空白は除く、途中の空白は休符）"));
    }

    std::cout << "10. ボイシング（高さをそろえる）" << std::endl;
    {
        auto u8 = [] (const char* t) { return juce::String (juce::CharPointer_UTF8 (t)); };
        const auto close = Voicing::close;
        // 例：C → Am → F → G を C2〜B2（48〜59）にそろえる
        check (chordToNotes (chord (0), close) == std::vector<int> { 48, 52, 55 }, "C  -> C2 E2 G2: " + str (chordToNotes (chord (0), close)));
        check (chordToNotes (chord (9, Third::min), close) == std::vector<int> { 48, 52, 57 }, "Am -> C2 E2 A2: " + str (chordToNotes (chord (9, Third::min), close)));
        check (chordToNotes (chord (5), close) == std::vector<int> { 48, 53, 57 }, "F  -> C2 F2 A2: " + str (chordToNotes (chord (5), close)));
        check (chordToNotes (chord (7), close) == std::vector<int> { 50, 55, 59 }, "G  -> D2 G2 B2: " + str (chordToNotes (chord (7), close)));
        check (chordToNotes (chord (9, Third::min)) == std::vector<int> { 57, 60, 64 }, u8 ("積み上げは今まで通り Am -> A2 C3 E3"));
        {
            Chord d = chord (2, Third::maj, Seventh::min7); d.toggleTension (t9); d.toggleTension (t13);
            const auto n = chordToNotes (d, close);
            check (n == std::vector<int> { 48, 50, 52, 54, 57, 59 } && n.front() >= 48 && n.back() <= 59,
                   u8 ("D7(9,13) も 48〜59 に入る: ") + str (n));
        }

        // 再生：切り替えると、鳴っているコードもその場で鳴り直す
        C2Processor p;
        FakePlayHead head;
        p.setPlayHead (&head);
        p.setRateAndBufferSizeDetails (sr, block);
        p.prepareToPlay (sr, block);
        p.setProgression ({ chord (0), chord (9, Third::min) });
        auto ev = run (p, head, 0.0, (int) (bar * 1.5 / block), sr, block, bpm);
        check (notesOnAt (ev, bar) == std::vector<int> { 57, 60, 64 }, u8 ("積み上げで Am: ") + str (notesOnAt (ev, bar)));
        p.parameters.getParameter ("voicing")->setValueNotifyingHost (p.parameters.getParameterRange ("voicing").convertTo0to1 (1));   // 高さをそろえる
        ev = run (p, head, 6.0, 1, sr, block, bpm);   // 6拍目（Am を鳴らしている途中）
        check (notesOnAt (ev, 0) == std::vector<int> { 48, 52, 57 }, u8 ("切り替えると、鳴っている Am が C2 E2 A2 で鳴り直す: ") + str (notesOnAt (ev, 0)));

        // Studio One への書き込みと MIDI ファイル
        LinkTiming t; t.voicing.type = p.getVoicing();
        auto req = buildLinkRequest ({ chord (0), chord (7) }, t);
        std::vector<int> g; for (auto& n : req.notes) if (n.beat == 4.0) g.push_back (n.pitch);
        check (g == std::vector<int> { 50, 55, 59 }, u8 ("書き込みも G = D2 G2 B2: ") + str (g));
        MidiExportSettings ms; ms.voicing.type = p.getVoicing();
        auto file = progressionToMidiFile ({ chord (9, Third::min) }, ms);
        std::vector<int> fileNotes;
        for (auto* e : *file.getTrack (1)) if (e->message.isNoteOn()) fileNotes.push_back (e->message.getNoteNumber());
        std::sort (fileNotes.begin(), fileNotes.end());
        check (fileNotes == std::vector<int> { 48, 52, 57 }, u8 ("MIDIファイルも Am = C2 E2 A2: ") + str (fileNotes));

        // 曲ファイルに残る
        juce::MemoryBlock data;
        p.getStateInformation (data);
        ChordeleyProcessor restored;
        restored.setStateInformation (data.getData(), (int) data.getSize());
        check (restored.getVoicing() == Voicing::close, u8 ("ボイシングの設定が曲ファイルに残る"));
    }

    std::cout << "10b. ボイシングの種類と音域（C→Am→F→G）" << std::endl;
    {
        auto u8 = [] (const char* t) { return juce::String (juce::CharPointer_UTF8 (t)); };
        const std::vector<Chord> prog { chord (0), chord (9, Third::min), chord (5), chord (7) };
        auto voiced = [&] (Voicing type, int base, bool bass = false)
        {
            VoicingOptions o; o.type = type; o.registerBase = base; o.bass = bass;
            juce::StringArray parts;
            for (auto& v : voiceProgression (prog, o)) parts.add (str (v));
            return parts.joinIntoString (" ");
        };
        auto expect = [&] (const juce::String& got, const char* want, const char* what)
        {
            check (got == want, u8 (what) + ": " + got);
        };
        expect (voiced (Voicing::close, 60), "[60,64,67] [60,64,69] [60,65,69] [62,67,71]", "そろえる・C3〜B3：C3 E3 G3 / C3 E3 A3 / C3 F3 A3 / D3 G3 B3");
        expect (voiced (Voicing::smooth, 60), "[60,64,67] [60,64,69] [60,65,69] [59,62,67]", "なめらか：Am は G3→A3 だけ、F は E3→F3 だけ動き、G は B2 D3 G3");
        expect (voiced (Voicing::open, 60), "[52,60,67] [52,60,69] [53,60,69] [55,62,71]", "広げる：上から2番目を下げる（C = E2 C3 G3）");
        expect (voiced (Voicing::stack, 60), "[60,64,67] [69,72,76] [65,69,72] [67,71,74]", "積み上げ・C3：ルートを C3〜B3 に置いて積む（Am = A3 C4 E4）");
        expect (voiced (Voicing::close, 72), "[72,76,79] [72,76,81] [72,77,81] [74,79,83]", "そろえる・C4〜B4");
        expect (voiced (Voicing::smooth, 60, true), "[36,60,64,67] [45,60,64,69] [41,60,65,69] [43,59,62,67]", "ベース音は C1〜B1 のまま（なめらか＋ベース）");

        // 空のセルを挟んでも、その前のコードからなめらかにつなぐ
        VoicingOptions smooth; smooth.type = Voicing::smooth; smooth.registerBase = 60;
        auto withRest = voiceProgression ({ chord (5), Chord(), chord (7) }, smooth);
        check (withRest[1].empty() && withRest[2] == std::vector<int> { 59, 62, 67 }, u8 ("休符の後も、前の F からなめらかに G へ: ") + str (withRest[2]));

        // 広げる＋ベース音で、和音がベース音より低くなるときはベース音をさらに下げる（いつも一番下）
        VoicingOptions low; low.type = Voicing::open; low.registerBase = 48; low.bass = true;
        auto b = voiceChord (chord (11), low);
        check (b.front() == 35 && b[1] == 42, u8 ("B を C2 で広げる（F#1 D#2 B2）→ ベース音は B0: ") + str (b));

        // 本体：既定は C3〜B3。なめらかにして再生すると、G は B2 D3 G3
        ChordeleyProcessor p;
        FakePlayHead head;
        p.setPlayHead (&head);
        p.setRateAndBufferSizeDetails (sr, block);
        p.prepareToPlay (sr, block);
        p.parameters.getParameter ("voicing")->setValueNotifyingHost (p.parameters.getParameterRange ("voicing").convertTo0to1 (2));
        p.setProgression (prog);
        auto ev = run (p, head, 0.0, (int) (bar * 4 / block) + 1, sr, block, bpm);
        check (notesOnAt (ev, bar) == std::vector<int> { 60, 64, 69 } && notesOnAt (ev, bar * 3) == std::vector<int> { 59, 62, 67 },
               u8 ("既定の C3〜B3・なめらかで再生：Am = C3 E3 A3、G = B2 D3 G3: ") + str (notesOnAt (ev, bar * 3)));
        check (p.getVoicingOptions().registerBase == 60, u8 ("音域の既定は C3〜B3（60）"));
        p.parameters.getParameter ("register")->setValueNotifyingHost (1.0f);
        ev = run (p, head, 13.0, 1, sr, block, bpm);
        check (notesOnAt (ev, 0) == std::vector<int> { 71, 74, 79 }, u8 ("音域を C4 に変えると、鳴っている G がその場で高くなる: ") + str (notesOnAt (ev, 0)));
    }

    std::cout << "11. ベース音" << std::endl;
    {
        auto u8 = [] (const char* t) { return juce::String (juce::CharPointer_UTF8 (t)); };
        check (chordToNotes (chord (0), Voicing::stack, true) == std::vector<int> { 36, 48, 52, 55 }, u8 ("積み上げの C ＋ベース → C1 C2 E2 G2: ") + str (chordToNotes (chord (0), Voicing::stack, true)));
        check (chordToNotes (chord (9, Third::min), Voicing::close, true) == std::vector<int> { 45, 48, 52, 57 }, u8 ("そろえる Am ＋ベース → A1 C2 E2 A2: ") + str (chordToNotes (chord (9, Third::min), Voicing::close, true)));
        check (chordToNotes (Chord(), Voicing::stack, true).empty(), u8 ("空のセルはベース音も鳴らさない"));

        C2Processor p;
        FakePlayHead head;
        p.setPlayHead (&head);
        p.setRateAndBufferSizeDetails (sr, block);
        p.prepareToPlay (sr, block);
        p.setProgression ({ chord (7) });
        run (p, head, 0.0, 4, sr, block, bpm);
        p.parameters.getParameter ("bassNote")->setValueNotifyingHost (1.0f);
        auto ev = run (p, head, 1.0, 1, sr, block, bpm);
        check (notesOnAt (ev, 0) == std::vector<int> { 43, 55, 59, 62 }, u8 ("オンにすると、鳴っている G が G1 ＋ G2 B2 D3 で鳴り直す: ") + str (notesOnAt (ev, 0)));
        LinkTiming t; t.voicing.bass = p.getBassNote();
        auto req = buildLinkRequest ({ chord (0) }, t);
        check (req.notes.size() == 4 && req.notes[0].pitch == 36, u8 ("Studio One への書き込みにもベース音（C1）が入る"));
        MidiExportSettings ms; ms.voicing.bass = true;
        auto file = progressionToMidiFile ({ chord (0) }, ms);
        int lowest = 127;
        for (auto* e : *file.getTrack (1)) if (e->message.isNoteOn()) lowest = juce::jmin (lowest, e->message.getNoteNumber());
        check (lowest == 36, u8 ("MIDIファイルにもベース音（C1 = 36）"));
    }

    std::cout << "12. おすすめ（Chordeley アプリの推薦エンジンに聞く）" << std::endl;
    {
        auto u8 = [] (const char* t) { return juce::String (juce::CharPointer_UTF8 (t)); };

        // アプリの形式に直す
        Chord am9 = chord (9, Third::min, Seventh::min7); am9.toggleTension (t9);
        auto v = chordToAppVar (am9);
        check (v["root"].toString() == "A" && v["third"].toString() == "min" && v["fifth"].toString() == "perfect"
               && v["seventh"].toString() == "min7" && v["tensions"].size() == 1 && v["tensions"][0].toString() == "9",
               u8 ("Am7(9) → アプリの形式: ") + juce::JSON::toString (v, true));
        check (chordToAppVar (Chord())["root"].toString().isEmpty(), u8 ("空のセルは root が空"));

        // 依頼の本文
        RecommendSettings rs; rs.modelId = "replacement_rerank_v0"; rs.adventure = 0.3; rs.topK = 3;
        auto body = juce::JSON::parse (buildRecommendRequest ({ chord (0), Chord(), chord (5) }, 1, rs));
        check (body["chords"].size() == 3 && (int) body["selected_index"] == 1 && (int) body["top_k"] == 3
               && body["model_id"].toString() == "replacement_rerank_v0" && std::abs ((double) body["gamma"] - 0.3) < 1e-9,
               u8 ("依頼：進行3つ・選択中は2つ目・上位3つ・モデル・冒険度30%"));
        check (rerollEndRank (0.1) == 19 && rerollEndRank (1.0) == 100 && rerollEndRank (0.0) == 10,
               u8 ("「別の候補」の順位の範囲はアプリと同じ（10%→19位、100%→100位）"));

        // 返事を読む（部品があるものはコードにする。分数コードなど部品がないものは使えない印）
        const std::string reply = R"({"recommendations":[
            {"chord":"Am7","probability":0.42,"parts":{"root_pc":9,"root":"A","third":"min","fifth":"perfect","seventh":"min7","tensions":[]}},
            {"chord":"Bdim7","probability":0.2,"parts":{"root_pc":11,"root":"B","third":"min","fifth":"dim","seventh":"none","tensions":["13"]}},
            {"chord":"C/E","probability":0.1,"parts":null},
            {"chord":"Fs7","probability":0.05,"original_rank":7,"parts":{"root_pc":6,"root":"Fs","third":"maj","fifth":"perfect","seventh":"min7","tensions":["b9"]}}
        ],"model":{},"warnings":[]})";
        auto parsed = parseRecommendResponse (juce::String::fromUTF8 (reply.data(), (int) reply.size()));
        check (parsed.error.isEmpty() && parsed.items.size() == 4, u8 ("候補を4つ読む"));
        check (parsed.items[0].usable && parsed.items[0].chord == chord (9, Third::min, Seventh::min7) && parsed.items[0].label == "Am7"
               && parsed.items[0].rank == 1 && std::abs (parsed.items[0].probability - 0.42) < 1e-9, u8 ("1位 Am7（42%）"));
        check (parsed.items[1].usable && parsed.items[1].label == "Bdim7", u8 ("dim7 も読める: ") + parsed.items[1].label);
        check (! parsed.items[2].usable && parsed.items[2].label == "C/E", u8 ("分数コードは表示だけ（押せない）"));
        check (parsed.items[3].usable && parsed.items[3].rank == 7 && parsed.items[3].chord.root == 6, u8 ("F#7(b9) は 7位: ") + parsed.items[3].label);
        check (parseRecommendResponse ("<html>").error.isNotEmpty(), u8 ("読めない返事はエラー"));

        // 実際に通信する（偽のアプリを立てる）
        {
            FakeApp app;
            app.response = FakeApp::ok (reply);
            auto r = httpPostJson ("127.0.0.1", app.port(), "/recommend", u8 ("{\"title\":\"サビ\"}"), 3000, nullptr);
            check (r.error.isEmpty() && r.status == 200 && parseRecommendResponse (r.body).items.size() == 4,
                   u8 ("偽のアプリと通信して候補4つを受け取る: ") + r.error);
            {
                const juce::ScopedLock sl (app.lock);
                check (app.lastRequest == u8 ("{\"title\":\"サビ\"}"), u8 ("日本語を含む本文がそのまま届く: ") + app.lastRequest);
            }

            app.response = FakeApp::ok (reply, true);
            r = httpPostJson ("127.0.0.1", app.port(), "/recommend", "{}", 3000, nullptr);
            check (r.error.isEmpty() && parseRecommendResponse (r.body).items.size() == 4, u8 ("分割された返事（chunked）も読める"));

            // 問い合わせ役（別の処理の流れ）：結果は onResult に届く
            RecommendClient client;
            client.port = app.port();
            juce::CriticalSection got;
            std::vector<std::pair<int, RecommendResult>> results;
            client.post = [&] (std::function<void()> f) { const juce::ScopedLock sl (got); f(); };
            client.onResult = [&] (int id, const RecommendResult& res) { results.push_back ({ id, res }); };
            app.response = FakeApp::ok (reply);
            app.delayMs = 300;
            const int first = client.request ("{}");
            juce::Thread::sleep (50);
            const int second = client.request ("{}");   // 返事が来る前に選び直した
            for (int i = 0; i < 100; ++i)
            {
                { const juce::ScopedLock sl (got); if (! results.empty()) break; }
                juce::Thread::sleep (20);
            }
            juce::Thread::sleep (400);
            {
                const juce::ScopedLock sl (got);
                check (results.size() == 1 && results[0].first == second && second > first && results[0].second.items.size() == 4,
                       u8 ("選び直したら、古い依頼の結果は捨てて新しい結果だけ届く"));
            }
        }

        // アプリが起動していない（誰も待っていない番号）
        {
            juce::StreamingSocket probe;
            probe.createListener (0, "127.0.0.1");
            const int unused = probe.getBoundPort();
            probe.close();
            auto r = httpPostJson ("127.0.0.1", unused, "/recommend", "{}", 1500, nullptr);
            check (r.error.contains (u8 ("起動していません")), u8 ("アプリがないときの案内: ") + r.error);
        }

        // 設定が曲ファイルに残る
        ChordeleyProcessor a, b;
        a.parameters.getParameter ("recommendModel")->setValueNotifyingHost (a.parameters.getParameterRange ("recommendModel").convertTo0to1 (1));
        a.parameters.getParameter ("adventure")->setValueNotifyingHost (0.5f);
        juce::MemoryBlock data;
        a.getStateInformation (data);
        b.setStateInformation (data.getData(), (int) data.getSize());
        check (b.getRecommendSettings().modelId == "replacement_rerank_v0" && std::abs (b.getRecommendSettings().adventure - 0.5) < 1e-6,
               u8 ("モデルと冒険度が曲ファイルに残る"));
    }

    std::cout << (failures == 0 ? "ALL PASSED" : juce::String (failures) + " FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
