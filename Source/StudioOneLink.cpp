#include "StudioOneLink.h"

namespace chordeley
{
    LinkRequest buildLinkRequest (const std::vector<Chord>& chords, const LinkTiming& t)
    {
        LinkRequest r;
        const double beatsPerBar = t.numerator * 4.0 / juce::jmax (1, t.denominator);
        const double chordBeats = t.chordBars * beatsPerBar;
        const double secondsPerBeat = 60.0 / juce::jmax (1.0, t.bpm);

        int count = (int) chords.size();
        while (count > 0 && chords[(size_t) count - 1].root < 0)
            --count;

        r.startBeat = (juce::jmax (1, t.startBar) - 1) * beatsPerBar;
        r.endBeat = r.startBeat + count * chordBeats;
        r.startSeconds = r.startBeat * secondsPerBeat;
        r.endSeconds = r.endBeat * secondsPerBeat;
        r.velocity = juce::jlimit (1, 127, t.velocity) / 127.0;
        r.secondsPerBeat = secondsPerBeat;
        r.selfTrack = t.selfTrack;

        if (t.rhythm)
        {
            r.rhythm = true;
            r.rhythmPitch = t.rhythmPitch;
            r.rhythmStartBeat = t.rhythmStartBeat;
            r.startBeat = r.endBeat = t.rhythmStartBeat;
            r.startSeconds = r.endSeconds = t.rhythmStartBeat * secondsPerBeat;
            const auto voiced = voiceProgression (std::vector<Chord> (chords.begin(), chords.begin() + count), t.voicing);
            for (int i = 0; i < count; ++i)
                r.chordPitches.push_back (voiced[(size_t) i]);
            for (auto& m : t.rhythmMap)
                if (m.first >= t.rhythmStartBeat - 1e-3)
                    r.rhythmMap.push_back (m);
            return r;
        }

        r.chordBeats = chordBeats;
        const auto voiced = voiceProgression (std::vector<Chord> (chords.begin(), chords.begin() + count), t.voicing);
        for (int i = 0; i < count; ++i)
        {
            r.chordPitches.push_back (voiced[(size_t) i]);
            for (auto pitch : voiced[(size_t) i])
                r.notes.push_back ({ pitch, i * chordBeats, chordBeats, i });
        }

        return r;
    }

    std::vector<int> changedChords (const std::vector<std::vector<int>>& before,
                                    const std::vector<std::vector<int>>& after)
    {
        std::vector<int> out;
        const auto n = juce::jmax (before.size(), after.size());
        static const std::vector<int> none;
        for (size_t i = 0; i < n; ++i)
        {
            const auto& a = i < before.size() ? before[i] : none;
            const auto& b = i < after.size() ? after[i] : none;
            if (a != b)
                out.push_back ((int) i);
        }
        return out;
    }

    static juce::var number (double v)
    {
        // 小数の細かい誤差を落とす（例：0.30000000000000004 → 0.3）
        return juce::var (std::round (v * 1.0e6) / 1.0e6);
    }

    static juce::var pairsToVar (const std::vector<std::pair<double, double>>& pairs)
    {
        juce::Array<juce::var> out;
        for (auto& m : pairs)
            out.add (juce::Array<juce::var> { number (m.first), number (m.second) });
        return out;
    }

    static std::vector<std::pair<double, double>> pairsFromVar (const juce::var& v)
    {
        std::vector<std::pair<double, double>> out;
        if (auto* list = v.getArray())
            for (auto& m : *list)
                if (m.isArray() && m.size() == 2)
                    out.push_back ({ (double) m[0], (double) m[1] });
        return out;
    }

    static juce::var chordsToVar (const std::vector<std::vector<int>>& chords)
    {
        juce::Array<juce::var> out;
        for (auto& c : chords)
        {
            juce::Array<juce::var> pitches;
            for (auto n : c) pitches.add (n);
            out.add (pitches);
        }
        return out;
    }

