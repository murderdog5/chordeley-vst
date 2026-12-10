#include "PluginEditor.h"
#include "MidiExport.h"

using namespace chordeley;

static juce::String jp (const char* utf8) { return juce::String (juce::CharPointer_UTF8 (utf8)); }

// ===================== ChordStrip =====================

void ChordStrip::setChords (const std::vector<Chord>& newChords, int selected, int playing)
{
    chords = newChords;
    selectedIndex = selected;
    playingIndex = playing;
    setSize (getPreferredWidth(), getHeight());
    repaint();
}

void ChordStrip::setPlayingIndex (int index)
{
    if (index != playingIndex)
    {
        playingIndex = index;
        repaint();
    }
}

int ChordStrip::getPreferredWidth() const
{
    return gap + (int) chords.size() * (cellSize + gap);
}

juce::Rectangle<int> ChordStrip::cellBounds (int index) const
{
    return { gap + index * (cellSize + gap), (getHeight() - cellSize) / 2, cellSize, cellSize };
}

void ChordStrip::paint (juce::Graphics& g)
{
    for (int i = 0; i < (int) chords.size(); ++i)
    {
        auto r = cellBounds (i).toFloat();
        const bool selected = i == selectedIndex;
        const bool isPlaying = i == playingIndex;

        g.setColour (selected ? colours::accent : colours::surface);
        g.fillRoundedRectangle (r, 14.0f);

        g.setColour (isPlaying ? colours::playing : colours::accent);
        g.drawRoundedRectangle (r.reduced (1.5f), 14.0f, isPlaying ? 4.0f : 2.0f);

        // 何番目か（左上の小さい数字）
        g.setColour (selected ? colours::onAccent : colours::muted);
        g.setFont (juce::FontOptions (11.0f));
        g.drawText (juce::String (i + 1), r.reduced (8.0f, 5.0f), juce::Justification::topLeft);

        auto label = chordLabel (chords[(size_t) i]);
        g.setColour (selected ? colours::onAccent : colours::text);
        g.setFont (juce::FontOptions (label.length() > 6 ? 15.0f : 24.0f));
        g.drawFittedText (label.isEmpty() ? juce::String ("-") : label,
                          r.reduced (6.0f).toNearestInt(), juce::Justification::centred, 2);
    }
}

void ChordStrip::mouseDown (const juce::MouseEvent& e)
{
    for (int i = 0; i < (int) chords.size(); ++i)
        if (cellBounds (i).contains (e.getPosition()))
        {
            if (onSelect)
                onSelect (i);
            return;
        }
}

// ===================== MidiDragTile =====================

void MidiDragTile::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2.0f);
    g.setColour (colours::accent.withAlpha (dragging ? 0.30f : 0.12f));
    g.fillRoundedRectangle (r, 10.0f);

    juce::Path outline;
    outline.addRoundedRectangle (r, 10.0f);
    juce::Path dashed;
    const float dashes[] = { 6.0f, 4.0f };
    juce::PathStrokeType (2.0f).createDashedStroke (dashed, outline, dashes, 2);
    g.setColour (colours::accent);
    g.fillPath (dashed);

    g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    g.drawText ("MIDI", r.removeFromTop (r.getHeight() * 0.62f), juce::Justification::centredBottom);
    g.setColour (colours::muted);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText (jp ("DAWへドラッグ"), r, juce::Justification::centredTop);
}

void MidiDragTile::mouseDown (const juce::MouseEvent&)
{
    dragging = false;
}

void MidiDragTile::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || e.getDistanceFromDragStart() < 5 || ! createFile)
        return;

    auto file = createFile();
    if (! file.existsAsFile())
    {
        if (onStatus) onStatus (jp ("書き出すコードがありません"), true);
        return;
    }

    dragging = true;
    repaint();
    if (onStatus) onStatus (jp ("ドラッグ中：") + file.getFileName(), false);

    juce::Component::SafePointer<MidiDragTile> safeThis (this);
    juce::DragAndDropContainer::performExternalDragDropOfFiles (
        { file.getFullPathName() }, false, this,
        [safeThis]
        {
            if (safeThis == nullptr) return;
            safeThis->dragging = false;
            safeThis->repaint();
            if (safeThis->onStatus) safeThis->onStatus (jp ("MIDIを渡しました"), false);
        });
}

