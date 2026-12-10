#pragma once

#include "ChordModel.h"
#include "StudioOneLink.h"
#include "Recommender.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>

/*
  Chordeley VST3 本体
  - 入力されたコード進行を、DAWの再生位置に合わせてMIDIで送る
    例：コードの長さ=1小節、開始小節=1 → 1小節目は1つ目のコード、2小節目は2つ目のコード
  - 最後のコードが終わったら止まる（繰り返さない）
  - 音は出さない。Studio Oneでは別のインストゥルメントトラックの入力に「Chordeley」を選ぶ
*/
class ChordeleyProcessor : public juce::AudioProcessor
{
public:
    static constexpr int maxChords = 512;
    static constexpr int maxRhythmNotes = 4096;

    ChordeleyProcessor();
    ~ChordeleyProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Chordeley"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ===== 画面（エディター）から使う =====
    std::vector<chordeley::Chord> getProgression() const;
    void setProgression (const std::vector<chordeley::Chord>& chords);

    juce::String getTitle() const;
    void setTitle (const juce::String& title);

    // 1コードの長さ（小節）。0.25, 0.5, 1, 2, 4 のどれか（リズム入力のときは 1）
    double getChordLengthBars() const;

    // ===== リズム入力 =====
    // Chordeley のトラックに描いた「リズム音」（例：C-1）のノート1つにつき、コードを1つ当てる
    // 例：C → G → C、リズム音が 0〜1/8、1/4〜1/2、7/8〜1小節 → C・G・C がその位置と長さで鳴る
    bool isRhythmMode() const;
    int getRhythmPitch() const;
    double getRhythmStartBeat() const { return rhythmStartBeat.load(); }   // 4分音符の拍。0 = 曲の頭
    void setRhythmStartToCursor();                                         // 今のカーソル位置を開始にする
    void setRhythmStartBeat (double beat);
    // Studio One から読み取ったリズム音の位置（曲の頭からの拍 [開始, 終了]）
    std::vector<std::pair<double, double>> getRhythmMap() const;
    void setRhythmMap (const std::vector<std::pair<double, double>>& map);
    void mergeLearnedRhythmForTest() { mergeLearnedRhythm(); }
    // リズム音の名前（Studio One の呼び方：60 = C3、12 = C-1）
    static juce::String noteName (int midiNote);

    // DAWが教えてくれるこのトラックの名前（Studio One から書き込むときに使う）
    juce::String getHostTrackName() const;
    void updateTrackProperties (const TrackProperties& properties) override;
    int getStartBar() const;
    int getVelocity() const;
    chordeley::Voicing getVoicing() const;   // 積み上げ / 高さをそろえる / なめらかにつなぐ / 広げる
    chordeley::VoicingOptions getVoicingOptions() const;   // 種類・音域・ベース音
    bool getBassNote() const;                // ルートを一番下に足すか

    // 推薦（Chordeley アプリに問い合わせる）
    chordeley::RecommendSettings getRecommendSettings() const;   // モデル・冒険度
    chordeley::RecommendClient& getRecommender();                // 画面を初めて開いたときに作る（メッセージスレッドだけで使う）

    // 再生中のコード番号（0始まり）。再生していなければ -1
    int getPlayingIndex() const { return playingIndex.load(); }

    // 曲ファイルの読み込みなどで中身が入れ替わったら増える（画面の作り直しに使う）
    int getStateVersion() const { return stateVersion.load(); }

    // MIDIファイル書き出し用：最後にDAWから受け取ったテンポと拍子
    double getHostBpm() const { return hostBpm.load(); }
    int getHostNumerator() const { return hostNumerator.load(); }
    int getHostDenominator() const { return hostDenominator.load(); }

    juce::AudioProcessorValueTreeState parameters;

    // ===== Studio One のピアノロールへ自動で書く（画面＝メッセージスレッドから使う） =====
    void setLinkEnabled (bool enabled);
    bool isLinkEnabled() const;
    void linkUseSelectedTrack();
    void linkWriteNow();
    juce::String getLinkStatus() const;
    chordeley::StudioOneLink::State getLinkState() const;
    // DAWから一度でもテンポを受け取ったか（受け取る前は書き込まない）
    bool hasHostTiming() const { return hostTimingReceived.load(); }

    static const juce::StringArray& lengthChoiceNames();
    static double lengthChoiceBars (int index);

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    void sendNotesOff (juce::MidiBuffer& midi, int sample);
    void processRhythm (juce::MidiBuffer& midi, int numSamples, double ppq, double samplesPerBeat);
    void switchToChord (juce::MidiBuffer& midi, int index, int sample);

    // 画面側が持つ進行（SpinLockで守る）
    mutable juce::SpinLock progressionLock;
    std::vector<chordeley::Chord> progression;
    juce::String title { "Chordeley" };
    int progressionVersion = 0;

    // 音を出す側（オーディオスレッド）が使う写し
    std::vector<chordeley::Chord> audioProgression;
    int audioVersion = -1;
    chordeley::VoicingOptions audioOptions;
    std::vector<std::vector<int>> audioVoiced;   // コードごとの音（進行・ボイシングが変わったときだけ決め直す）
    int currentIndex = -1;
    std::vector<int> soundingNotes;

    std::atomic<int> playingIndex { -1 };
    std::atomic<int> stateVersion { 0 };
    std::atomic<double> hostBpm { 120.0 };
    std::atomic<int> hostNumerator { 4 };
    std::atomic<int> hostDenominator { 4 };
    std::atomic<bool> hostTimingReceived { false };
    std::atomic<double> hostPpq { 0.0 };

    // リズム入力
    std::atomic<double> rhythmStartBeat { 0.0 };
    std::vector<std::pair<double, double>> rhythmMap;        // progressionLock で守る
    int rhythmMapVersion = 0;
    int rhythmStartVersion = 0;            // 開始位置を変えたら増える（鳴らす側が数え直す）
    int audioRhythmStartVersion = -1;
    std::vector<std::pair<double, double>> audioRhythmMap;   // 音を出す側の写し
    int audioRhythmVersion = -1;
    struct RhythmEvent { int sample; bool on; };
    std::vector<RhythmEvent> rhythmEvents;
    bool rhythmRunning = false;

    // 再生中に来たリズム音を覚える（Studio One から読めないときの代わり）
    // 1回の再生区間（パス）ごとに、[開始, 終了) の範囲と、その中のノートを渡す
    std::vector<std::pair<double, double>> passNotes;    // 音を出す側だけが使う
    double passStart = 0.0;
    void endRhythmPass (double passEnd);
    juce::SpinLock learnLock;
    std::vector<std::pair<double, double>> learnedNotes;  // learnLock で守る
    std::vector<std::pair<double, double>> learnedRanges;
    std::vector<std::vector<std::pair<double, double>>> learnedNotesPerPass;
    void mergeLearnedRhythm();                            // メッセージスレッドで呼ぶ
    double rhythmExpectedPpq = 0.0;
    int rhythmBase = 0, rhythmLive = 0, rhythmHeld = 0;
    juce::String hostTrackName;

    // Studio One への書き込み（0.1秒ごとに確認）
    struct LinkTimer : juce::Timer
    {
        std::function<void()> callback;
        void timerCallback() override { if (callback) callback(); }
    };
    mutable juce::CriticalSection linkLock;
    chordeley::StudioOneLink link;
    std::unique_ptr<chordeley::RecommendClient> recommender;
    chordeley::LoopMidiDoorbell doorbell;
    LinkTimer linkTimer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChordeleyProcessor)
};
