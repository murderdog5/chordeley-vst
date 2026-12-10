#pragma once

#include <juce_core/juce_core.h>
#include <vector>

/*
  コード1つ分のデータと、音（MIDIノート番号）への変換。
  音の積み方はChordeleyアプリの midi_export.py と同じ。
  例：G・maj・perfect・min7 → G2(55) B2(59) D3(62) F3(65)  ※Studio Oneの呼び方
*/
namespace chordeley
{
    enum class Third   { maj, min, sus2, sus4, no3 };
    enum class Fifth   { perfect, dim, aug };
    enum class Seventh { none, min7, maj7 };

    // テンション（ビットの位置で管理する）
    enum Tension
    {
        b9 = 0, t9, s9, t11, s11, b13, t13,
        numTensions
    };

    struct Chord
    {
        int root = -1;   // 0=C, 1=Db … 11=B。-1は空のセル（休符）
        Third third = Third::maj;
        Fifth fifth = Fifth::perfect;
        Seventh seventh = Seventh::none;
        int tensions = 0; // ビットの集まり。例：9と13なら (1<<t9)|(1<<t13)

        bool isBlank() const { return root < 0; }
        bool hasTension (Tension t) const { return (tensions >> t) & 1; }
        void toggleTension (Tension t) { tensions ^= (1 << t); }

        bool operator== (const Chord& o) const
        {
            return root == o.root && third == o.third && fifth == o.fifth
                && seventh == o.seventh && tensions == o.tensions;
        }
        bool operator!= (const Chord& o) const { return ! (*this == o); }
    };

    constexpr int rootBaseNote = 48; // ルート音はMIDI 48〜59に置く

    const juce::StringArray& rootNames();       // C, Db, D, … B
    const juce::StringArray& tensionNames();    // b9, 9, #9, 11, #11, b13, 13

    // ボイシング（音の高さの並べ方）
    //  stack：ルートから上に積む（例：Am = A2 C3 E3、G = G2 B2 D3）
    //  close：どの音も C2〜B2（MIDI 48〜59）の1オクターブに入れる（例：Am = C2 E2 A2、G = D2 G2 B2）
    enum class Voicing { stack = 0, close = 1 };

    // bass = true：ルートの音を C1〜B1（MIDI 36〜47）に1つ足して、いつも一番下に置く
    //  例：積み上げの C → C1 + C2 E2 G2、高さをそろえる Am → A1 + C2 E2 A2
    std::vector<int> chordToNotes (const Chord& chord, Voicing voicing = Voicing::stack, bool bass = false);
    juce::String chordLabel (const Chord& chord);  // 例：Am7, Cmaj7(9), Fsus4

    // 保存用（プラグインの状態として曲ファイルに残す）
    juce::var chordToVar (const Chord& chord);
    Chord chordFromVar (const juce::var& v);

    // よく使うコード（ワンボタン）。Root 以外をまとめて設定する
    // 6 と dim7 はアプリと同じく 13 のテンションで表す（例：C6 = C・E・G・A）
    struct Preset { const char* label; Third third; Fifth fifth; Seventh seventh; int tensions; };
    const std::vector<Preset>& presets();
    void applyPreset (Chord& chord, const Preset& preset);
    bool matchesPreset (const Chord& chord, const Preset& preset);

    // テンプレート進行
    struct Template { juce::String name; std::vector<Chord> chords; };
    const std::vector<Template>& templates();
}