void MidiDragTile::mouseUp (const juce::MouseEvent&)
{
    dragging = false;
    repaint();
}

// ===================== ChordeleyEditor =====================

juce::TextButton& ChordeleyEditor::makeButton (std::vector<std::unique_ptr<juce::TextButton>>& group,
                                               const juce::String& text, std::function<void()> onClick)
{
    auto button = std::make_unique<juce::TextButton> (text);
    button->setClickingTogglesState (false);
    button->onClick = std::move (onClick);
    addAndMakeVisible (*button);
    group.push_back (std::move (button));
    return *group.back();
}

ChordeleyEditor::ChordeleyEditor (ChordeleyProcessor& p)
    : AudioProcessorEditor (&p), processor (p)
{
    // 見た目
#if JUCE_WINDOWS
    lookAndFeel.setDefaultSansSerifTypefaceName ("Yu Gothic UI");
#endif
    auto& lf = lookAndFeel;
    lf.setColour (juce::ResizableWindow::backgroundColourId, colours::background);
    lf.setColour (juce::TextButton::buttonColourId, colours::surface);
    lf.setColour (juce::TextButton::buttonOnColourId, colours::accent);
    lf.setColour (juce::TextButton::textColourOffId, colours::text);
    lf.setColour (juce::TextButton::textColourOnId, colours::onAccent);
    lf.setColour (juce::ComboBox::backgroundColourId, colours::surface);
    lf.setColour (juce::ComboBox::outlineColourId, colours::border);
    lf.setColour (juce::ComboBox::textColourId, colours::text);
    lf.setColour (juce::ComboBox::arrowColourId, colours::accent);
    lf.setColour (juce::PopupMenu::backgroundColourId, colours::surface);
    lf.setColour (juce::PopupMenu::textColourId, colours::text);
    lf.setColour (juce::PopupMenu::highlightedBackgroundColourId, colours::accent);
    lf.setColour (juce::PopupMenu::highlightedTextColourId, colours::onAccent);
    lf.setColour (juce::TextEditor::backgroundColourId, colours::surface);
    lf.setColour (juce::TextEditor::outlineColourId, colours::border);
    lf.setColour (juce::TextEditor::focusedOutlineColourId, colours::accent);
    lf.setColour (juce::TextEditor::textColourId, colours::text);
    lf.setColour (juce::Label::textColourId, colours::muted);
    lf.setColour (juce::Slider::textBoxTextColourId, colours::text);
    lf.setColour (juce::Slider::textBoxBackgroundColourId, colours::surface);
    lf.setColour (juce::Slider::textBoxOutlineColourId, colours::border);
    setLookAndFeel (&lookAndFeel);

    auto setupLabel = [this] (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::FontOptions (13.0f));
        addAndMakeVisible (label);
    };

    // ----- 上の段 -----
    setupLabel (titleLabel, jp ("タイトル"));
    titleEditor.setFont (juce::FontOptions (16.0f));
    titleEditor.setText (processor.getTitle(), false);
    titleEditor.onTextChange = [this] { processor.setTitle (titleEditor.getText()); };
    addAndMakeVisible (titleEditor);

    setupLabel (lengthLabel, jp ("コードの長さ"));
    {
        int id = 1;
        for (auto& name : ChordeleyProcessor::lengthChoiceNames())
            lengthBox.addItem (name == "rhythm" ? jp ("リズム入力") : name + jp (" 小節"), id++);
    }
    addAndMakeVisible (lengthBox);
    lengthAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.parameters, "length", lengthBox);

    setupLabel (startLabel, jp ("開始小節"));
    startBarSlider.setSliderStyle (juce::Slider::IncDecButtons);
    startBarSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 48, 26);
    addAndMakeVisible (startBarSlider);
    startBarAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.parameters, "startBar", startBarSlider);

    // リズム入力：開始位置（カーソル）とリズム音
    rhythmStartButton.setTooltip (jp ("今のカーソル位置を開始にします。ここから後のリズム音に、1つ目のコードから順に当てます"));
    rhythmStartButton.onClick = [this]
    {
        processor.setRhythmStartToCursor();
        updateRhythmControls();
        processor.linkWriteNow();   // 書き込み先が決まっていればすぐ書く
    };
    addChildComponent (rhythmStartButton);

    for (int n = 0; n <= 127; ++n)
        rhythmPitchBox.addItem (ChordeleyProcessor::noteName (n), n + 1);
    rhythmPitchBox.setTooltip (jp ("長さを決めるのに使う音（Chordeley のトラックに描く）"));
    addChildComponent (rhythmPitchBox);
    rhythmPitchAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.parameters, "rhythmPitch", rhythmPitchBox);

    // ボイシング：積み上げ（ルートから上へ）/ 高さをそろえる（C2〜B2 の1オクターブに入れる）
    setupLabel (voicingLabel, jp ("ボイシング"));
    voicingLabel.setJustificationType (juce::Justification::centredRight);
    voicingBox.addItem (jp ("積み上げ"), 1);
    voicingBox.addItem (jp ("高さをそろえる"), 2);
    voicingBox.setTooltip (jp ("積み上げ：ルートから上に積む（Am = A2 C3 E3）\n"
                               "高さをそろえる：どのコードも C2〜B2 に入れる（Am = C2 E2 A2）"));
    addAndMakeVisible (voicingBox);
    voicingAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.parameters, "voicing", voicingBox);

    setupLabel (templateLabel, jp ("テンプレート"));
    templateBox.setTextWhenNothingSelected (jp ("選んで置き換え"));
    {
        int id = 1;
        for (auto& t : templates())
            templateBox.addItem (t.name, id++);
    }
    templateBox.onChange = [this]
    {
        const int index = templateBox.getSelectedItemIndex();
        if (index < 0) return;
        chords = templates()[(size_t) index].chords;
        selectedIndex = 0;
        pushToProcessor();
        templateBox.setSelectedId (0, juce::dontSendNotification);
        setStatus (templates()[(size_t) index].name + jp (" に置き換えました"));
    };
    addAndMakeVisible (templateBox);

    midiTile.createFile = [this]
    {
        MidiExportSettings s;
        s.title = processor.getTitle();
        s.chordBeats = processor.getChordLengthBars() * processor.getHostNumerator() * 4.0
                       / juce::jmax (1, processor.getHostDenominator());
        s.bpm = processor.getHostBpm();
        s.numerator = processor.getHostNumerator();
        s.denominator = processor.getHostDenominator();
        s.velocity = processor.getVelocity();
        s.voicing = processor.getVoicing();

        // リズム入力：Studio One から読んだリズム音の位置で並べる
        if (processor.isRhythmMode())
        {
            const double start = processor.getRhythmStartBeat();
            double first = -1.0;
            for (auto& r : processor.getRhythmMap())
            {
                if (r.first < start - 1e-3) continue;
                if (first < 0.0) first = r.first;
                s.timings.push_back ({ r.first - first, r.second - r.first });
            }
            if (s.timings.empty())
            {
                setStatus (jp ("リズム音の位置がまだ分かりません（先に Studio One へ反映してください）"), true);
                return juce::File();
            }
        }

        bool hasChord = false;
        for (auto& c : chords) hasChord = hasChord || ! c.isBlank();
        return hasChord ? writeProgressionToTempFile (chords, s) : juce::File();
    };
    midiTile.onStatus = [this] (const juce::String& message, bool isError) { setStatus (message, isError); };
    addAndMakeVisible (midiTile);

    statusLabel.setFont (juce::FontOptions (12.0f));
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    // ----- コードの帯 -----
    strip.onSelect = [this] (int index) { selectChord (index); };
    stripViewport.setViewedComponent (&strip, false);
    stripViewport.setScrollBarsShown (false, true);
    addAndMakeVisible (stripViewport);

    addButton.setButtonText (jp ("＋ 後ろに追加"));
    addButton.onClick = [this]
    {
        if ((int) chords.size() >= ChordeleyProcessor::maxChords) return;
        const int at = chords.empty() ? 0 : selectedIndex + 1;
        Chord blank;
        chords.insert (chords.begin() + at, blank);
        selectedIndex = at;
        pushToProcessor();
    };
    addAndMakeVisible (addButton);

    insertButton.setButtonText (jp ("＋ 前に追加"));
    insertButton.onClick = [this]
    {
        if ((int) chords.size() >= ChordeleyProcessor::maxChords) return;
        const int at = chords.empty() ? 0 : selectedIndex;
        Chord blank;
        chords.insert (chords.begin() + at, blank);
        selectedIndex = at;
        pushToProcessor();
    };
    addAndMakeVisible (insertButton);

    deleteButton.setButtonText (jp ("選択中を削除"));
    deleteButton.setColour (juce::TextButton::textColourOffId, colours::danger);
    deleteButton.onClick = [this]
    {
        if (chords.empty()) return;
        chords.erase (chords.begin() + selectedIndex);
        selectedIndex = juce::jlimit (0, juce::jmax (0, (int) chords.size() - 1), selectedIndex);
        pushToProcessor();
    };
    addAndMakeVisible (deleteButton);

    // ----- 編集ボタン -----
    setupLabel (rootLabel, "Root");
    for (int i = 0; i < 12; ++i)
        makeButton (rootButtons, rootNames()[i], [this, i] { editSelected ([i] (Chord& c) { c.root = i; }); });

    setupLabel (presetLabel, jp ("よく使う"));
    for (auto& preset : presets())
    {
        const Preset* p = &preset;
        makeButton (presetButtons, preset.label, [this, p] { editSelected ([p] (Chord& c) { applyPreset (c, *p); }); });
    }

    setupLabel (thirdLabel, "Third");
    const char* thirdNames[] = { "maj", "min", "sus2", "sus4", "no3rd" };
    for (int i = 0; i < 5; ++i)
        makeButton (thirdButtons, thirdNames[i], [this, i] { editSelected ([i] (Chord& c) { c.third = (Third) i; }); });

    setupLabel (fifthLabel, "Fifth");
    const char* fifthNames[] = { "perfect", "b5", "#5" };
    for (int i = 0; i < 3; ++i)
        makeButton (fifthButtons, fifthNames[i], [this, i] { editSelected ([i] (Chord& c) { c.fifth = (Fifth) i; }); });

    setupLabel (seventhLabel, "Seventh");
    const char* seventhNames[] = { "none", "7", "maj7" };
    for (int i = 0; i < 3; ++i)
        makeButton (seventhButtons, seventhNames[i], [this, i] { editSelected ([i] (Chord& c) { c.seventh = (Seventh) i; }); });

    setupLabel (tensionLabel, "Tension");
    // 表示順はアプリと同じ（9, 11, 13, b9, #9, #11, b13）
    const Tension order[] = { t9, t11, t13, b9, s9, s11, b13 };
    for (auto t : order)
        makeButton (tensionButtons, tensionNames()[t], [this, t] { editSelected ([t] (Chord& c) { c.toggleTension (t); }); })
            .getProperties().set ("tension", (int) t);

    // ----- Studio One へ自動で書く -----
    linkToggle.setButtonText (jp ("Studio One に反映"));
    linkToggle.setColour (juce::ToggleButton::textColourId, colours::text);
    linkToggle.setColour (juce::ToggleButton::tickColourId, colours::accent);
    linkToggle.setToggleState (processor.isLinkEnabled(), juce::dontSendNotification);
    linkToggle.onClick = [this] { processor.setLinkEnabled (linkToggle.getToggleState()); };
    addAndMakeVisible (linkToggle);

    linkTargetButton.setButtonText (jp ("選択中のトラックへ"));
    linkTargetButton.setTooltip (jp ("Studio One で選んでいるトラックを書き込み先にして、すぐ書きます"));
    linkTargetButton.onClick = [this]
    {
        processor.linkUseSelectedTrack();
        linkToggle.setToggleState (true, juce::dontSendNotification);
    };
    addAndMakeVisible (linkTargetButton);

    linkRetryButton.setButtonText (jp ("もう一度書く"));
    linkRetryButton.onClick = [this] { processor.linkWriteNow(); };
    addAndMakeVisible (linkRetryButton);

    linkStatusLabel.setFont (juce::FontOptions (12.0f));
    linkStatusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (linkStatusLabel);

    setResizable (true, true);
    setResizeLimits (760, 520, 2000, 980);
    setSize (920, 552);

    reloadFromProcessor();
    updateRhythmControls();
    startTimerHz (30);
}

