#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace chordeley;

const juce::StringArray& ChordeleyProcessor::lengthChoiceNames()
{
    static const juce::StringArray names { "1/4", "1/2", "1", "2", "4", "rhythm" };
    return names;
}

double ChordeleyProcessor::lengthChoiceBars (int index)
{
    static const double bars[] = { 0.25, 0.5, 1.0, 2.0, 4.0 };
    return index == 5 ? 1.0 : bars[juce::jlimit (0, 4, index)];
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
    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { "rhythmPitch", 1 }, "Rhythm Note", 0, 127, 12));   // 12 = C-1（Studio One の呼び方）
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "voicing", 1 }, "Voicing", juce::StringArray { "Stack", "Close", "Smooth", "Open" }, 0));   // 積み上げ / 高さをそろえる / なめらかにつなぐ / 広げる
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "register", 1 }, "Register", juce::StringArray { "C2-B2", "C3-B3", "C4-B4" }, 1));   // 音域（既定 C3〜B3）
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "bassNote", 1 }, "Bass Note", false));   // ルートを一番下に足す
    {
        juce::StringArray models;
        for (auto& m : recommendModels())
            models.add (m.name);
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "recommendModel", 1 }, "Recommend Model", models, 0));   // 推薦のモデル（アプリと同じ一覧）
    }
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "adventure", 1 }, "Adventure", juce::NormalisableRange<float> (0.0f, 1.0f, 0.05f), 0.1f));   // 冒険度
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
    audioRhythmMap.reserve (maxRhythmNotes);
    rhythmEvents.reserve (1024);
    passNotes.reserve (maxRhythmNotes);
    learnedNotes.reserve (maxRhythmNotes);
    learnedRanges.reserve (64);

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
        timing.rhythm = isRhythmMode();
        timing.rhythmPitch = getRhythmPitch();
        timing.rhythmStartBeat = getRhythmStartBeat();
        timing.selfTrack = getHostTrackName();
        timing.rhythmMap = getRhythmMap();
        timing.voicing = getVoicingOptions();
        return true;
    };
    link.ringDoorbell = [this] { return doorbell.ring(); };
    link.onRhythmMap = [this] (const std::vector<std::pair<double, double>>& map) { setRhythmMap (map); };
    linkTimer.callback = [this]
    {
        mergeLearnedRhythm();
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

bool ChordeleyProcessor::isRhythmMode() const
{
    return (int) *parameters.getRawParameterValue ("length") == 5;
}

int ChordeleyProcessor::getRhythmPitch() const
{
    return (int) *parameters.getRawParameterValue ("rhythmPitch");
}

void ChordeleyProcessor::setRhythmStartToCursor()
{
    setRhythmStartBeat (hostPpq.load());
}

void ChordeleyProcessor::setRhythmStartBeat (double beat)
{
    rhythmStartBeat.store (juce::jmax (0.0, std::round (beat * 1000.0) / 1000.0));
    const juce::SpinLock::ScopedLockType lock (progressionLock);
    ++rhythmStartVersion;   // 鳴らす側に数え直してもらう
}

std::vector<std::pair<double, double>> ChordeleyProcessor::getRhythmMap() const
{
    const juce::SpinLock::ScopedLockType lock (progressionLock);
    return rhythmMap;
}

void ChordeleyProcessor::setRhythmMap (const std::vector<std::pair<double, double>>& map)
{
    const juce::SpinLock::ScopedLockType lock (progressionLock);
    if (map == rhythmMap)
        return;
    rhythmMap.assign (map.begin(), map.begin() + (long) juce::jmin ((int) map.size(), maxRhythmNotes));
    ++rhythmMapVersion;
}

juce::String ChordeleyProcessor::noteName (int n)
{
    return rootNames()[((n % 12) + 12) % 12] + juce::String (n / 12 - 2);
}

juce::String ChordeleyProcessor::getHostTrackName() const
{
    const juce::SpinLock::ScopedLockType lock (progressionLock);
    return hostTrackName;
}

void ChordeleyProcessor::updateTrackProperties (const TrackProperties& properties)
{
    const juce::SpinLock::ScopedLockType lock (progressionLock);
    hostTrackName = properties.name;
}

int ChordeleyProcessor::getStartBar() const
{
    return (int) *parameters.getRawParameterValue ("startBar");
}

Voicing ChordeleyProcessor::getVoicing() const
{
    return (Voicing) juce::jlimit (0, 3, (int) *parameters.getRawParameterValue ("voicing"));
}

VoicingOptions ChordeleyProcessor::getVoicingOptions() const
{
    VoicingOptions o;
    o.type = getVoicing();
    o.registerBase = registerBases[juce::jlimit (0, numRegisters - 1, (int) *parameters.getRawParameterValue ("register"))];
    o.bass = getBassNote();
    return o;
}

RecommendSettings ChordeleyProcessor::getRecommendSettings() const
{
    RecommendSettings s;
    const int model = juce::jlimit (0, (int) recommendModels().size() - 1,
                                    (int) *parameters.getRawParameterValue ("recommendModel"));
    s.modelId = recommendModels()[(size_t) model].id;
    s.adventure = *parameters.getRawParameterValue ("adventure");
    return s;
}

RecommendClient& ChordeleyProcessor::getRecommender()
{
    if (recommender == nullptr)
        recommender = std::make_unique<RecommendClient>();
    return *recommender;
}

bool ChordeleyProcessor::getBassNote() const
{
    return *parameters.getRawParameterValue ("bassNote") >= 0.5f;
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
    if (index >= (int) audioVoiced.size())
        return;
    for (auto n : audioVoiced[(size_t) index])
    {
        midi.addEvent (juce::MidiMessage::noteOn (1, n, velocity), sample);
        soundingNotes.push_back (n);
    }
}

void ChordeleyProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    // リズム入力のときだけ、入ってきたリズム音を拾う。それ以外の入力は使わない
    const bool rhythm = isRhythmMode();
    rhythmEvents.clear();
    if (rhythm)
    {
        const int pitch = getRhythmPitch();
        for (const auto m : midi)
        {
            const auto msg = m.getMessage();
            if (msg.getNoteNumber() != pitch || rhythmEvents.size() >= rhythmEvents.capacity())
                continue;
            if (msg.isNoteOn()) rhythmEvents.push_back ({ m.samplePosition, true });
            else if (msg.isNoteOff()) rhythmEvents.push_back ({ m.samplePosition, false });
        }
    }
    midi.clear();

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
        if (lock.isLocked() && audioRhythmVersion != rhythmMapVersion)
        {
            audioRhythmMap.assign (rhythmMap.begin(), rhythmMap.end());
            audioRhythmVersion = rhythmMapVersion;   // 次に位置が飛んだときから使う
        }
        if (lock.isLocked() && audioRhythmStartVersion != rhythmStartVersion)
        {
            audioRhythmStartVersion = rhythmStartVersion;
            if (rhythmRunning)
                endRhythmPass (rhythmExpectedPpq);
            rhythmRunning = false;   // 数え直す
        }
    }

    // ボイシング・音域・ベース音を切り替えたら、鳴っているコードを鳴り直す（編集したときと同じ扱い）
    if (const auto options = getVoicingOptions(); options != audioOptions)
    {
        audioOptions = options;
        edited = true;
    }
    // コードごとの音を決め直す（なめらかにつなぐは前のコードに左右されるので、進行全体で決める）
    if (edited || audioVoiced.size() != audioProgression.size())
        audioVoiced = voiceProgression (audioProgression, audioOptions);

    const int numSamples = buffer.getNumSamples();
    auto* hostPlayHead = getPlayHead();
    auto position = hostPlayHead != nullptr ? hostPlayHead->getPosition() : std::optional<juce::AudioPlayHead::PositionInfo>();

    if (position.hasValue())
    {
        if (auto p = position->getPpqPosition())
            hostPpq.store (*p);   // 止まっているときはカーソル位置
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
        if (rhythmRunning)
            endRhythmPass (rhythmExpectedPpq);
        rhythmRunning = false;
        return;
    }

    if (rhythm)
    {
        if (edited)
        {
            // 鳴っているコードが編集されたら鳴り直す
            if (rhythmHeld > 0 && currentIndex >= 0 && currentIndex < (int) audioProgression.size()
                && audioVoiced[(size_t) currentIndex] != soundingNotes)
                switchToChord (midi, currentIndex, 0);
        }
        const double bpmR = juce::jmax (1.0, position->getBpm().orFallback (120.0));
        processRhythm (midi, numSamples, *position->getPpqPosition(), getSampleRate() * 60.0 / bpmR);
        return;
    }
    if (rhythmRunning)
    {
        sendNotesOff (midi, 0);
        currentIndex = -1;
        endRhythmPass (rhythmExpectedPpq);
        rhythmRunning = false;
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
        if (audioVoiced[(size_t) index] != soundingNotes)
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

// リズム入力の再生：リズム音のノートが来るたびに次のコードを鳴らし、ノートが終わったら止める
// 何番目のコードかは「リズム開始位置から、再生を始めた位置までにあるリズム音の数」＋「再生してから来た数」
void ChordeleyProcessor::processRhythm (juce::MidiBuffer& midi, int numSamples, double ppq, double samplesPerBeat)
{
    constexpr double eps = 1e-6;
    const double start = rhythmStartBeat.load();
    const int count = (int) audioProgression.size();

    // 再生開始・ループ・カーソル移動で位置が飛んだら数え直す
    if (! rhythmRunning || std::abs (ppq - rhythmExpectedPpq) > 0.05)
    {
        if (rhythmRunning)
            endRhythmPass (rhythmExpectedPpq);
        passNotes.clear();
        passStart = ppq;
        if (! soundingNotes.empty())
            sendNotesOff (midi, 0);
        currentIndex = -1;
        playingIndex.store (-1);
        rhythmHeld = 0;
        rhythmLive = 0;
        rhythmBase = 0;
        for (auto& r : audioRhythmMap)
            if (r.first >= start - 1e-3 && r.first < ppq - 1e-3)
                ++rhythmBase;
        rhythmRunning = true;
    }

    for (auto& e : rhythmEvents)
    {
        const double pos = ppq + e.sample / samplesPerBeat;

        // 覚える（開始位置より前のノートも含めて、曲の頭からの拍で）
        if (e.on && passNotes.size() < passNotes.capacity())
            passNotes.push_back ({ pos, -1.0 });
        else if (! e.on)
            for (auto it = passNotes.rbegin(); it != passNotes.rend(); ++it)
                if (it->second < 0.0) { it->second = juce::jmax (pos, it->first); break; }

        if (e.on)
        {
            if (pos < start - 1e-3 - eps)
                continue;
            const int index = rhythmBase + rhythmLive++;
            ++rhythmHeld;
            if (index < count)
                switchToChord (midi, index, e.sample);
            else
            {
                sendNotesOff (midi, e.sample);   // コードが足りない：行けるところまで
                currentIndex = index;
                playingIndex.store (-1);
            }
        }
        else if (rhythmHeld > 0 && --rhythmHeld == 0)
        {
            sendNotesOff (midi, e.sample);
            playingIndex.store (-1);
        }
    }

    rhythmExpectedPpq = ppq + numSamples / samplesPerBeat;
}

// 1回の再生区間が終わったら、覚えたノートを渡す（取れなければ今回は諦める：音を止めないため待たない）
void ChordeleyProcessor::endRhythmPass (double passEnd)
{
    // 鳴っている途中で止めたノートは長さが分からないので覚えない。
    // その区間の古い位置も消さないように、覚える区間はそのノートの手前までにする
    for (auto& n : passNotes)
        if (n.second < 0.0)
            passEnd = juce::jmin (passEnd, n.first);
    passNotes.erase (std::remove_if (passNotes.begin(), passNotes.end(),
                                     [passEnd] (const std::pair<double, double>& n) { return n.second < 0.0 || n.first >= passEnd; }),
                     passNotes.end());
    if (passEnd <= passStart)
    {
        passNotes.clear();
        return;
    }

    const juce::SpinLock::ScopedTryLockType lock (learnLock);
    if (! lock.isLocked() || learnedRanges.size() >= learnedRanges.capacity()
        || learnedNotes.size() + passNotes.size() > learnedNotes.capacity())
        return;
    learnedRanges.push_back ({ passStart, passEnd });
    learnedNotes.push_back ({ -1.0, (double) passNotes.size() });   // 区切り：次の passNotes.size() 個がこの区間のノート
    learnedNotes.insert (learnedNotes.end(), passNotes.begin(), passNotes.end());
    passNotes.clear();
}

// 覚えたノートで、リズム音の位置を更新する（その区間にあった古い位置は消す）
void ChordeleyProcessor::mergeLearnedRhythm()
{
    std::vector<std::pair<double, double>> ranges, notes;
    {
        const juce::SpinLock::ScopedLockType lock (learnLock);
        if (learnedRanges.empty())
            return;
        ranges.swap (learnedRanges);
        notes.swap (learnedNotes);
        learnedRanges.reserve (64);
        learnedNotes.reserve (maxRhythmNotes);
    }

    auto map = getRhythmMap();
    size_t k = 0;
    for (auto& range : ranges)
    {
        if (k >= notes.size()) break;
        const auto n = (size_t) notes[k].second;
        ++k;
        map.erase (std::remove_if (map.begin(), map.end(), [&] (const std::pair<double, double>& r)
                                   { return r.first >= range.first - 1e-6 && r.first < range.second - 1e-6; }),
                   map.end());
        for (size_t i = 0; i < n && k < notes.size(); ++i, ++k)
            map.push_back ({ std::round (notes[k].first * 1000.0) / 1000.0, std::round (notes[k].second * 1000.0) / 1000.0 });
    }
    std::sort (map.begin(), map.end());
    map.erase (std::unique (map.begin(), map.end(), [] (const std::pair<double, double>& a, const std::pair<double, double>& b)
                            { return std::abs (a.first - b.first) < 1e-3; }),
               map.end());
    setRhythmMap (map);
}

void ChordeleyProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = parameters.copyState();

    juce::Array<juce::var> list;
    for (auto& c : getProgression())
        list.add (chordToVar (c));

    state.setProperty ("progression", juce::JSON::toString (juce::var (list), true), nullptr);
    state.setProperty ("title", getTitle(), nullptr);
    state.setProperty ("rhythmStart", getRhythmStartBeat(), nullptr);
    {
        juce::Array<juce::var> map;
        for (auto& r : getRhythmMap())
            map.add (juce::Array<juce::var> { r.first, r.second });
        state.setProperty ("rhythmMap", juce::JSON::toString (juce::var (map), true), nullptr);
    }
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
    setRhythmStartBeat ((double) state.getProperty ("rhythmStart", 0.0));
    {
        std::vector<std::pair<double, double>> map;
        auto parsedMap = juce::JSON::parse (state.getProperty ("rhythmMap").toString());
        if (auto* arr = parsedMap.getArray())
            for (auto& v : *arr)
                map.push_back ({ (double) v[0], (double) v[1] });
        setRhythmMap (map);
    }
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
