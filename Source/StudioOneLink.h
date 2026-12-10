#pragma once

#include "ChordModel.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_data_structures/juce_data_structures.h>
#include <functional>
#include <memory>

/*
  Studio One のピアノロールへ自動で書き込む仕組み（プラグイン側）

  1. 進行や長さを変えると、0.3秒待ってから依頼ファイル request.json を書く
       C:\Users\Public\Chordeley\mailbox\request.json
  2. loopMIDI の「Chordeley」ポートへノート119を送る（合図）
  3. Studio One の外部デバイス「Chordeley Link」が合図を受け、編集コマンド「Chordeley Write」を実行
  4. 結果 result.json を読んで画面に表示する
*/
namespace chordeley
{
    struct LinkNote
    {
        int pitch = 60;
        double beat = 0.0;     // 範囲の頭からの拍（4分音符 = 1）
        double length = 4.0;   // 拍
    };

    struct LinkRequest
    {
        double startSeconds = 0.0, endSeconds = 0.0;
        double startBeat = 0.0, endBeat = 0.0;
        double velocity = 0.7;   // 0〜1
        double secondsPerBeat = 0.5;
        std::vector<LinkNote> notes;
        juce::String selfTrack;   // Chordeley 自身のトラック名（ここへは書かない）

        // リズム入力：位置は Studio One 側で、selfTrack のリズム音から決める
        bool rhythm = false;
        int rhythmPitch = 12;
        double rhythmStartBeat = 0.0;
        std::vector<std::vector<int>> chordPitches;   // コードごとの音。空なら休符
        std::vector<std::pair<double, double>> rhythmMap;   // 再生で覚えたリズム音の位置（読めないときに使う）
    };

    struct LinkTiming
    {
        double chordBars = 1.0;
        int startBar = 1;
        int velocity = 90;
        double bpm = 120.0;
        int numerator = 4, denominator = 4;
        bool rhythm = false;
        int rhythmPitch = 12;
        double rhythmStartBeat = 0.0;
        juce::String selfTrack;
        std::vector<std::pair<double, double>> rhythmMap;
        Voicing voicing = Voicing::stack;
        bool bass = false;   // ルートを一番下に足す
    };

    // 進行と設定から、書き込む範囲とノートを作る（末尾の空白コードは書かない）
    // 例：120BPM・4/4・1コード1小節・開始1小節目・[C, G] → 0〜4秒、C を 0拍目から4拍、G を 4拍目から4拍
    LinkRequest buildLinkRequest (const std::vector<Chord>& chords, const LinkTiming& timing);

    // request.json の1行JSON（Studio One 側は1行しか読めない）
    juce::String linkRequestToJson (const LinkRequest& request, const juce::String& id,
                                    const juce::String& target,
                                    const std::vector<std::pair<double, double>>& clearRanges);

    class StudioOneLink
    {
    public:
        enum class State { off, idle, waiting, done, failed };

        // 今の進行と設定を返す（プラグイン本体から読む）。準備ができていなければ false
        std::function<bool (std::vector<Chord>&, LinkTiming&)> readSource;
        // 合図を送る。送れなければエラー文を返す（テストでは差し替える）
        std::function<juce::String()> ringDoorbell;
        // Studio One が読んだリズム音の位置（曲の頭からの拍）を受け取る
        std::function<void (const std::vector<std::pair<double, double>>&)> onRhythmMap;

        StudioOneLink();
        ~StudioOneLink();

        void setMailbox (const juce::File& folder) { mailbox = folder; }
        juce::File getMailbox() const { return mailbox; }
        static juce::File defaultMailbox();

        void setEnabled (bool shouldBeEnabled);
        bool isEnabled() const { return enabled; }

        // 書き込み先を「今選択中のトラック」に決め直して、すぐ書く
        void useSelectedTrack();
        // 今の内容ですぐ書く（失敗した後のやり直し用）
        void writeNow();

        juce::String getTargetName() const { return target; }
        juce::String getStatusText() const { return statusText; }
        State getState() const { return state; }

        // 定期的に呼ぶ（0.1秒ごと）。nowMs はミリ秒
        void tick (double nowMs);

        // 曲ファイルへの保存・読み込み
        juce::ValueTree saveState() const;
        void loadState (const juce::ValueTree& tree);

        static constexpr double settleMs = 300.0;      // 変更が落ち着くまで待つ時間
        static constexpr double retryMs = 800.0;       // 返事がないとき合図を送り直す間隔
        static constexpr int maxRings = 4;

    private:
        void send (const LinkRequest& request, const juce::String& signature, double nowMs);
        void checkResult (double nowMs);
        void setStatus (State newState, const juce::String& text);
        // 「書き直すかどうか」を決める内容。再生で覚えたリズム音の位置は、Studio One が C-1 を読めず
        // その位置で書いたときだけ含める（読めるときは再生のたびに少しずれて、同じ内容を書き直してしまうため）
        juce::String signatureOf (const LinkRequest& request, const juce::String& target) const;

        juce::File mailbox;
        bool enabled = false;
        juce::String target;                 // 空なら選択中のトラック
        juce::String lastWrittenSignature;   // 最後に書けた内容
        juce::String failedSignature;        // 失敗した内容（変わるまで送り直さない）
        bool hasPrevRange = false;
        bool learnedMapInUse = false;        // 前回、再生で覚えた位置で書いた
        double prevStart = 0.0, prevEnd = 0.0;
        bool forceSend = false;

        juce::String pendingSignature;
        double pendingSince = 0.0;

        // 返事待ち
        juce::String waitingId, waitingSignature;
        LinkRequest waitingRequest;
        double lastRingMs = 0.0;
        int rings = 0;
        int counter = 0;

        State state = State::off;
        juce::String statusText;
    };

    // loopMIDI の「Chordeley」ポートへノート119を送る
    class LoopMidiDoorbell
    {
    public:
        juce::String ring();

    private:
        std::unique_ptr<juce::MidiOutput> output;
        int failures = 0;
    };
}
