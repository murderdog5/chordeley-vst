#include "MidiExport.h"

namespace chordeley
{
    static constexpr int ticksPerQuarter = 480;

    juce::String safeFileName (const juce::String& title)
    {
        auto cleaned = title.removeCharacters ("\\/:*?\"<>|").trim();
        while (cleaned.endsWithChar ('.'))
            cleaned = cleaned.dropLastCharacters (1);
        if (cleaned.isEmpty())
            cleaned = "Chordeley";
        return cleaned.substring (0, 80);
    }

    juce::MidiFile progressionToMidiFile (const std::vector<Chord>& input, const MidiExportSettings& s)
    {
        std::vector<Chord> chords (input);
        while (! chords.empty() && chords.back().isBlank())
            chords.pop_back();

        const double chordTicks = s.chordBeats * ticksPerQuarter;
        const double endTick = chordTicks * (double) chords.size();

        // テンポ用トラック
        juce::MidiMessageSequence conductor;
        conductor.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::round (60000000.0 / juce::jmax (1.0, s.bpm))), 0.0);
        conductor.addEvent (juce::MidiMessage::timeSignatureMetaEvent (s.numerator, s.denominator), 0.0);
        conductor.addEvent (juce::MidiMessage::endOfTrack(), endTick);

        // 音符用トラック
        juce::MidiMessageSequence notes;
        auto title = s.title.trim().isEmpty() ? juce::String ("Chordeley") : s.title.trim();
        notes.addEvent (juce::MidiMessage::textMetaEvent (3, title), 0.0);

        const auto velocity = (juce::uint8) juce::jlimit (1, 127, s.velocity);
        for (size_t i = 0; i < chords.size(); ++i)
        {
            const double start = chordTicks * (double) i;
            const double end = start + chordTicks;
            for (auto n : chordToNotes (chords[i]))
            {
                notes.addEvent (juce::MidiMessage::noteOn (1, n, velocity), start);
                notes.addEvent (juce::MidiMessage::noteOff (1, n), end);
            }
        }
        notes.addEvent (juce::MidiMessage::endOfTrack(), endTick);
        notes.updateMatchedPairs();

        juce::MidiFile file;
        file.setTicksPerQuarterNote (ticksPerQuarter);
        file.addTrack (conductor);
        file.addTrack (notes);
        return file;
    }

    juce::File writeProgressionToTempFile (const std::vector<Chord>& chords, const MidiExportSettings& s)
    {
        auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Chordeley-midi");
        if (! folder.createDirectory())
            return {};

        auto midi = progressionToMidiFile (chords, s);
        auto target = folder.getChildFile (safeFileName (s.title) + ".mid");

        // DAWが前回のファイルを開いたままでも書けるよう、書けなければ番号付きの名前にする
        for (int attempt = 0; attempt < 20; ++attempt)
        {
            if (attempt > 0)
                target = folder.getChildFile (safeFileName (s.title) + " (" + juce::String (attempt + 1) + ").mid");

            target.deleteFile();
            juce::FileOutputStream out (target);
            if (out.openedOk() && midi.writeTo (out, 1))
            {
                out.flush();
                return target;
            }
        }
        return {};
    }
}
