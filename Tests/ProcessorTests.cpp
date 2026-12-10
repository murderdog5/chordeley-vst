/*
  プラグイン本体の動作確認（DAWの再生を真似して、出てくるMIDIを調べる）
  ビルド：cmake -DCHORDELEY_BUILD_TESTS=ON …  → ChordeleyTests を実行
*/
#include "../Source/PluginProcessor.h"
#include "../Source/MidiExport.h"
#include "../Source/PluginEditor.h"
#include "../Source/StudioOneLink.h"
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
        ChordeleyProcessor p;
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
        ChordeleyProcessor p;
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
        ChordeleyProcessor p;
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

        ChordeleyProcessor p;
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
            ChordeleyProcessor h;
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
        ChordeleyProcessor q;
        FakePlayHead head2;
        setup (q, head2);
        q.setRhythmMap (rhythmNotes);
        ev = play (q, head2, 2.0, (int) (beat (2.5) / block) + 1);
        check (notesOnAt (ev, beat (3.5)) == std::vector<int> { 48, 52, 55 }, u8 ("2拍目から再生しても、3つ目のノートで3つ目のコード C"));

        // カーソル位置（開始）を1拍目にすると、1拍目のノートから1つ目のコード
        ChordeleyProcessor r;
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
        ChordeleyProcessor p;
        FakePlayHead head;
        p.setPlayHead (&head);
        p.setRateAndBufferSizeDetails (sr, block);
        p.prepareToPlay (sr, block);
        p.setProgression ({ chord (0), chord (9, Third::min) });
        auto ev = run (p, head, 0.0, (int) (bar * 1.5 / block), sr, block, bpm);
        check (notesOnAt (ev, bar) == std::vector<int> { 57, 60, 64 }, u8 ("積み上げで Am: ") + str (notesOnAt (ev, bar)));
        p.parameters.getParameter ("voicing")->setValueNotifyingHost (1.0f);
        ev = run (p, head, 6.0, 1, sr, block, bpm);   // 6拍目（Am を鳴らしている途中）
        check (notesOnAt (ev, 0) == std::vector<int> { 48, 52, 57 }, u8 ("切り替えると、鳴っている Am が C2 E2 A2 で鳴り直す: ") + str (notesOnAt (ev, 0)));

        // Studio One への書き込みと MIDI ファイル
        LinkTiming t; t.voicing = p.getVoicing();
        auto req = buildLinkRequest ({ chord (0), chord (7) }, t);
        std::vector<int> g; for (auto& n : req.notes) if (n.beat == 4.0) g.push_back (n.pitch);
        check (g == std::vector<int> { 50, 55, 59 }, u8 ("書き込みも G = D2 G2 B2: ") + str (g));
        MidiExportSettings ms; ms.voicing = p.getVoicing();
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

    std::cout << (failures == 0 ? "ALL PASSED" : juce::String (failures) + " FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