    static std::vector<std::vector<int>> chordsFromVar (const juce::var& v)
    {
        std::vector<std::vector<int>> out;
        if (auto* list = v.getArray())
            for (auto& c : *list)
            {
                std::vector<int> pitches;
                if (auto* ps = c.getArray())
                    for (auto& n : *ps)
                        pitches.push_back ((int) n);
                out.push_back (pitches);
            }
        return out;
    }

    juce::String linkRequestToJson (const LinkRequest& r, const juce::String& id, const juce::String& target,
                                    const std::vector<std::pair<double, double>>& clearRanges,
                                    const LinkPartial* partial)
    {
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("id", id);
        obj->setProperty ("target", target);
        obj->setProperty ("startSeconds", number (r.startSeconds));
        obj->setProperty ("endSeconds", number (r.endSeconds));
        obj->setProperty ("startBeat", number (r.startBeat));
        obj->setProperty ("endBeat", number (r.endBeat));
        obj->setProperty ("velocity", number (r.velocity));
        obj->setProperty ("secondsPerBeat", number (r.secondsPerBeat));
        obj->setProperty ("self", r.selfTrack);
        if (r.rhythm)
        {
            obj->setProperty ("mode", "rhythm");
            auto* rh = new juce::DynamicObject();
            rh->setProperty ("track", r.selfTrack);
            rh->setProperty ("pitch", r.rhythmPitch);
            rh->setProperty ("startBeat", number (r.rhythmStartBeat));
            obj->setProperty ("rhythm", juce::var (rh));
            obj->setProperty ("chords", chordsToVar (r.chordPitches));
            obj->setProperty ("rhythmMap", pairsToVar (r.rhythmMap));
        }

        juce::Array<juce::var> clear;
        for (auto& range : clearRanges)
            if (range.second > range.first)
                clear.add (juce::Array<juce::var> { number (range.first), number (range.second) });
        obj->setProperty ("clear", clear);

        juce::Array<juce::var> notes;
        for (auto& n : r.notes)
        {
            auto* note = new juce::DynamicObject();
            note->setProperty ("pitch", n.pitch);
            note->setProperty ("beat", number (n.beat));
            note->setProperty ("length", number (n.length));
            note->setProperty ("chord", n.chord);
            notes.add (juce::var (note));
        }
        obj->setProperty ("notes", notes);

        if (partial != nullptr)
        {
            juce::Array<juce::var> changed;
            for (auto i : partial->changed) changed.add (i);
            obj->setProperty ("changed", changed);
            if (r.rhythm)
            {
                obj->setProperty ("writtenRhythm", pairsToVar (partial->writtenRhythm));
                obj->setProperty ("span", partial->span);
            }
            else
            {
                juce::Array<juce::var> slots;
                for (auto& slot : partial->slots)
                    slots.add (juce::Array<juce::var> { (int) slot[0], number (slot[1]), number (slot[2]) });
                obj->setProperty ("slots", slots);
            }
        }

        return juce::JSON::toString (juce::var (obj), true);
    }

    //==========================================================================
    StudioOneLink::StudioOneLink() : mailbox (defaultMailbox()) {}
    StudioOneLink::~StudioOneLink() = default;

    juce::File StudioOneLink::defaultMailbox()
    {
       #if JUCE_WINDOWS
        // Studio One 側（ChordeleyLinkComponent.js / ChordeleyWrite.js）と同じ場所
        return juce::File ("C:\\Users\\Public\\Chordeley\\mailbox");
       #else
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Chordeley/mailbox");
       #endif
    }

    void StudioOneLink::setStatus (State newState, const juce::String& text)
    {
        state = newState;
        statusText = text;
    }

    void StudioOneLink::setEnabled (bool shouldBeEnabled)
    {
        if (enabled == shouldBeEnabled)
            return;
        enabled = shouldBeEnabled;
        waitingId = {};
        failedSignature = {};
        pendingSignature = {};
        if (enabled)
            setStatus (State::idle, juce::String::fromUTF8 ("待機中"));
        else
            setStatus (State::off, {});
    }