ChordeleyEditor::~ChordeleyEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void ChordeleyEditor::reloadFromProcessor()
{
    chords = processor.getProgression();
    selectedIndex = juce::jlimit (0, juce::jmax (0, (int) chords.size() - 1), selectedIndex);
    titleEditor.setText (processor.getTitle(), false);
    lastStateVersion = processor.getStateVersion();
    strip.setChords (chords, selectedIndex, processor.getPlayingIndex());
    refreshControls();
}

void ChordeleyEditor::pushToProcessor()
{
    processor.setProgression (chords);
    strip.setChords (chords, selectedIndex, processor.getPlayingIndex());
    refreshControls();

    // 選択中のセルが見えるようにする
    auto cell = juce::Rectangle<int> (ChordStrip::gap + selectedIndex * (ChordStrip::cellSize + ChordStrip::gap), 0,
                                      ChordStrip::cellSize, 1);
    auto view = stripViewport.getViewArea();
    if (cell.getX() < view.getX() || cell.getRight() > view.getRight())
        stripViewport.setViewPosition (juce::jmax (0, cell.getCentreX() - view.getWidth() / 2), 0);
}

void ChordeleyEditor::selectChord (int index)
{
    selectedIndex = index;
    strip.setChords (chords, selectedIndex, processor.getPlayingIndex());
    refreshControls();
}

