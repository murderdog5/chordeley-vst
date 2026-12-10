#pragma once

#include "ChordModel.h"
#include <juce_audio_basics/juce_audio_basics.h>

/*
  コード進行を .mid ファイルにする（Chordeleyアプリの midi_export.py と同じ中身）
  - 形式1：テンポ用トラック＋音符用トラック（Studio Oneで名前に「CH1」が付かない）
  - 音符用トラックの名前 = 進行のタイトル（UTF-8）
  - 末尾の空セルは書かない。途中の空セルは休符
*/
namespace chordeley
{
    struct MidiExportSettings
    {
        juce::String title;
        double chordBeats = 4.0;   // 1コードの長さ（4分音符いくつ分か）。1小節(4/4)なら4
        double bpm = 120.0;
        int numerator = 4;
        int denominator = 4;
        int velocity = 90;
        Voicing voicing = Voicing::stack;   // 音の高さの並べ方
        bool bass = false;                  // ルートを一番下に足す
        // リズム入力のとき：コードごとの [開始拍, 長さ拍]（最初のコードの頭を0とする）。空なら chordBeats で並べる
        std::vector<std::pair<double, double>> timings;
    };

    juce::MidiFile progressionToMidiFile (const std::vector<Chord>& chords, const MidiExportSettings& settings);

    // 一時フォルダ（%TEMP%\Chordeley-midi）に書き出し、そのファイルを返す。失敗したら存在しないFile
    juce::File writeProgressionToTempFile (const std::vector<Chord>& chords, const MidiExportSettings& settings);

    juce::String safeFileName (const juce::String& title);
}
