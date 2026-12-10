#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace chordeley;

const juce::StringArray& ChordeleyProcessor::lengthChoiceNames()
{
    static const juce::StringArray names { "1/4", "1/2", "1", "2", "4" };
    return names;
}

double ChordeleyProcessor::lengthChoiceBars (int index)
{
    static const double bars[] = { 0.25, 0.5, 1.0, 2.0, 4.0 };
    return bars[juce::jlimit (0, 4, index)];
}

juce::AudioProcessorValueTreeState::ParameterLayout ChordeleyProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "length", 1 }, "Chord Length (bars)", lengthChoiceNames(), 2));
    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { "startBar", 1 }, "Start Bar", 1, 999, 1));
    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { "velocity", 1 }, "Velocity", 1, 127, 90));
    return layout;
}

ChordeleyProcessor::ChordeleyProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, nullptr, "Chordeley", createLayout())
{
    // 最初はカノン進行を入れておく
    progression = templates().front().chords;
    audioProgression.reserve (maxChords);
    soundingNotes.reserve (128);

    link.readSource = [this] (std::vector<Chord>& chords, LinkTiming& timing)
    {
        if (! hasHostTiming())
            return false;
        chords = getProgression();
        timing.chordBars = getChordLengthBars();
        timing.startBar = getStartBar();
        timing.velocity = getVelocity();
        timing.bpm = getHostBpm();
        timing.numerator = getHostNumerator();
        timing.denominator = getHostDenominator();
        return true;
    };
    link.ringDoorbell = [this] { return doorbell.ring(); };
    linkTimer.callback = [this]
    {
        const juce::ScopedLock lock (linkLock);
        link.tick (juce::Time::getMillisecondCounterHiRes());
    };
    linkTimer.startTimer (100);
}

ChordeleyProcessor::~ChordeleyProcessor()
{
    linkTimer.stopTimer();
}

void ChordeleyProcessor::setLinkEnabled (bool enabled)
{
    const juce::ScopedLock lock (linkLock);
    link.setEnabled (enabled);
}

bool ChordeleyProcessor::isLinkEnabled() const
{
    const juce::ScopedLock lock (linkLock);
    return link.isEnabled();
}

void ChordeleyProcessor::linkUseSelectedTrack()
{
    const juce::ScopedLock lock (linkLock);
    link.setEnabled (true);
    link.useSelectedTrack();
}

void ChordeleyProcessor::linkWriteNow()
{
    const juce::ScopedLock lock (linkLock);
    link.writeNow();
}

juce::String ChordeleyProcessor::getLinkStatus() const
{
    const juce::ScopedLock lock (linkLock);
    if (! link.isEnabled())
        return {};
    auto text = link.getStatusText();
    if (link.getState() == StudioOneLink::State::idle)
        text = link.getTargetName().isEmpty()
                 ? juce::String::fromUTF8 ("書き込み先：未定（トラックを選んで「選択中のトラックへ」）")
                 : juce::String::fromUTF8 ("書き込み先：「") + link.getTargetName() + juce::String::fromUTF8 ("」");
    return text;
}

StudioOneLink::State ChordeleyProcessor::getLinkState() const
{
    const juce::ScopedLock lock (linkLock);
    return link.getState();
}

bool ChordeleyProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void ChordeleyProcessor::prepareToPlay (double, int)
{
    currentIndex = -1;
    soundingNotes.clear();
}

double ChordeleyProcessor::getChordLengthBars() const
{
    return lengthChoiceBars ((int) *parameters.getRawParameterValue ("length"));
}

int ChordeleyProcessor::getStartBar() const
{
    return (int) *parameters.getRawParameterValue ("startBar");
}

int ChordeleyProcessor::getVelocity() const
{
    return (int) *parameters.getRawParameterValue ("velocity");
}

std::vector<Chord> ChordeleyProcessor::getProgression() const
{
    const juce::SpinLock::ScopedLockType lock (progressionLock);
    return progression;
}

void ChordeleyProcessor::setProgression (const std::vector<Chord>& chords)
{
    const juce::SpinLock::ScopedLockType lock (progressionLock);
    progression.assign (chords.begin(), chords.begin() + (long) juce::jmin ((int) chords.size(), maxChords));
    ++progressionVersion;
}

juce::String ChordeleyProcessor::getTitle() const
{
    const juce::SpinLock::ScopedLockType lock (progressionLock);
    return title;
}

void ChordeleyProcessor::setTitle (const juce::String& newTitle)
{
    const juce::SpinLock::ScopedLockType lock (progressionLock);
    title = newTitle;
}

void ChordeleyProcessor::sendNotesOff (juce::MidiBuffer& midi, int sample)
{
    for (auto n : soundingNotes)
        midi.addEvent (juce::MidiMessage::noteOff (1, n), sample);
    soundingNotes.clear();
}

