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

    // ボイシング（音の高さの並べ方）。音域の下端を R とする（R = C3 = 60 の例）
    //  stack ：ルートを R〜R+11 に置いて上に積む（Am = A3 C4 E4）
    //  close ：どの音も R〜R+11 の1オクターブに入れる（Am = C3 E3 A3、G = D3 G3 B3）
    //  smooth：前のコードから動く音が一番少ない形を選ぶ（C→Am→F→G = C3 E3 G3 → C3 E3 A3 → C3 F3 A3 → B2 D3 G3）
    //  open  ：close の上から2番目の音を1オクターブ下げて広げる（C = E2 C3 G3）
    enum class Voicing { stack = 0, close = 1, smooth = 2, open = 3 };

    // 音域の下端（Studio One の呼び方）：C2〜B2 = 48、C3〜B3 = 60、C4〜B4 = 72
    constexpr int registerBases[] { 48, 60, 72 };
    constexpr int numRegisters = 3;

    struct VoicingOptions
    {
        Voicing type = Voicing::stack;
        int registerBase = 48;   // 音域の下端
        bool bass = false;       // ルートを C1〜B1（36〜47）に1つ足して、いつも一番下に置く

        bool operator== (const VoicingOptions& o) const { return type == o.type && registerBase == o.registerBase && bass == o.bass; }
        bool operator!= (const VoicingOptions& o) const { return ! (*this == o); }
    };

    // コード1つ分の音。previousUpper は前のコードの和音（ベース音を除く。smooth だけが使う。空なら close と同じ）
    std::vector<int> voiceChord (const Chord& chord, const VoicingOptions& options, const std::vector<int>& previousUpper = {});
    // 進行全体の音。smooth は前のコードから順につなぐ（空のセルは飛ばし、その前のコードからつなぐ）
    std::vector<std::vector<int>> voiceProgression (const std::vector<Chord>& chords, const VoicingOptions& options);

    // 従来の呼び方（音域は C2〜B2 = 48）
    //  例：積み上げの C → C2 E2 G2、bass = true なら C1 + C2 E2 G2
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
