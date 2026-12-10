#include "ChordModel.h"

namespace chordeley
{
    static juce::String jp (const char* utf8) { return juce::String (juce::CharPointer_UTF8 (utf8)); }

    const juce::StringArray& rootNames()
    {
        static const juce::StringArray names { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        return names;
    }

    const juce::StringArray& tensionNames()
    {
        static const juce::StringArray names { "b9", "9", "#9", "11", "#11", "b13", "13" };
        return names;
    }

    // ルートからの距離（半音いくつ上か）
    static const int tensionIntervals[numTensions] = { 13, 14, 15, 17, 18, 20, 21 };

    std::vector<int> chordToNotes (const Chord& chord, Voicing voicing, bool bass)
    {
        std::vector<int> notes;
        if (chord.isBlank())
            return notes;

        std::vector<int> intervals { 0 };

        switch (chord.third)
        {
            case Third::maj:  intervals.push_back (4); break;
            case Third::min:  intervals.push_back (3); break;
            case Third::sus2: intervals.push_back (2); break;
            case Third::sus4: intervals.push_back (5); break;
            case Third::no3:  break;
        }

        switch (chord.fifth)
        {
            case Fifth::perfect: intervals.push_back (7); break;
            case Fifth::dim:     intervals.push_back (6); break;
            case Fifth::aug:     intervals.push_back (8); break;
        }

        switch (chord.seventh)
        {
            case Seventh::none: break;
            case Seventh::min7: intervals.push_back (10); break;
            case Seventh::maj7: intervals.push_back (11); break;
        }

        for (int t = 0; t < numTensions; ++t)
            if (chord.hasTension ((Tension) t))
                intervals.push_back (tensionIntervals[t]);

        const int rootNote = rootBaseNote + chord.root;
        for (auto i : intervals)
        {
            // close：1オクターブ（48〜59）に折りたたむ。例：A(57) C(60→48) E(64→52) → 48 52 57
            const int n = voicing == Voicing::close ? rootBaseNote + (chord.root + i) % 12 : rootNote + i;
            if (n >= 0 && n <= 127 && std::find (notes.begin(), notes.end(), n) == notes.end())
                notes.push_back (n);
        }

        if (bass)   // ルートの1オクターブ下（和音はどちらのボイシングでも 48 以上なので、必ず一番下になる）
            notes.push_back (rootBaseNote - 12 + chord.root);

        std::sort (notes.begin(), notes.end());
        return notes;
    }

    juce::String chordLabel (const Chord& chord)
    {
        if (chord.isBlank())
            return {};

        juce::String label = rootNames()[chord.root];
        const bool minor = chord.third == Third::min;

        const bool only13 = chord.tensions == (1 << t13);
        const bool noSeventh = chord.seventh == Seventh::none;

        // アプリと同じ書き方：dim7、6、m6
        if (minor && chord.fifth == Fifth::dim && noSeventh && only13)
            return label + "dim7";
        if ((minor || chord.third == Third::maj) && chord.fifth == Fifth::perfect && noSeventh && only13)
            return label + (minor ? "m6" : "6");

        // よく使う形はまとめた書き方にする
        if (minor && chord.fifth == Fifth::dim && chord.seventh == Seventh::min7)
            label << "m7b5";
        else if (minor && chord.fifth == Fifth::dim && chord.seventh == Seventh::none)
            label << "dim";
        else if (chord.third == Third::maj && chord.fifth == Fifth::aug && chord.seventh == Seventh::none)
            label << "aug";
        else
        {
            if (minor) label << "m";
            if (chord.seventh == Seventh::min7) label << "7";
            if (chord.seventh == Seventh::maj7) label << "maj7";
            if (chord.fifth == Fifth::dim) label << "b5";
            if (chord.fifth == Fifth::aug) label << "#5";
        }

        if (chord.third == Third::sus2) label << "sus2";
        if (chord.third == Third::sus4) label << "sus4";
        if (chord.third == Third::no3)  label << "(no3)";

        juce::StringArray tens;
        for (int t = 0; t < numTensions; ++t)
            if (chord.hasTension ((Tension) t))
                tens.add (tensionNames()[t]);

        // 7th なしにテンションを足すときは add（例：Cadd9）、7th ありはかっこ（例：Cmaj7(9)）
        if (! tens.isEmpty())
        {
            if (noSeventh && chord.third != Third::no3)
                label << "add" << tens.joinIntoString ("");
            else
                label << "(" << tens.joinIntoString (",") << ")";
        }

        return label;
    }

    juce::var chordToVar (const Chord& chord)
    {
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("root", chord.root);
        obj->setProperty ("third", (int) chord.third);
        obj->setProperty ("fifth", (int) chord.fifth);
        obj->setProperty ("seventh", (int) chord.seventh);
        obj->setProperty ("tensions", chord.tensions);
        return juce::var (obj);
    }

    Chord chordFromVar (const juce::var& v)
    {
        Chord c;
        c.root = juce::jlimit (-1, 11, (int) v.getProperty ("root", -1));
        c.third = (Third) juce::jlimit (0, 4, (int) v.getProperty ("third", 0));
        c.fifth = (Fifth) juce::jlimit (0, 2, (int) v.getProperty ("fifth", 0));
        c.seventh = (Seventh) juce::jlimit (0, 2, (int) v.getProperty ("seventh", 0));
        c.tensions = (int) v.getProperty ("tensions", 0) & ((1 << numTensions) - 1);
        return c;
    }

    const std::vector<Preset>& presets()
    {
        static const std::vector<Preset> list {
            { "maj",   Third::maj,  Fifth::perfect, Seventh::none, 0 },
            { "m",     Third::min,  Fifth::perfect, Seventh::none, 0 },
            { "7",     Third::maj,  Fifth::perfect, Seventh::min7, 0 },
            { "maj7",  Third::maj,  Fifth::perfect, Seventh::maj7, 0 },
            { "m7",    Third::min,  Fifth::perfect, Seventh::min7, 0 },
            { "mM7",   Third::min,  Fifth::perfect, Seventh::maj7, 0 },
            { "m7b5",  Third::min,  Fifth::dim,     Seventh::min7, 0 },
            { "dim",   Third::min,  Fifth::dim,     Seventh::none, 0 },
            { "dim7",  Third::min,  Fifth::dim,     Seventh::none, 1 << t13 },
            { "aug",   Third::maj,  Fifth::aug,     Seventh::none, 0 },
            { "sus2",  Third::sus2, Fifth::perfect, Seventh::none, 0 },
            { "sus4",  Third::sus4, Fifth::perfect, Seventh::none, 0 },
            { "7sus4", Third::sus4, Fifth::perfect, Seventh::min7, 0 },
            { "6",     Third::maj,  Fifth::perfect, Seventh::none, 1 << t13 },
            { "m6",    Third::min,  Fifth::perfect, Seventh::none, 1 << t13 },
            { "add9",  Third::maj,  Fifth::perfect, Seventh::none, 1 << t9 },
        };
        return list;
    }

    void applyPreset (Chord& chord, const Preset& p)
    {
        if (chord.isBlank())
            chord.root = 0;   // 空のセルなら C にする
        chord.third = p.third;
        chord.fifth = p.fifth;
        chord.seventh = p.seventh;
        chord.tensions = p.tensions;
    }

    bool matchesPreset (const Chord& c, const Preset& p)
    {
        return ! c.isBlank() && c.third == p.third && c.fifth == p.fifth && c.seventh == p.seventh && c.tensions == p.tensions;
    }

    static Chord make (int root, Third third = Third::maj, Seventh seventh = Seventh::none)
    {
        Chord c;
        c.root = root;
        c.third = third;
        c.seventh = seventh;
        return c;
    }

    const std::vector<Template>& templates()
    {
        enum { C = 0, E = 4, F = 5, G = 7, A = 9 };
        static const std::vector<Template> list {
            { jp ("カノン進行"), { make (C), make (G), make (A, Third::min), make (E, Third::min),
                                   make (F), make (C), make (F), make (G) } },
            { jp ("小室進行"),   { make (A, Third::min), make (F), make (G), make (C) } },
            { jp ("王道進行"),   { make (F), make (G), make (E, Third::min), make (A, Third::min) } },
            { jp ("丸サ進行"),   { make (F, Third::maj, Seventh::maj7), make (E, Third::maj, Seventh::min7),
                                   make (A, Third::min, Seventh::min7), make (C, Third::maj, Seventh::min7) } },
        };
        return list;
    }
}