// 番号 index のコードに切り替える（前の音を止めて、新しい音を鳴らす）
void ChordeleyProcessor::switchToChord (juce::MidiBuffer& midi, int index, int sample)
{
    sendNotesOff (midi, sample);
    currentIndex = index;
    playingIndex.store (index);

    if (index < 0 || index >= (int) audioProgression.size())
        return;

    const auto velocity = (juce::uint8) juce::jlimit (1, 127, getVelocity());
    for (auto n : chordToNotes (audioProgression[(size_t) index]))
    {
        midi.addEvent (juce::MidiMessage::noteOn (1, n, velocity), sample);
        soundingNotes.push_back (n);
    }
}

void ChordeleyProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    midi.clear();   // 入ってきたMIDIは使わない

    // 画面で変えた進行を写す（取れなければ前回のまま）
    bool edited = false;
    {
        const juce::SpinLock::ScopedTryLockType lock (progressionLock);
        if (lock.isLocked() && audioVersion != progressionVersion)
        {
            audioProgression.assign (progression.begin(), progression.end());
            audioVersion = progressionVersion;
            edited = true;
        }
    }

    const int numSamples = buffer.getNumSamples();
    auto* hostPlayHead = getPlayHead();
    auto position = hostPlayHead != nullptr ? hostPlayHead->getPosition() : std::optional<juce::AudioPlayHead::PositionInfo>();

    if (position.hasValue())
    {
        if (auto bpm = position->getBpm())
        {
            hostBpm.store (*bpm);
            hostTimingReceived.store (true);
        }
        if (auto ts = position->getTimeSignature())
        {
            hostNumerator.store (ts->numerator);
            hostDenominator.store (ts->denominator);
        }
    }

    const bool playing = position.hasValue() && position->getIsPlaying() && position->getPpqPosition().hasValue();
    if (! playing || numSamples <= 0)
    {
        if (! soundingNotes.empty())
            sendNotesOff (midi, 0);
        currentIndex = -1;
        playingIndex.store (-1);
        return;
    }

    const double ppq = *position->getPpqPosition();
    const double bpm = juce::jmax (1.0, position->getBpm().orFallback (120.0));
    const auto ts = position->getTimeSignature().orFallback (juce::AudioPlayHead::TimeSignature {});
    const double beatsPerBar = ts.numerator * 4.0 / juce::jmax (1, ts.denominator);
    const double chordBeats = getChordLengthBars() * beatsPerBar;
    const double startPpq = (getStartBar() - 1) * beatsPerBar;
    const double samplesPerBeat = getSampleRate() * 60.0 / bpm;
    const double blockEndPpq = ppq + numSamples / samplesPerBeat;
    const int count = (int) audioProgression.size();
    constexpr double eps = 1e-7;

    // 位置 p で鳴らすコードの番号。開始前は -1、最後のコードの後は count
    auto indexAt = [&] (double p)
    {
        if (p < startPpq - eps)
            return -1;
        const int i = (int) std::floor ((p - startPpq) / chordBeats + eps);
        return juce::jmin (i, count);
    };

    // ブロックの頭：位置が飛んだ（再生開始・ループ・移動）ときや、鳴っているコードが編集されたとき
    int index = indexAt (ppq);
    if (index != currentIndex)
    {
        switchToChord (midi, index, 0);
    }
    else if (edited && index >= 0 && index < count)
    {
        if (chordToNotes (audioProgression[(size_t) index]) != soundingNotes)
            switchToChord (midi, index, 0);
    }

    // ブロックの途中でコードの境目をまたぐとき
    for (int guard = 0; guard < 4096; ++guard)
    {
        double boundary;
        if (index < 0)
            boundary = startPpq;
        else if (index < count)
            boundary = startPpq + (index + 1) * chordBeats;
        else
            break;

        if (boundary >= blockEndPpq - eps)
            break;

        const int sample = juce::jlimit (0, numSamples - 1, (int) std::round ((boundary - ppq) * samplesPerBeat));
        index = indexAt (boundary + eps * 10);
        switchToChord (midi, index, sample);
    }
}

void ChordeleyProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = parameters.copyState();

    juce::Array<juce::var> list;
    for (auto& c : getProgression())
        list.add (chordToVar (c));

    state.setProperty ("progression", juce::JSON::toString (juce::var (list), true), nullptr);
    state.setProperty ("title", getTitle(), nullptr);
    {
        const juce::ScopedLock lock (linkLock);
        state.removeChild (state.getChildWithName ("StudioOneLink"), nullptr);
        state.appendChild (link.saveState(), nullptr);
    }

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void ChordeleyProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (parameters.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    parameters.replaceState (state);

    std::vector<Chord> chords;
    auto parsed = juce::JSON::parse (state.getProperty ("progression").toString());
    if (auto* arr = parsed.getArray())
        for (auto& v : *arr)
            chords.push_back (chordFromVar (v));

    setProgression (chords);
    setTitle (state.getProperty ("title", "Chordeley").toString());
    {
        const juce::ScopedLock lock (linkLock);
        link.loadState (state.getChildWithName ("StudioOneLink"));
    }
    ++stateVersion;
}

juce::AudioProcessorEditor* ChordeleyProcessor::createEditor()
{
    return new ChordeleyEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ChordeleyProcessor();
}
