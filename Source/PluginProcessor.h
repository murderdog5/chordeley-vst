#pragma once

#include "ChordModel.h"
#include "StudioOneLink.h"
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

    // 1コードの長さ（小節）。0.25, 0.5, 1, 2, 4 のどれか
    double getChordLengthBars() const;
    int getStartBar() const;
    int getVelocity() const;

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
    void switchToChord (juce::MidiBuffer& midi, int index, int sample);

    // 画面側が持つ進行（SpinLockで守る）
    mutable juce::SpinLock progressionLock;
    std::vector<chordeley::Chord> progression;
    juce::String title { "Chordeley" };
    int progressionVersion = 0;

    // 音を出す側（オーディオスレッド）が使う写し
    std::vector<chordeley::Chord> audioProgression;
    int audioVersion = -1;
    int currentIndex = -1;
    std::vector<int> soundingNotes;

    std::atomic<int> playingIndex { -1 };
    std::atomic<int> stateVersion { 0 };
    std::atomic<double> hostBpm { 120.0 };
    std::atomic<int> hostNumerator { 4 };
    std::atomic<int> hostDenominator { 4 };
    std::atomic<bool> hostTimingReceived { false };

    // Studio One への書き込み（0.1秒ごとに確認）
    struct LinkTimer : juce::Timer
    {
        std::function<void()> callback;
        void timerCallback() override { if (callback) callback(); }
    };
    mutable juce::CriticalSection linkLock;
    chordeley::StudioOneLink link;
    chordeley::LoopMidiDoorbell doorbell;
    LinkTimer linkTimer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChordeleyProcessor)
};