    void StudioOneLink::useSelectedTrack()
    {
        target = {};
        hasPrevRange = false;   // 前のトラックの範囲は新しいトラックでは消さない
        forceSend = true;
        waitingId = {};
    }

    void StudioOneLink::writeNow()
    {
        forceSend = true;
        waitingId = {};
    }

    juce::String StudioOneLink::signatureOf (const LinkRequest& r, const juce::String& targetName) const
    {
        if (r.rhythmMap.empty() || learnedMapInUse)
            return linkRequestToJson (r, {}, targetName, {});
        auto withoutMap = r;
        withoutMap.rhythmMap.clear();
        return linkRequestToJson (withoutMap, {}, targetName, {});
    }

    juce::String StudioOneLink::layoutOf (const LinkRequest& r, const juce::String& targetName) const
    {
        auto bare = r;
        bare.notes.clear();
        bare.chordPitches.clear();
        bare.endSeconds = bare.startSeconds;   // コードの数が変わっても、場所ごとに書き直せる
        bare.endBeat = bare.startBeat;
        return signatureOf (bare, targetName) + "|" + juce::String (r.chordBeats, 6);
    }

    void StudioOneLink::tick (double nowMs)
    {
        if (! enabled || ! readSource)
            return;

        if (waitingId.isNotEmpty())
        {
            checkResult (nowMs);
            return;
        }

        std::vector<Chord> chords;
        LinkTiming timing;
        if (! readSource (chords, timing))
            return;

        const auto request = buildLinkRequest (chords, timing);
        const auto signature = signatureOf (request, target);

        if (forceSend)
        {
            forceSend = false;
            send (request, signature, nowMs, false);
            return;
        }

        // 書き込み先が決まるまでは書かない（Chordeley 自身のトラックへ書いてしまうのを防ぐ）
        if (target.isEmpty())
            return;

        if (signature == lastWrittenSignature || signature == failedSignature)
            return;

        if (signature != pendingSignature)
        {
            pendingSignature = signature;
            pendingSince = nowMs;
            return;
        }

        if (nowMs - pendingSince >= settleMs)
            send (request, signature, nowMs, true);
    }

    void StudioOneLink::send (const LinkRequest& request, const juce::String& signature, double nowMs, bool allowPartial)
    {
        pendingSignature = {};

        if (! mailbox.isDirectory() && ! mailbox.createDirectory())
        {
            failedSignature = signature;
            setStatus (State::failed, juce::String::fromUTF8 ("受け渡し用フォルダを作れません：") + mailbox.getFullPathName());
            return;
        }

        std::vector<std::pair<double, double>> clear;
        if (request.endSeconds > request.startSeconds)
            clear.push_back ({ request.startSeconds, request.endSeconds });
        if (hasPrevRange && target.isNotEmpty())
            clear.push_back ({ prevStart, prevEnd });

        // 位置・テンポなどが前回と同じなら、変わったコードの場所だけ書き直す（手で直した他のコードは残る）
        LinkPartial partial;
        bool usePartial = false;
        if (allowPartial && hasWrittenChords && target.isNotEmpty() && layoutOf (request, target) == writtenLayout)
        {
            partial.changed = changedChords (writtenChords, request.chordPitches);
            const int span = (int) juce::jmax (writtenChords.size(), request.chordPitches.size());
            usePartial = ! partial.changed.empty() && (int) partial.changed.size() < span;
            if (usePartial && request.rhythm)
            {
                partial.writtenRhythm = writtenRhythm;
                partial.span = span;
            }
            else if (usePartial)
            {
                for (auto i : partial.changed)
                {
                    const double from = request.startBeat + i * request.chordBeats;
                    partial.slots.push_back ({ (double) i, from * request.secondsPerBeat,
                                               (from + request.chordBeats) * request.secondsPerBeat });
                }
            }
        }

        const auto id = juce::String (juce::Time::currentTimeMillis()) + "-" + juce::String (++counter);
        const auto json = linkRequestToJson (request, id, target, clear, usePartial ? &partial : nullptr);

        if (! mailbox.getChildFile ("request.json").replaceWithText (json + "\n", false, false, "\n"))
        {
            failedSignature = signature;
            setStatus (State::failed, juce::String::fromUTF8 ("依頼ファイルを書けません：") + mailbox.getFullPathName());
            return;
        }

        waitingId = id;
        waitingSignature = signature;
        waitingRequest = request;
        rings = 0;
        lastRingMs = nowMs;

        const auto error = ringDoorbell ? ringDoorbell() : juce::String::fromUTF8 ("合図の送り先がありません");
        ++rings;
        if (error.isNotEmpty())
        {
            waitingId = {};
            failedSignature = signature;
            setStatus (State::failed, error);
            return;
        }
        setStatus (State::waiting, juce::String::fromUTF8 ("Studio One に送信中…"));
    }