void ChordeleyEditor::editSelected (const std::function<void (Chord&)>& change)
{
    if (chords.empty())
    {
        chords.push_back (Chord());
        selectedIndex = 0;
    }

    auto& chord = chords[(size_t) selectedIndex];
    change (chord);
    if (chord.root < 0)
        chord.root = 0;   // ルートが空のまま他を押したら C にする
    pushToProcessor();
}

void ChordeleyEditor::refreshControls()
{
    const bool has = ! chords.empty();
    const Chord chord = has ? chords[(size_t) selectedIndex] : Chord();

    for (int i = 0; i < 12; ++i)
        rootButtons[(size_t) i]->setToggleState (chord.root == i, juce::dontSendNotification);
    for (int i = 0; i < 5; ++i)
        thirdButtons[(size_t) i]->setToggleState (! chord.isBlank() && (int) chord.third == i, juce::dontSendNotification);
    for (int i = 0; i < 3; ++i)
        fifthButtons[(size_t) i]->setToggleState (! chord.isBlank() && (int) chord.fifth == i, juce::dontSendNotification);
    for (int i = 0; i < 3; ++i)
        seventhButtons[(size_t) i]->setToggleState (! chord.isBlank() && (int) chord.seventh == i, juce::dontSendNotification);
    for (auto& b : tensionButtons)
        b->setToggleState (chord.hasTension ((Tension) (int) b->getProperties()["tension"]), juce::dontSendNotification);

    deleteButton.setEnabled (has);

    for (size_t i = 0; i < presetButtons.size(); ++i)
        presetButtons[i]->setToggleState (has && matchesPreset (chord, presets()[i]), juce::dontSendNotification);
}

