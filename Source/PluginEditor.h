#pragma once

#include "PluginProcessor.h"
#include <juce_audio_utils/juce_audio_utils.h>

namespace chordeley
{
    // 画面の色（Chordeleyアプリのダークモードと同じ系統）
    namespace colours
    {
        const juce::Colour background  { 20, 24, 23 };
        const juce::Colour surface     { 26, 32, 31 };
        const juce::Colour border      { 52, 64, 61 };
        const juce::Colour text        { 225, 232, 230 };
        const juce::Colour muted       { 140, 170, 162 };
        const juce::Colour accent      { 108, 186, 166 };
        const juce::Colour onAccent    { 14, 28, 25 };
        const juce::Colour playing     { 236, 196, 110 };
        const juce::Colour danger      { 235, 140, 140 };
    }

    // コードを並べて表示する帯（クリックで選択）
    class ChordStrip : public juce::Component
    {
    public:
        std::function<void (int)> onSelect;

        void setChords (const std::vector<Chord>& newChords, int selected, int playing);
        void setPlayingIndex (int index);
        int getPreferredWidth() const;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;

        static constexpr int cellSize = 84;
        static constexpr int gap = 12;

    private:
        juce::Rectangle<int> cellBounds (int index) const;

        std::vector<Chord> chords;
        int selectedIndex = 0;
        int playingIndex = -1;
    };

    // ドラッグするとMIDIファイルをDAWへ渡す枠
    class MidiDragTile : public juce::Component
    {
    public:
        std::function<juce::File()> createFile;
        std::function<void (const juce::String&, bool)> onStatus;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        bool dragging = false;
    };
}

class ChordeleyEditor : public juce::AudioProcessorEditor,
                        private juce::Timer
{
public:
    explicit ChordeleyEditor (ChordeleyProcessor&);
    ~ChordeleyEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    void reloadFromProcessor();
    void pushToProcessor();
    void selectChord (int index);
    void refreshControls();
    void editSelected (const std::function<void (chordeley::Chord&)>& change);
    void setStatus (const juce::String& message, bool isError = false);

    juce::TextButton& makeButton (std::vector<std::unique_ptr<juce::TextButton>>& group,
                                  const juce::String& text, std::function<void()> onClick);

    ChordeleyProcessor& processor;
    juce::LookAndFeel_V4 lookAndFeel;

    std::vector<chordeley::Chord> chords;
    int selectedIndex = 0;
    int lastStateVersion = -1;

    // 上の段
    juce::Label titleLabel, lengthLabel, startLabel, templateLabel, statusLabel;
    juce::TextEditor titleEditor;
    juce::ComboBox lengthBox, templateBox;
    juce::Slider startBarSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> lengthAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> startBarAttachment;
    chordeley::MidiDragTile midiTile;

    // コードの帯
    juce::Viewport stripViewport;
    chordeley::ChordStrip strip;
    juce::TextButton addButton, insertButton, deleteButton;

    // ボイシング（積み上げ / 高さをそろえる）とベース音
    juce::Label voicingLabel;
    juce::ComboBox voicingBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> voicingAttachment;
    juce::ToggleButton bassToggle;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bassAttachment;
    juce::ComboBox registerBox;   // 音域（C2〜B2 / C3〜B3 / C4〜B4）
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> registerAttachment;

    // おすすめ（Chordeley アプリの推薦エンジンに問い合わせる）
    juce::Label recommendLabel, recommendInfo, adventureLabel, modelLabel;
    std::vector<std::unique_ptr<juce::TextButton>> recommendButtons;
    juce::TextButton rerollButton;
    juce::Slider adventureSlider;
    juce::ComboBox modelBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> adventureAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modelAttachment;
    std::vector<chordeley::Recommendation> shownRecommendations;
    int recommendRequestId = 0;
    bool recommendReroll = false;
    double recommendDueMs = -1.0;   // 冒険度やモデルを変えた少し後に問い合わせる（動かしている間は待つ）
    void requestRecommendations (bool reroll);
    void showRecommendations (int id, const chordeley::RecommendResult& result);
    void showRecommendInfo (const juce::String& text, bool isError);
    void applyRecommendation (int index);

    // Studio One へ自動で書く
    juce::ToggleButton linkToggle;
    juce::TextButton linkTargetButton, linkRetryButton;
    juce::Label linkStatusLabel;

    // リズム入力（コードの長さで「リズム入力」を選んだとき）
    juce::TextButton rhythmStartButton;
    juce::ComboBox rhythmPitchBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> rhythmPitchAttachment;
    bool lastRhythmMode = false;
    double lastRhythmStart = -1.0;
    void updateRhythmControls();

    // 編集ボタン
    juce::Label presetLabel;
    std::vector<std::unique_ptr<juce::TextButton>> presetButtons;
    juce::Label rootLabel, thirdLabel, fifthLabel, seventhLabel, tensionLabel;
    std::vector<std::unique_ptr<juce::TextButton>> rootButtons, thirdButtons, fifthButtons,
                                                   seventhButtons, tensionButtons;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChordeleyEditor)
};