    void StudioOneLink::checkResult (double nowMs)
    {
        auto file = mailbox.getChildFile ("result.json");
        auto parsed = file.existsAsFile() ? juce::JSON::parse (file.loadFileAsString().trim()) : juce::var();

        if (parsed.getProperty ("id", {}).toString() == waitingId)
        {
            const bool ok = (bool) parsed.getProperty ("ok", false);
            const auto message = parsed.getProperty ("message", {}).toString();
            const auto trackName = parsed.getProperty ("track", {}).toString();
            waitingId = {};

            if (! ok)
            {
                failedSignature = waitingSignature;
                setStatus (State::failed, message.isNotEmpty() ? message : juce::String::fromUTF8 ("書き込みに失敗しました"));
                return;
            }

            if (trackName.isNotEmpty())
                target = trackName;
            learnedMapInUse = parsed.getProperty ("rhythmSource", {}).toString() == "playback";
            // 書き込み先が決まったので、次回の比較用に「決まった後の内容」で覚える
            lastWrittenSignature = signatureOf (waitingRequest, target);
            failedSignature = {};
            hasPrevRange = waitingRequest.endSeconds > waitingRequest.startSeconds;
            prevStart = waitingRequest.startSeconds;
            prevEnd = waitingRequest.endSeconds;
            // 実際に書いた範囲（リズム入力では Studio One 側で決まる）
            auto range = parsed.getProperty ("range", {});
            if (range.isArray())
            {
                hasPrevRange = range.size() == 2 && (double) range[1] > (double) range[0];
                prevStart = hasPrevRange ? (double) range[0] : 0.0;
                prevEnd = hasPrevRange ? (double) range[1] : 0.0;
            }
            else if (range.isVoid() == false)
                hasPrevRange = false;

            const auto readRhythm = pairsFromVar (parsed.getProperty ("rhythm", {}));
            if (parsed.getProperty ("rhythm", {}).isArray() && onRhythmMap)
                onRhythmMap (readRhythm);

            // 次に場所ごとに書き直すときのために、書けた音と配置を覚える
            hasWrittenChords = true;
            writtenChords = waitingRequest.chordPitches;
            writtenLayout = layoutOf (waitingRequest, target);
            writtenRhythm = ! waitingRequest.rhythm ? std::vector<std::pair<double, double>>()
                          : parsed.getProperty ("rhythm", {}).isArray() ? readRhythm
                          : waitingRequest.rhythmMap;

            const int added = (int) parsed.getProperty ("added", 0);
            juce::String how;
            if (auto* done = parsed.getProperty ("partial", {}).getArray(); done != nullptr && done->size() > 0)
            {
                juce::StringArray numbers;
                for (auto& i : *done)
                    numbers.add (juce::String ((int) i + 1));
                how = numbers.joinIntoString (juce::String::fromUTF8 ("・")) + juce::String::fromUTF8 (" 番目のコードだけ・");
            }
            else if (const auto reason = parsed.getProperty ("fullReason", {}).toString(); reason.isNotEmpty())
                how = reason + juce::String::fromUTF8 ("・");
            auto text = juce::String::fromUTF8 ("「") + target + juce::String::fromUTF8 ("」に反映しました（")
                        + how + juce::String (added) + juce::String::fromUTF8 (" 音）");
            if (message.isNotEmpty())
                text << " / " << message;
            // 書けたが注意がある（例：古いパートを消せなかった）ときは赤で見せる
            setStatus (message.isNotEmpty() ? State::failed : State::done, text);
            return;
        }

        if (nowMs - lastRingMs < retryMs)
            return;

        if (rings >= maxRings)
        {
            waitingId = {};
            failedSignature = waitingSignature;
            setStatus (State::failed, juce::String::fromUTF8 (
                "Studio One から返事がありません（外部デバイス「Chordeley Link」の受信ポートを確認）"));
            return;
        }

        lastRingMs = nowMs;
        ++rings;
        const auto error = ringDoorbell ? ringDoorbell() : juce::String();
        if (error.isNotEmpty())
        {
            waitingId = {};
            failedSignature = waitingSignature;
            setStatus (State::failed, error);
        }
    }

