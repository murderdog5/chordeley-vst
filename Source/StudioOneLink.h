#pragma once

#include "ChordModel.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_data_structures/juce_data_structures.h>
#include <array>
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
        int chord = -1;        // 何番目のコードの音か（0から）
    };

    struct LinkRequest
    {
        double startSeconds = 0.0, endSeconds = 0.0;
        double startBeat = 0.0, endBeat = 0.0;
        double velocity = 0.7;   // 0〜1
        double secondsPerBeat = 0.5;
        double chordBeats = 0.0;   // 1コードの長さ（拍）。リズム入力では 0
        std::vector<LinkNote> notes;
        juce::String selfTrack;   // Chordeley 自身のトラック名（ここへは書かない）

        // リズム入力：位置は Studio One 側で、selfTrack のリズム音から決める
        bool rhythm = false;
        int rhythmPitch = 12;
        double rhythmStartBeat = 0.0;
        std::vector<std::vector<int>> chordPitches;   // コードごとの音。空なら休符（通常の書き込みでも、比べるために持つ）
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
        VoicingOptions voicing;   // ボイシング・音域・ベース音
    };

    // 進行と設定から、書き込む範囲とノートを作る（末尾の空白コードは書かない）
    // 例：120BPM・4/4・1コード1小節・開始1小節目・[C, G] → 0〜4秒、C を 0拍目から4拍、G を 4拍目から4拍
    LinkRequest buildLinkRequest (const std::vector<Chord>& chords, const LinkTiming& timing);

    // 変えたコードの場所だけ書き直すときの情報
    // 例：C → G → Am → F の F を Dm にした → changed = {3}、slots = {{3, 6秒, 8秒}}（120BPM・1コード1小節）
    struct LinkPartial
    {
        std::vector<int> changed;                               // 書き直すコードの番号（0から）
        std::vector<std::array<double, 3>> slots;               // 通常：{番号, 開始秒, 終了秒}
        std::vector<std::pair<double, double>> writtenRhythm;   // リズム入力：前回使ったリズム音の位置（拍）
        int span = 0;                                           // リズム入力：前回と今回の、コード数の多い方
    };

    // 前回書いた音と今回の音を比べて、違うコードの番号を返す（片方にしかない番号も含む）
    // 例：前回 [C, G, Am, F]、今回 [C, G, Am, Dm] → {3}。今回 [C, G] → {2, 3}
    std::vector<int> changedChords (const std::vector<std::vector<int>>& before,
                                    const std::vector<std::vector<int>>& after);

    // request.json の1行JSON（Studio One 側は1行しか読めない）
    // partial があれば、Studio One 側は変えたコードの場所だけ書き直す（clear は全部書き直すときに使う）
    juce::String linkRequestToJson (const LinkRequest& request, const juce::String& id,
                                    const juce::String& target,
                                    const std::vector<std::pair<double, double>>& clearRanges,
                                    const LinkPartial* partial = nullptr);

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
        // allowPartial：変えたコードの場所だけ書き直してよい（「もう一度書く」などでは全部書く）
        void send (const LinkRequest& request, const juce::String& signature, double nowMs, bool allowPartial);
        void checkResult (double nowMs);
        void setStatus (State newState, const juce::String& text);
        // 「書き直すかどうか」を決める内容。再生で覚えたリズム音の位置は、Studio One が C-1 を読めず
        // その位置で書いたときだけ含める（読めるときは再生のたびに少しずれて、同じ内容を書き直してしまうため）
        juce::String signatureOf (const LinkRequest& request, const juce::String& target) const;
        // 音の高さ以外（位置・テンポ・長さ・強さ・書き込み先）。これが前回と同じときだけ、場所ごとに書き直せる
        juce::String layoutOf (const LinkRequest& request, const juce::String& target) const;

        juce::File mailbox;
        bool enabled = false;
        juce::String target;                 // 空なら選択中のトラック
        juce::String lastWrittenSignature;   // 最後に書けた内容
        juce::String failedSignature;        // 失敗した内容（変わるまで送り直さない）
        bool hasPrevRange = false;
        bool learnedMapInUse = false;        // 前回、再生で覚えた位置で書いた
        double prevStart = 0.0, prevEnd = 0.0;
        bool forceSend = false;

        // 最後に書けた音（コードごと）と、そのときの配置。場所ごとに書き直すときに比べる
        bool hasWrittenChords = false;
        std::vector<std::vector<int>> writtenChords;
        juce::String writtenLayout;
        std::vector<std::pair<double, double>> writtenRhythm;   // リズム入力で使ったリズム音の位置（拍）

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
