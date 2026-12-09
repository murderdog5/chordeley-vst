/*
  プラグイン本体の動作確認（DAWの再生を真似して、出てくるMIDIを調べる）
  ビルド：cmake -DCHORDELEY_BUILD_TESTS=ON …  → ChordeleyTests を実行
*/
#include "../Source/PluginProcessor.h"
#include "../Source/MidiExport.h"
#include "../Source/PluginEditor.h"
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

    std::cout << (failures == 0 ? "ALL PASSED" : juce::String (failures) + " FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