    juce::ValueTree StudioOneLink::saveState() const
    {
        juce::ValueTree tree ("StudioOneLink");
        tree.setProperty ("enabled", enabled, nullptr);
        tree.setProperty ("target", target, nullptr);
        tree.setProperty ("written", lastWrittenSignature, nullptr);
        tree.setProperty ("hasPrev", hasPrevRange, nullptr);
        tree.setProperty ("learnedMap", learnedMapInUse, nullptr);
        tree.setProperty ("prevStart", prevStart, nullptr);
        tree.setProperty ("prevEnd", prevEnd, nullptr);
        if (hasWrittenChords)
        {
            tree.setProperty ("writtenChords", juce::JSON::toString (chordsToVar (writtenChords), true), nullptr);
            tree.setProperty ("writtenLayout", writtenLayout, nullptr);
            tree.setProperty ("writtenRhythm", juce::JSON::toString (pairsToVar (writtenRhythm), true), nullptr);
        }
        return tree;
    }

    void StudioOneLink::loadState (const juce::ValueTree& tree)
    {
        if (! tree.isValid())
            return;
        waitingId = {};
        pendingSignature = {};
        failedSignature = {};
        forceSend = false;
        target = tree.getProperty ("target").toString();
        lastWrittenSignature = tree.getProperty ("written").toString();
        hasPrevRange = (bool) tree.getProperty ("hasPrev", false);
        learnedMapInUse = (bool) tree.getProperty ("learnedMap", false);
        prevStart = (double) tree.getProperty ("prevStart", 0.0);
        prevEnd = (double) tree.getProperty ("prevEnd", 0.0);
        hasWrittenChords = tree.hasProperty ("writtenChords");
        writtenChords = chordsFromVar (juce::JSON::parse (tree.getProperty ("writtenChords").toString()));
        writtenLayout = tree.getProperty ("writtenLayout").toString();
        writtenRhythm = pairsFromVar (juce::JSON::parse (tree.getProperty ("writtenRhythm").toString()));
        enabled = ! (bool) tree.getProperty ("enabled", false);   // 次の行で状態表示ごと切り替える
        setEnabled ((bool) tree.getProperty ("enabled", false));
    }

    //==========================================================================
    juce::String LoopMidiDoorbell::ring()
    {
        if (output == nullptr || failures > 0)
        {
            output.reset();
            for (auto& device : juce::MidiOutput::getAvailableDevices())
                if (device.name.containsIgnoreCase ("Chordeley"))
                {
                    output = juce::MidiOutput::openDevice (device.identifier);
                    break;
                }
        }

        if (output == nullptr)
        {
            ++failures;
            return juce::String::fromUTF8 ("loopMIDI の「Chordeley」ポートが見つかりません");
        }

        failures = 0;
        output->sendMessageNow (juce::MidiMessage::noteOn (1, 119, (juce::uint8) 127));
        output->sendMessageNow (juce::MidiMessage::noteOff (1, 119));
        return {};
    }
}