void ChordeleyEditor::updateRhythmControls()
{
    const bool rhythm = processor.isRhythmMode();
    const double start = processor.getRhythmStartBeat();
    if (rhythm == lastRhythmMode && start == lastRhythmStart)
        return;

    const bool modeChanged = rhythm != lastRhythmMode;
    lastRhythmMode = rhythm;
    lastRhythmStart = start;

    // 例：4/4 で 9拍目 → 「3小節目 1拍」
    const double beatsPerBar = processor.getHostNumerator() * 4.0 / juce::jmax (1, processor.getHostDenominator());
    const int bar = (int) std::floor (start / beatsPerBar + 1e-9);
    const double beatInBar = start - bar * beatsPerBar + 1.0;
    rhythmStartButton.setButtonText (jp ("カーソル位置から（") + juce::String (bar + 1) + jp ("小節目 ")
                                     + juce::String (beatInBar, std::abs (beatInBar - std::round (beatInBar)) < 1e-6 ? 0 : 2)
                                     + jp ("拍）"));

    rhythmStartButton.setVisible (rhythm);
    rhythmPitchBox.setVisible (rhythm);
    startBarSlider.setVisible (! rhythm);
    startLabel.setText (rhythm ? jp ("リズム開始") : jp ("開始小節"), juce::dontSendNotification);
    if (modeChanged)
        resized();
}

