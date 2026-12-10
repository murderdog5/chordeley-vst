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

    // ルートからの距離（半音いくつ上か）の一覧。例：Am7 → 0, 3, 7, 10
    static std::vector<int> intervalsOf (const Chord& chord)
    {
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
        return intervals;
    }

    static void addUnique (std::vector<int>& notes, int n)
    {
        if (n >= 0 && n <= 127 && std::find (notes.begin(), notes.end(), n) == notes.end())
            notes.push_back (n);
    }

    // 1オクターブ（R〜R+11）に入れた形。例：R=60 の Am → 60 64 69
    static std::vector<int> closeVoicing (const Chord& chord, int base)
    {
        std::vector<int> notes;
        for (auto i : intervalsOf (chord))
            addUnique (notes, base + (chord.root + i) % 12);
        std::sort (notes.begin(), notes.end());
        return notes;
    }

    // 2つの和音の「動きの大きさ」：それぞれの音から相手の一番近い音までの距離を足したもの
    static int movement (const std::vector<int>& a, const std::vector<int>& b)
    {
        int total = 0;
        auto nearest = [] (int n, const std::vector<int>& to)
        {
            int best = 128;
            for (auto m : to) best = juce::jmin (best, std::abs (n - m));
            return best;
        };
        for (auto n : a) total += nearest (n, b);
        for (auto n : b) total += nearest (n, a);
        return total;
    }

    // smooth：close の形を転回（下の音を1オクターブ上げる）し、上下1オクターブずらした中から、
    // 「前のコードからの動き」＋「音域の真ん中からの離れ具合 × 0.5」が一番小さいものを選ぶ
    static std::vector<int> smoothVoicing (const Chord& chord, int base, const std::vector<int>& previous)
    {
        const auto close = closeVoicing (chord, base);
        if (previous.empty() || close.empty())
            return close;

        const double centre = base + 6.0;
        std::vector<int> best;
        double bestCost = 1.0e9;
        const int k = (int) close.size();
        for (int turn = 0; turn < k; ++turn)
        {
            for (int shift = -12; shift <= 12; shift += 12)
            {
                std::vector<int> candidate;
                for (int i = 0; i < k; ++i)
                    candidate.push_back (close[(size_t) i] + (i < turn ? 12 : 0) + shift);
                std::sort (candidate.begin(), candidate.end());
                if (candidate.front() < base - 7 || candidate.back() > base + 19 || candidate.front() < 0 || candidate.back() > 127)
                    continue;   // 音域から離れすぎ
                double mean = 0.0;
                for (auto n : candidate) mean += n;
                mean /= (double) k;
                const double cost = movement (previous, candidate) + 0.5 * std::abs (mean - centre);
                if (cost < bestCost - 1.0e-9)
                {
                    bestCost = cost;
                    best = candidate;
                }
            }
        }
        return best.empty() ? close : best;
    }

    // ベース音を除いた和音
    static std::vector<int> upperVoicing (const Chord& chord, const VoicingOptions& o, const std::vector<int>& previous)
    {
        std::vector<int> notes;
        if (chord.isBlank())
            return notes;

        switch (o.type)
        {
            case Voicing::stack:
                for (auto i : intervalsOf (chord))
                    addUnique (notes, o.registerBase + chord.root + i);
                std::sort (notes.begin(), notes.end());
                return notes;

            case Voicing::close:
                return closeVoicing (chord, o.registerBase);

            case Voicing::smooth:
                return smoothVoicing (chord, o.registerBase, previous);

            case Voicing::open:
                notes = closeVoicing (chord, o.registerBase);
                if (notes.size() >= 3 && notes[notes.size() - 2] - 12 >= 0)
                {
                    notes[notes.size() - 2] -= 12;   // 上から2番目を1オクターブ下げる
                    std::sort (notes.begin(), notes.end());
                }
                return notes;
        }
        return notes;
    }

    // ベース音を足す：ルートを C1〜B1（36〜47）に置く。和音がそれより低いときは、さらに1オクターブ下げて一番下にする
    static std::vector<int> withBass (std::vector<int> notes, const Chord& chord, bool bass)
    {
        if (! bass || chord.isBlank() || notes.empty())
            return notes;
        int b = 36 + chord.root;
        while (b >= notes.front() && b >= 12)
            b -= 12;
        if (b < notes.front())
            notes.insert (notes.begin(), b);
        return notes;
    }

    std::vector<int> voiceChord (const Chord& chord, const VoicingOptions& options, const std::vector<int>& previousUpper)
    {
        return withBass (upperVoicing (chord, options, previousUpper), chord, options.bass);
    }

    std::vector<std::vector<int>> voiceProgression (const std::vector<Chord>& chords, const VoicingOptions& options)
    {
        std::vector<std::vector<int>> out;
        out.reserve (chords.size());
        std::vector<int> previous;
        for (auto& c : chords)
        {
            auto upper = upperVoicing (c, options, previous);
            if (! upper.empty())
                previous = upper;
            out.push_back (withBass (std::move (upper), c, options.bass));
        }
        return out;
    }

    std::vector<int> chordToNotes (const Chord& chord, Voicing voicing, bool bass)
    {
        VoicingOptions o;
        o.type = voicing;
        o.registerBase = rootBaseNote;
        o.bass = bass;
        return voiceChord (chord, o);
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