void ChordeleyEditor::setStatus (const juce::String& message, bool isError)
{
    statusLabel.setColour (juce::Label::textColourId, isError ? colours::danger : colours::muted);
    statusLabel.setText (message, juce::dontSendNotification);
}

void ChordeleyEditor::timerCallback()
{
    if (processor.getStateVersion() != lastStateVersion)
        reloadFromProcessor();

    strip.setPlayingIndex (processor.getPlayingIndex());
    updateRhythmControls();

    const bool linkOn = processor.isLinkEnabled();
    if (linkToggle.getToggleState() != linkOn)
        linkToggle.setToggleState (linkOn, juce::dontSendNotification);
    linkRetryButton.setEnabled (linkOn);

    const auto linkState = processor.getLinkState();
    const auto linkText = processor.getLinkStatus();
    linkStatusLabel.setColour (juce::Label::textColourId,
                               linkState == chordeley::StudioOneLink::State::failed ? colours::danger
                               : linkState == chordeley::StudioOneLink::State::done ? colours::accent
                                                                                    : colours::muted);
    if (linkStatusLabel.getText() != linkText)
        linkStatusLabel.setText (linkText, juce::dontSendNotification);
}

void ChordeleyEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    g.setColour (colours::border);
    g.drawHorizontalLine (78, 0.0f, (float) getWidth());
    g.drawHorizontalLine (getHeight() - 10 - 32 - 4, 0.0f, (float) getWidth());
}

void ChordeleyEditor::resized()
{
    auto area = getLocalBounds().reduced (14, 10);

    // ----- いちばん下：Studio One へ自動で書く -----
    auto linkRow = area.removeFromBottom (32);
    area.removeFromBottom (6);
    linkToggle.setBounds (linkRow.removeFromLeft (170));
    linkTargetButton.setBounds (linkRow.removeFromLeft (150).reduced (0, 2));
    linkRow.removeFromLeft (8);
    linkRetryButton.setBounds (linkRow.removeFromLeft (110).reduced (0, 2));
    linkRow.removeFromLeft (12);
    linkStatusLabel.setBounds (linkRow);

    // ----- 上の段 -----
    auto top = area.removeFromTop (60);
    midiTile.setBounds (top.removeFromRight (110).reduced (0, 2));
    top.removeFromRight (14);

    auto column = [&top] (int width) { auto c = top.removeFromLeft (width); top.removeFromLeft (12); return c; };

    auto titleCol = column (juce::jmax (120, top.getWidth() - 3 * 150 - 36 - 20 - (processor.isRhythmMode() ? 146 : 0)));
    titleLabel.setBounds (titleCol.removeFromTop (20));
    titleEditor.setBounds (titleCol.removeFromTop (32));

    const bool rhythm = processor.isRhythmMode();
    auto lengthCol = column (rhythm ? 196 : 130);
    lengthLabel.setBounds (lengthCol.removeFromTop (20));
    auto lengthRow = lengthCol.removeFromTop (32);
    if (rhythm)
    {
        rhythmPitchBox.setBounds (lengthRow.removeFromRight (70));
        lengthRow.removeFromRight (6);
    }
    lengthBox.setBounds (lengthRow);

    auto startCol = column (rhythm ? 210 : 130);
    startLabel.setBounds (startCol.removeFromTop (20));
    auto startRow = startCol.removeFromTop (32);
    startBarSlider.setBounds (startRow);
    rhythmStartButton.setBounds (startRow);

    auto templateCol = column (150);
    templateLabel.setBounds (templateCol.removeFromTop (20));
    templateBox.setBounds (templateCol.removeFromTop (32));

    area.removeFromTop (14);

    // ----- コードの帯 -----
    auto stripRow = area.removeFromTop (ChordStrip::cellSize + 30);
    stripViewport.setBounds (stripRow);
    strip.setSize (juce::jmax (strip.getPreferredWidth(), stripRow.getWidth()), ChordStrip::cellSize + 16);

    auto actionRow = area.removeFromTop (34);
    // 狭い画面ではボタンを縮める（例：幅 920 → 130、最小の 760 → 約 105）
    const int buttonWidth = juce::jlimit (90, 130, (actionRow.getWidth() - 160 - 16 - 16 - 76 - 6 - 130 - 12) / 3);
    addButton.setBounds (actionRow.removeFromLeft (buttonWidth).reduced (0, 2));
    actionRow.removeFromLeft (8);
    insertButton.setBounds (actionRow.removeFromLeft (buttonWidth).reduced (0, 2));
    actionRow.removeFromLeft (8);
    deleteButton.setBounds (actionRow.removeFromLeft (buttonWidth).reduced (0, 2));
    actionRow.removeFromLeft (16);
    voicingLabel.setBounds (actionRow.removeFromLeft (76));
    actionRow.removeFromLeft (6);
    voicingBox.setBounds (actionRow.removeFromLeft (130).reduced (0, 2));
    actionRow.removeFromLeft (12);
    statusLabel.setBounds (actionRow);

    area.removeFromTop (10);

    // ----- 編集ボタン（ラベル＋ボタンの行） -----
    auto layoutRow = [&area] (juce::Label& label, std::vector<std::unique_ptr<juce::TextButton>>& buttons, int buttonWidth)
    {
        auto row = area.removeFromTop (34);
        area.removeFromTop (6);
        label.setBounds (row.removeFromLeft (70));
        for (auto& b : buttons)
        {
            b->setBounds (row.removeFromLeft (buttonWidth).reduced (2, 2));
        }
    };

    layoutRow (presetLabel, presetButtons, juce::jlimit (40, 64, (area.getWidth() - 70) / 16));
    const int rootWidth = juce::jlimit (40, 70, (area.getWidth() - 70) / 12);
    layoutRow (rootLabel, rootButtons, rootWidth);
    layoutRow (thirdLabel, thirdButtons, 76);
    layoutRow (fifthLabel, fifthButtons, 76);
    layoutRow (seventhLabel, seventhButtons, 76);
    layoutRow (tensionLabel, tensionButtons, 60);
}
