/*
  Chordeley Write（Studio One の編集コマンド）

  受け渡し用フォルダ C:\Users\Public\Chordeley\mailbox\ の request.json（1行のJSON）を読み、
  書き込み先トラックの指定範囲を Chordeley の進行で置き換える。結果は result.json に書く。

  request.json の中身（例：120BPM・4/4・1コード1小節・1小節目から C と G）
    { "id": "...", "target": "",            ← 空なら選択中のトラック、名前があればその名前のトラック
      "startSeconds": 0, "endSeconds": 4,    ← 書き込む範囲（秒）
      "clear": [[0, 4], [0, 8]],             ← 消す範囲（秒）。今回の範囲と前回書いた範囲
      "velocity": 0.709,                     ← 0〜1
      "notes": [{ "pitch": 48, "beat": 0, "length": 4 }, ...] }  ← beat・length は範囲の頭からの拍（4分音符=1）

  リズム入力（"mode": "rhythm"）のとき：
    "rhythm": { "track": "Chordeley", "pitch": 12, "startBeat": 8 },  ← このトラックの C-1（12）のノートを、8拍目以降から順に使う
    "chords": [[48,52,55], [], [55,59,62]],   ← コードごとの音（空は休符）。リズムのノート1つにコード1つ
    "secondsPerBeat": 0.5
    → 書いた範囲 "range" と、読んだリズム音の位置 "rhythm"（拍）を result.json に返す

  変えたコードの場所だけ書き直す（"changed" があるとき）：
    "changed": [3]                             ← 書き直すコードの番号（0から）。他のコードの場所は触らない
    "slots": [[3, 6, 8]]                       ← 通常：その番号の場所（秒）。ノートは "chord" の番号で選ぶ
    "writtenRhythm": [[0,4],[4,8]], "span": 4  ← リズム入力：前回使ったリズム音の位置（拍）。今のリズム音と
                                                  span 個目まで同じときだけ場所ごとに書く（違えば全部書き直す）
    → 書き直した番号を "partial" に返す

  ノートの読み方：パートの createSequenceIterator()（createIterator() はノートを返さない）
  消し方：範囲にすっぽり入るパートはパートごと消す（removeEvent ですぐ消し、消えたか確かめる）。
        はみ出すパートは、範囲内で始まるノートだけ消す。
  部品の呼び方は studio-one-mcp（MIT ライセンス）を参考にした https://github.com/NeanderthalMan/studio-one-mcp
*/

var CW_MAILBOX = "file:///C:/Users/Public/Chordeley/mailbox/";
var CW_EPS = 0.001;
var rhythmTrackName = "";

// 調査用：トラックとパートから何が読めるかを debug.json に残す
function cwKeys(obj) {
	var out = [];
	try { for (var k in obj) { out.push(k + ":" + typeof obj[k]); if (out.length >= 60) break; } } catch (e) { out.push("(列挙できない)"); }
	return out;
}

function cwDiagnose(context, pitch) {
	var info = { pitch: pitch, tracks: [] };
	var probe = ["createIterator", "createSequenceIterator", "createNoteIterator", "getNotes", "getEvents", "getEventList", "notes", "events", "content", "getContent", "clip", "sequence", "getSequence", "noteList", "length", "count", "numEvents"];
	try {
		var tracks = cwContextTracks(context);
		for (var t = 0; t < tracks.length && t < 12; t++) {
			var tr = { name: cwName(tracks[t]), parts: [] };
			var parts = cwIterate(tracks[t]);
			tr.partCount = parts === null ? "読めない" : parts.length;
			for (var p = 0; parts && p < parts.length && p < 2; p++) {
				var part = parts[p], pi = { start: cwSeconds(part.startTime), end: cwSeconds(part.endTime), has: {}, keys: cwKeys(part) };
				for (var i = 0; i < probe.length; i++) { try { pi.has[probe[i]] = typeof part[probe[i]]; } catch (e) { pi.has[probe[i]] = "error"; } }
				var items = null;
				try { items = cwIterate(part); } catch (e2) { pi.iterateError = String(e2); }
				pi.items = items === null ? "読めない" : items.length;
				var seq = null;
				try { seq = cwSeqIterate(part); } catch (e4) { pi.seqError = String(e4); }
				pi.seqItems = seq === null ? "読めない" : seq.length;
				if (seq && seq.length) pi.firstSeqItem = { keys: cwKeys(seq[0]), pitch: seq[0].pitch,
					seconds: seq[0].startTime ? seq[0].startTime.seconds : undefined, musical: seq[0].startTime ? seq[0].startTime.musical : undefined };
				if (items && items.length) {
					var n0 = items[0];
					pi.firstItem = { keys: cwKeys(n0), pitch: n0.pitch, startKeys: cwKeys(n0.startTime),
						time: n0.startTime ? n0.startTime.time : undefined, seconds: n0.startTime ? n0.startTime.seconds : undefined };
				}
				tr.parts.push(pi);
			}
			info.tracks.push(tr);
		}
	} catch (e3) { info.error = String(e3); }
	return info;
}

function cwHas(obj, key) { return !!obj && typeof obj[key] === "function"; }
function cwUrl(name) { return Host.Url(CW_MAILBOX + name); }

function cwRead(name) {
	var f = null;
	try {
		if (!Host.IO.File(cwUrl(name)).exists()) return null;
		f = Host.IO.openTextFile(cwUrl(name), "utf-8");
		if (!f) return null;
		var text = f.readLine();
		return typeof text === "string" && text ? JSON.parse(text.replace(/^\uFEFF/, "")) : null;
	} catch (e) { return null; }
	finally { try { if (f) f.close(); } catch (e2) {} }
}

function cwWrite(name, value) {
	var f = null;
	try {
		f = Host.IO.createTextFile(cwUrl(name), "utf-8");
		if (!f) return;
		f.writeString(JSON.stringify(value) + "\n");
	} catch (e) {}
	finally { try { if (f) f.close(); } catch (e2) {} }
}

function cwIterate(owner) {
	var out = [];
	if (!cwHas(owner, "createIterator")) return null;
	var it = owner.createIterator();
	for (var guard = 0; it && guard < 100000; guard++) {
		if (cwHas(it, "done") && it.done()) break;
		var x = it.next();
		if (!x) break;
		out.push(x);
	}
	return out;
}

function cwName(track) {
	try { return track && track.name !== undefined && track.name !== null ? String(track.name) : ""; }
	catch (e) { return ""; }
}

// 編集コマンドに渡されたトラック一覧
function cwContextTracks(context) {
	var out = [];
	var list = context.mainTrackList;
	if (list && cwHas(list, "getTrack") && typeof list.numTracks === "number") {
		for (var i = 0; i < list.numTracks; i++) { var t = list.getTrack(i); if (t) out.push(t); }
	}
	if (out.length) return out;
	var root = context.functions ? context.functions.root : null;
	return cwIterate(root) || [];
}

// 選択中のトラック（名前と並び順）
function cwSelected(context) {
	var lists = [context.mainTrackList];
	try {
		var tl = Host.Objects.getObjectByUrl("://hostapp/DocumentManager/ActiveDocument/TrackList");
		if (tl && tl.mainTrackList) lists.push(tl.mainTrackList);
	} catch (e) {}
	for (var k = 0; k < lists.length; k++) {
		var list = lists[k];
		if (!list || !cwHas(list, "getSelectedTrack") || typeof list.numSelectedTracks !== "number") continue;
		if (list.numSelectedTracks < 1) return { none: true };
		var t = list.getSelectedTrack(0), index = -1;
		if (cwHas(list, "getTrack") && typeof list.numTracks === "number")
			for (var i = 0; i < list.numTracks; i++) if (list.getTrack(i) === t) { index = i; break; }
		return { track: t, name: cwName(t), index: index };
	}
	return null;
}

function cwFindTarget(context, targetName) {
	var tracks = cwContextTracks(context);
	if (!tracks.length) return { error: "トラックが見つかりません" };

	if (targetName) {
		var hits = [];
		for (var i = 0; i < tracks.length; i++) if (cwName(tracks[i]) === targetName) hits.push(tracks[i]);
		if (hits.length === 1) return { track: hits[0] };
		if (hits.length === 0) return { error: "書き込み先「" + targetName + "」が見つかりません（Chordeley の「選択中のトラックへ」を押し直してください）" };
		var sel0 = cwSelected(context);
		if (sel0 && sel0.track) for (var j = 0; j < hits.length; j++) if (hits[j] === sel0.track) return { track: hits[j] };
		return { error: "「" + targetName + "」という名前のトラックが複数あります（名前を変えるか、そのトラックを選択してください）" };
	}

	var sel = cwSelected(context);
	if (!sel) return { error: "選択中のトラックを調べられませんでした" };
	if (sel.none || !sel.track) return { error: "書き込み先のトラックを選択してから、Chordeley の「選択中のトラックへ」を押してください" };
	for (var a = 0; a < tracks.length; a++) if (tracks[a] === sel.track) return { track: tracks[a] };
	if (sel.index >= 0 && sel.index < tracks.length && cwName(tracks[sel.index]) === sel.name) return { track: tracks[sel.index] };
	var same = [];
	for (var b = 0; b < tracks.length; b++) if (cwName(tracks[b]) === sel.name) same.push(tracks[b]);
	if (same.length === 1) return { track: same[0] };
	return { error: "選択中のトラック「" + sel.name + "」を特定できませんでした（名前を他と違うものにしてください）" };
}

function cwMediaTime(context, seconds) {
	var f = context.functions;
	if (!cwHas(f, "newMediaTime")) return null;
	var t = f.newMediaTime();
	if (!t) return null;
	t.seconds = seconds;
	return t;
}

function cwBeats(context, seconds) {
	var t = cwMediaTime(context, seconds);
	return t && cwHas(t, "as") ? t.as(2) : null;
}

function cwSeconds(time) { return time && typeof time.seconds === "number" ? time.seconds : null; }

function cwInside(s, e, ranges) {
	for (var i = 0; i < ranges.length; i++) if (s >= ranges[i][0] - CW_EPS && e <= ranges[i][1] + CW_EPS) return true;
	return false;
}

function cwOverlaps(s, e, ranges) {
	for (var i = 0; i < ranges.length; i++) if (s < ranges[i][1] - CW_EPS && e > ranges[i][0] + CW_EPS) return true;
	return false;
}

// 消し方の候補。トラック単位の編集では removeEvent（すぐ消える）が使われている（studio-one-mcp の区間削除と同じ）
// deleteEvent は「ノート単位の編集」では効いたが、トラック単位では効かないことがあるので最後の手段にする
function cwRemovers(context, mp, mf) {
	var fns = context.functions, out = [];
	var immediate = function (owner, key, label) {
		if (!cwHas(owner, key)) return;
		out.push({ label: label, run: function (ev) {
			owner.executeImmediately = true;
			try { owner[key](ev); } finally { owner.executeImmediately = false; }
		} });
	};
	immediate(fns, "removeEvent", "removeEvent");
	immediate(mp, "removeEvent", "MusicPartFunctions.removeEvent");
	immediate(mf, "removeEvent", "MusicFunctions.removeEvent");
	immediate(mf, "deleteEvent", "MusicFunctions.deleteEvent");
	if (cwHas(fns, "deleteEvent")) out.push({ label: "deleteEvent", deferred: true, run: function (ev) { fns.deleteEvent(ev); } });
	return out;
}

// 位置 place = {s, e}（曲の頭からの秒）にあるパートか
function cwSamePlace(part, place) {
	if (!place || !part) return false;
	var s = cwSeconds(part.startTime), e = cwSeconds(part.endTime);
	return s !== null && e !== null && Math.abs(s - place.s) < CW_EPS && Math.abs(e - place.e) < CW_EPS;
}

// その位置にある最初のパート（取り出すたびに別の物になることがあるので、位置で探し直す）
function cwPartAt(track, place) {
	var parts = cwIterate(track) || [];
	for (var i = 0; i < parts.length; i++) if (cwSamePlace(parts[i], place)) return parts[i];
	return null;
}

// [start, end] をまるごと含むパートのうち一番短いものの位置。なければ null
function cwCoverPlace(track, start, end) {
	var parts = cwIterate(track) || [], best = null;
	for (var i = 0; i < parts.length; i++) {
		var s = cwSeconds(parts[i].startTime), e = cwSeconds(parts[i].endTime);
		if (s === null || e === null || s > start + CW_EPS || e < end - CW_EPS) continue;
		if (!best || e - s < best.e - best.s - CW_EPS) best = { s: s, e: e };
	}
	return best;
}

// 範囲にかかるパート。keep の位置にある最初のパート（使い回すパート）は除く
function cwRangeParts(track, ranges, inside, keep) {
	var out = [], parts = cwIterate(track) || [], kept = false;
	for (var i = 0; i < parts.length; i++) {
		if (!kept && cwSamePlace(parts[i], keep)) { kept = true; continue; }
		var s = cwSeconds(parts[i].startTime), e = cwSeconds(parts[i].endTime);
		if (s === null || e === null || !cwOverlaps(s, e, ranges)) continue;
		if (cwInside(s, e, ranges) === inside) out.push(parts[i]);
	}
	return out;
}

// 消す範囲にかかっているパートとノートを消す（keep の位置のパートは残す：中のノートは cwClearPartNotes で消す）
function cwClear(context, track, ranges, mp, mf, spb, keep) {
	var result = { parts: 0, notes: 0, skipped: 0, left: 0, used: "", tried: [] };
	if (!ranges.length) return result;
	var removers = cwRemovers(context, mp, mf);
	if (!removers.length) { result.left = cwRangeParts(track, ranges, true, keep).length; return result; }

	// 1. 範囲にすっぽり入るパート：消えたか確かめながら、効く方法を探す
	var before = cwRangeParts(track, ranges, true, keep).length;
	for (var m = 0; m < removers.length; m++) {
		var targets = cwRangeParts(track, ranges, true, keep);
		if (!targets.length) break;
		result.tried.push(removers[m].label);
		for (var i = 0; i < targets.length; i++) {
			try { removers[m].run(targets[i]); } catch (e) {}
		}
		if (removers[m].deferred) { result.used = removers[m].label + "（編集の後で消える）"; result.parts = targets.length; break; }
		var after = cwRangeParts(track, ranges, true, keep).length;
		if (after < targets.length) { result.used = removers[m].label; }
		if (after === 0) break;
	}
	if (!result.parts) result.parts = before - cwRangeParts(track, ranges, true, keep).length;
	if (!/編集の後/.test(result.used)) result.left = cwRangeParts(track, ranges, true, keep).length;

	// 2. はみ出すパート：範囲内で始まるノートだけ消す（曲の頭からの秒で比べる）
	var partial = cwRangeParts(track, ranges, false, keep);
	var noteRemover = null;
	for (var q = 0; q < removers.length; q++) if (removers[q].label === result.used.replace(/（.*$/, "")) noteRemover = removers[q];
	if (!noteRemover) noteRemover = removers[0];
	for (var k = 0; k < partial.length; k++) {
		var notes = cwPartNotes(partial[k], spb);
		if (notes === null) { result.skipped++; continue; }
		for (var n = 0; n < notes.length; n++) {
			for (var b = 0; b < ranges.length; b++) {
				if (notes[n].s >= ranges[b][0] - CW_EPS && notes[n].s < ranges[b][1] - CW_EPS) {
					try { noteRemover.run(notes[n].ev); result.notes++; } catch (e2) {}
					break;
				}
			}
		}
	}
	return result;
}

// 範囲内で始まるノート。読めなければ null
function cwNotesInRanges(part, ranges, spb) {
	var notes = part ? cwPartNotes(part, spb) : null;
	if (notes === null) return null;
	var out = [];
	for (var n = 0; n < notes.length; n++)
		for (var b = 0; b < ranges.length; b++)
			if (notes[n].s >= ranges[b][0] - CW_EPS && notes[n].s < ranges[b][1] - CW_EPS) { out.push(notes[n]); break; }
	return out;
}

// 使い回すパートの中の、範囲内のノートだけ消す。消えたか確かめながら、効く方法を探す
// 返り値 left：消し残した数（読めない・パートが消えたときは -1）
function cwClearPartNotes(track, place, ranges, removers, spb) {
	var res = { removed: 0, left: -1, used: "" };
	var first = cwNotesInRanges(cwPartAt(track, place), ranges, spb);
	if (first === null) return res;
	res.left = first.length;
	for (var m = 0; m < removers.length && res.left > 0; m++) {
		if (removers[m].deferred) continue;   // 消えたか確かめられない
		var notes = cwNotesInRanges(cwPartAt(track, place), ranges, spb);
		if (notes === null) { res.left = -1; return res; }
		for (var i = 0; i < notes.length; i++) {
			try { removers[m].run(notes[i].ev); } catch (e) {}
		}
		var after = cwNotesInRanges(cwPartAt(track, place), ranges, spb);
		if (after === null) { res.left = -1; return res; }
		if (after.length < notes.length) { res.removed += notes.length - after.length; res.used = removers[m].label; }
		res.left = after.length;
	}
	return res;
}

function cwAvailable(context, mp, mf) {
	var names = [];
	var probe = function (owner, prefix) {
		var keys = ["removeEvent", "deleteEvent", "removeEvents", "deleteEvents", "removePart", "deletePart"];
		for (var i = 0; i < keys.length; i++) if (cwHas(owner, keys[i])) names.push(prefix + keys[i]);
	};
	probe(context.functions, "");
	probe(mp, "MusicPartFunctions.");
	probe(mf, "MusicFunctions.");
	return names.length ? names.join(", ") : "なし";
}

// トラック名から1本に決める
function cwTrackByName(context, name, what) {
	var tracks = cwContextTracks(context), hits = [];
	for (var i = 0; i < tracks.length; i++) if (cwName(tracks[i]) === name) hits.push(tracks[i]);
	if (hits.length === 1) return { track: hits[0] };
	if (!hits.length) return { error: what + "「" + name + "」が見つかりません" };
	return { error: what + "「" + name + "」という名前のトラックが複数あります（名前を変えてください）" };
}

// パートの中のノートを、曲の頭からの秒で返す。読めなければ null
// Studio One では、パートの createIterator() はノートを返さず、createSequenceIterator() が返す
// （studio-one-mcp の notes() と同じ。ノートの startTime / endTime は曲の頭からの秒）
function cwSeqIterate(part) {
	if (!cwHas(part, "createSequenceIterator")) return null;
	var out = [], it = part.createSequenceIterator();
	for (var guard = 0; it && guard < 100000; guard++) {
		if (!cwHas(it, "done") || it.done()) break;
		var x = it.next();
		if (!x) break;
		out.push(x);
	}
	return out;
}

function cwPartNotes(part, spb) {
	var partSec = cwSeconds(part.startTime);
	var items = cwSeqIterate(part);
	if (items === null || !items.length) {
		var alt = cwIterate(part);
		if (alt !== null && (items === null || alt.length)) items = alt;
	}
	if (items === null) return null;
	var out = [];
	for (var i = 0; i < items.length; i++) {
		var x = items[i];
		if (typeof x.pitch !== "number") continue;
		var s = cwSeconds(x.startTime), e = cwSeconds(x.endTime);
		if (s === null && x.startTime && typeof x.startTime.time === "number" && partSec !== null) {
			// パートの頭からの拍しか分からないとき
			s = partSec + x.startTime.time * spb;
			e = x.endTime && typeof x.endTime.time === "number" ? partSec + x.endTime.time * spb
				: typeof x.length === "number" ? s + x.length * spb : null;
		}
		if (s === null) continue;
		if (partSec !== null && s < partSec - CW_EPS) {   // パートの頭からの秒だった
			s += partSec;
			if (e !== null) e += partSec;
		}
		out.push({ ev: x, pitch: x.pitch, s: s, e: e === null ? s : e });
	}
	return out;
}

// トラックにあるリズム音を全部集める（曲の頭からの拍）。トラックの中身を読めなければ null
function cwRhythmMarks(context, track, pitch, spb) {
	var marks = [], parts = cwIterate(track);
	if (parts === null) return null;
	for (var i = 0; i < parts.length; i++) {
		var notes = cwPartNotes(parts[i], spb);
		if (notes === null) continue;
		for (var n = 0; n < notes.length; n++)
			if (notes[n].pitch === pitch && notes[n].e > notes[n].s)
				marks.push([Math.round(notes[n].s / spb * 1000) / 1000, Math.round(notes[n].e / spb * 1000) / 1000]);
	}
	return marks;
}

function cwCountFrom(marks, startBeat) {
	var c = 0;
	for (var i = 0; i < marks.length; i++) if (marks[i][0] >= startBeat - CW_EPS) c++;
	return c;
}

// リズム入力：リズム音のあるトラック（Chordeley のトラック）を読み、コードを置く位置を決める
// Studio One はプラグインにトラック名を教えないことがあるので、名前がなければ
// 「書き込み先以外で、開始位置より後にリズム音があるトラック」を探す（複数なら名前に Chordeley を含むもの）
function cwRhythmPlan(context, req, targetTrack) {
	var rh = req.rhythm || {};
	var pitch = typeof rh.pitch === "number" ? rh.pitch : 12;
	var startBeat = typeof rh.startBeat === "number" ? rh.startBeat : 0;
	var spb = typeof req.secondsPerBeat === "number" && req.secondsPerBeat > 0 ? req.secondsPerBeat : 0.5;
	var pitchName = ["C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"][pitch % 12] + (Math.floor(pitch / 12) - 2);

	// 書き込み先にリズム音があるなら、それは Chordeley のトラックのはず
	var targetMarks = cwRhythmMarks(context, targetTrack, pitch, spb) || [];
	if (cwCountFrom(targetMarks, startBeat) > 0)
		return { error: "書き込み先「" + cwName(targetTrack) + "」に " + pitchName + " のノートがあります。Chordeley のトラックではなく、音を鳴らすトラックを選んで「選択中のトラックへ」を押してください" };

	var marks = null;
	if (rh.track) {
		var named = cwTrackByName(context, String(rh.track), "Chordeley のトラック");
		if (!named.error) marks = cwRhythmMarks(context, named.track, pitch, spb);
	}
	if (marks === null) {
		var tracks = cwContextTracks(context), found = [], anyMarks = 0;
		for (var t = 0; t < tracks.length; t++) {
			if (tracks[t] === targetTrack) continue;
			var m = cwRhythmMarks(context, tracks[t], pitch, spb);
			if (m) anyMarks += m.length;
			if (m && cwCountFrom(m, startBeat) > 0) found.push({ track: tracks[t], marks: m });
		}
		if (!found.length && anyMarks > 0)
			return { error: "カーソル位置より後に " + pitchName + " のノートがありません（「カーソル位置から」を押し直してください）" };
		if (found.length > 1) {
			var pref = found.filter(function (f) { return /chordeley/i.test(cwName(f.track)); });
			if (pref.length === 1) found = pref;
		}
		if (found.length > 1) return { error: pitchName + " のノートがあるトラックが複数あります：" +
			found.map(function (f) { return "「" + cwName(f.track) + "」"; }).join("") + "（Chordeley のトラック以外から消してください）" };
		if (found.length === 1) {
			marks = found[0].marks;
			rhythmTrackName = cwName(found[0].track);
		}
	}
	if (marks === null || cwCountFrom(marks, startBeat) === 0) {
		// ノートを読めないとき：プラグインが再生中に覚えた位置を使う
		var learned = Array.isArray(req.rhythmMap) ? req.rhythmMap.filter(function (x) {
			return Array.isArray(x) && typeof x[0] === "number" && typeof x[1] === "number" && x[1] > x[0];
		}) : [];
		if (!learned.length) {
			cwWrite("debug.json", cwDiagnose(context, pitch));
			return { error: pitchName + " のノートを Studio One から読めませんでした。一度再生して " + pitchName + " のある区間を通すと、その位置で書けます" };
		}
		marks = learned;
		rhythmTrackName = "再生で覚えた位置";
	}
	marks.sort(function (a, b) { return a[0] - b[0]; });
	var used = [];
	for (var k = 0; k < marks.length; k++) {
		if (marks[k][0] < startBeat - CW_EPS) continue;
		if (used.length && Math.abs(used[used.length - 1][0] - marks[k][0]) < CW_EPS) continue;   // 同じ位置の重なりは1つ
		used.push(marks[k]);
	}

	// ノート1つにコード1つ。足りない・あふれる分は行けるところまで
	var chords = Array.isArray(req.chords) ? req.chords : [];
	var count = Math.min(used.length, chords.length);
	var first = -1, last = -1;
	for (var c = 0; c < count; c++) {
		if (!Array.isArray(chords[c]) || !chords[c].length) continue;
		if (first < 0) first = c;
		last = c;
	}
	var plan = { notes: [], rhythm: used, startSeconds: 0, endSeconds: 0, chordsPlaced: 0 };
	if (first < 0) return plan;
	var rangeStart = used[first][0], rangeEnd = rangeStart;
	for (var d = first; d <= last; d++) rangeEnd = Math.max(rangeEnd, used[d][1]);
	for (var j = first; j <= last; j++) {
		if (!Array.isArray(chords[j]) || !chords[j].length) continue;
		plan.chordsPlaced++;
		for (var q = 0; q < chords[j].length; q++)
			plan.notes.push({ pitch: chords[j][q], beat: used[j][0] - rangeStart, length: used[j][1] - used[j][0] });
	}
	plan.startSeconds = rangeStart * spb;
	plan.endSeconds = rangeEnd * spb;
	return plan;
}

function cwWriteNotes(context, track, req) {
	var root = context.functions ? context.functions.root : null;
	var mp = cwHas(root, "createFunctions") ? root.createFunctions("MusicPartFunctions") : null;
	var mf = cwHas(root, "createFunctions") ? root.createFunctions("MusicFunctions") : null;
	if (!cwHas(mp, "addMusicPart")) return { error: "パートを作る機能が見つかりません" };
	var need = ["createEvent", "insertEvent", "modifyPitch", "modifyVelocity", "resizeEvent", "moveEvent"];
	for (var i = 0; i < need.length; i++) if (!cwHas(mf, need[i])) return { error: "ノートを書く機能が見つかりません" };

	var ranges = Array.isArray(req.clear) ? req.clear.filter(function (x) {
		return Array.isArray(x) && typeof x[0] === "number" && typeof x[1] === "number" && x[1] > x[0];
	}) : [];
	var spb = typeof req.secondsPerBeat === "number" && req.secondsPerBeat > 0 ? req.secondsPerBeat : 0.5;
	var notes = Array.isArray(req.notes) ? req.notes : [];

	// 書く範囲をまるごと含むパートがあれば、パートは残して中のノートだけ入れ替える
	var place = null, reuse = { removed: 0, left: -1, used: "" };
	if (notes.length && req.endSeconds > req.startSeconds) {
		place = cwCoverPlace(track, req.startSeconds, req.endSeconds);
		if (place) {
			var own = ranges.slice();
			if (!req.exactClear) own.push([req.startSeconds, req.endSeconds]);   // exactClear：消すのは clear の範囲だけ
			reuse = cwClearPartNotes(track, place, own, cwRemovers(context, mp, mf), spb);
			if (reuse.left !== 0 || !cwPartAt(track, place)) place = null;   // ノートを消せない：これまで通りパートごと作り直す
		}
	}

	var cleared = cwClear(context, track, ranges, mp, mf, spb, place);
	cleared.notes += place ? reuse.removed : 0;
	if (!cleared.used && reuse.used) cleared.used = reuse.used;
	if (cleared.left > 0)
		cleared.warning = "古いパートを " + cleared.left + " 個消せませんでした（試した方法：" +
			(cleared.tried.join(", ") || "なし") + " / 使える機能：" + cwAvailable(context, mp, mf) + "）";

	if (!notes.length) return { added: 0, cleared: cleared, range: null, reused: false };

	var part = place ? cwPartAt(track, place) : null;
	var offset = part ? (req.startSeconds - place.s) / spb : 0;   // パートの頭から書く範囲の頭までの拍
	if (!part) {
		var s = cwMediaTime(context, req.startSeconds), e = cwMediaTime(context, req.endSeconds);
		if (!s || !e) return { error: "時間の指定が作れません" };
		mp.executeImmediately = true;
		part = mp.addMusicPart(s, e, track);
		mp.executeImmediately = false;
		if (!part) return { error: "パートを作れませんでした（インストゥルメントトラックを選んでください）" };
	}

	var velocity = typeof req.velocity === "number" ? Math.max(0, Math.min(1, req.velocity)) : 0.7;
	var added = 0;
	mf.executeImmediately = true;
	for (var n = 0; n < notes.length; n++) {
		var src = notes[n];
		var note = mf.createEvent("Note");
		if (!note) break;
		mf.insertEvent(part, note);
		mf.modifyPitch(note, src.pitch);
		mf.modifyVelocity(note, velocity);
		mf.resizeEvent(note, src.length);
		mf.moveEvent(note, Math.round((src.beat + offset) * 1e6) / 1e6);
		added++;
	}
	mf.executeImmediately = false;
	return { added: added, cleared: cleared, range: [req.startSeconds, req.endSeconds], reused: !!place,
	         reuseCheck: place ? "" : reuse.left === -1 ? "" : "中のノートを " + reuse.left + " 個消せなかったので作り直し" };
}

function cwSame(a, b) {
	return Array.isArray(a) && Array.isArray(b) && Math.abs(a[0] - b[0]) < CW_EPS && Math.abs(a[1] - b[1]) < CW_EPS;
}

// 変えたコードの場所だけ書き直す準備。依頼に "changed" がなければ null、全部書き直すべきなら { full: 理由 }
// 返す jobs の1つ = コード1つ分：その場所（clear）のノートを消して、そのコードの音を書く
function cwPartialJobs(req, plan) {
	if (!Array.isArray(req.changed) || !req.changed.length) return null;
	var spb = typeof req.secondsPerBeat === "number" && req.secondsPerBeat > 0 ? req.secondsPerBeat : 0.5;
	var jobs = [];
	if (req.mode === "rhythm") {
		// リズム音が前回と違えば、コードの位置そのものが変わっているので全部書き直す
		var used = plan.rhythm || [], prev = Array.isArray(req.writtenRhythm) ? req.writtenRhythm : [];
		var span = typeof req.span === "number" ? req.span : 0;
		for (var k = 0; k < span; k++) {
			if (!used[k] && !prev[k]) continue;
			if (!cwSame(used[k], prev[k])) return { full: "リズム音が動いたので全部" };
		}
		var chords = Array.isArray(req.chords) ? req.chords : [];
		for (var c = 0; c < req.changed.length; c++) {
			var i = req.changed[c];
			if (typeof i !== "number" || i < 0 || i >= used.length) continue;   // リズム音が足りず、書いていない番号
			var s = used[i][0], e = used[i][1];
			// 消すのは次のリズム音の頭まで（重なったリズム音で、次のコードの音を消さないように）
			var ce = i + 1 < used.length ? Math.min(e, used[i + 1][0]) : e;
			var pitches = Array.isArray(chords[i]) ? chords[i] : [];
			jobs.push({ chord: i, clear: [[s * spb, ce * spb]], startSeconds: s * spb, endSeconds: e * spb,
			            notes: pitches.map(function (p) { return { pitch: p, beat: 0, length: e - s }; }) });
		}
		return { jobs: jobs };
	}
	var slots = Array.isArray(req.slots) ? req.slots : [], all = Array.isArray(req.notes) ? req.notes : [];
	for (var j = 0; j < slots.length; j++) {
		var slot = slots[j];
		if (!Array.isArray(slot) || slot.length !== 3 || !(slot[2] > slot[1])) continue;
		var shift = (slot[1] - req.startSeconds) / spb;   // 範囲の頭から、この場所の頭までの拍
		var notes = [];
		for (var n = 0; n < all.length; n++)
			if (all[n].chord === slot[0]) notes.push({ pitch: all[n].pitch, beat: all[n].beat - shift, length: all[n].length });
		jobs.push({ chord: slot[0], clear: [[slot[1], slot[2]]], startSeconds: slot[1], endSeconds: slot[2], notes: notes });
	}
	return { jobs: jobs };
}

function cwRun(context) {
	var req = cwRead("request.json");
	if (!req || !req.id) return null;
	var done = cwRead("result.json");
	if (done && done.id === req.id) return null;   // もう書いた依頼

	var out = { id: req.id, ok: false, message: "", track: "", added: 0 };
	try {
		var found = cwFindTarget(context, typeof req.target === "string" ? req.target : "");
		if (found.error) { out.message = found.error; return out; }
		out.track = cwName(found.track);
		if (req.self && out.track === req.self) {
			out.message = "書き込み先が Chordeley 自身のトラック「" + out.track + "」です。別のトラックを選んで「選択中のトラックへ」を押してください";
			return out;
		}

		var job = req, plan = null;
		if (req.mode === "rhythm") {
			rhythmTrackName = String((req.rhythm && req.rhythm.track) || "");
			plan = cwRhythmPlan(context, req, found.track);
			if (plan.error) { out.message = plan.error; return out; }
			var clear = Array.isArray(req.clear) ? req.clear.slice() : [];
			if (plan.endSeconds > plan.startSeconds) clear.push([plan.startSeconds, plan.endSeconds]);
			job = { clear: clear, notes: plan.notes, startSeconds: plan.startSeconds, endSeconds: plan.endSeconds,
			        velocity: req.velocity, secondsPerBeat: req.secondsPerBeat };
			out.rhythm = plan.rhythm;
			out.chordsPlaced = plan.chordsPlaced;
			out.rhythmTrack = rhythmTrackName;
			out.rhythmSource = rhythmTrackName === "再生で覚えた位置" ? "playback" : "song";
			if (out.rhythmSource === "playback") out.rhythm = undefined;   // プラグイン側の位置をそのまま使う
		}

		var partial = cwPartialJobs(req, plan);
		if (partial && partial.jobs) {
			// 変えたコードの場所だけ。1つずつ、その場所のノートを消して書く
			var sum = { added: 0, parts: 0, notes: 0, skipped: 0, used: "", warning: "", reused: true, done: [] };
			for (var q = 0; q < partial.jobs.length; q++) {
				var pj = partial.jobs[q];
				var pr = cwWriteNotes(context, found.track, { clear: pj.clear, exactClear: true, notes: pj.notes,
					startSeconds: pj.startSeconds, endSeconds: pj.endSeconds, velocity: req.velocity, secondsPerBeat: req.secondsPerBeat });
				if (pr.error) { out.message = pr.error; return out; }
				sum.added += pr.added;
				sum.parts += pr.cleared.parts;
				sum.notes += pr.cleared.notes;
				sum.skipped += pr.cleared.skipped;
				if (!sum.used) sum.used = pr.cleared.used;
				if (!sum.warning && pr.cleared.warning) sum.warning = pr.cleared.warning;
				if (pj.notes.length && !pr.reused) sum.reused = false;
				sum.done.push(pj.chord);
			}
			// 全体の範囲は変わらず返す（プラグインは、次に全部書き直すときの消す範囲に使う）
			var whole = plan ? [plan.startSeconds, plan.endSeconds] : [req.startSeconds, req.endSeconds];
			out.ok = true;
			out.added = sum.added;
			out.range = whole[1] > whole[0] ? whole : null;
			out.deletedParts = sum.parts;
			out.deletedNotes = sum.notes;
			out.removedWith = sum.used;
			out.reusedPart = sum.reused;
			out.partial = sum.done;
			out.message = sum.warning ? sum.warning : sum.skipped ? "一部のパートの中身を消せませんでした（" + sum.skipped + " 個）" : "";
			return out;
		}
		if (partial && partial.full) out.fullReason = partial.full;

		var r = cwWriteNotes(context, found.track, job);
		if (r.error) { out.message = r.error; return out; }
		out.ok = true;
		out.added = r.added;
		out.range = r.range;
		out.deletedParts = r.cleared.parts;
		out.deletedNotes = r.cleared.notes;
		out.removedWith = r.cleared.used;
		out.reusedPart = r.reused;   // true：前のパートを残してノートだけ入れ替えた
		if (r.reuseCheck) out.reuseCheck = r.reuseCheck;
		out.message = r.cleared.warning
			? r.cleared.warning
			: r.cleared.skipped ? "一部のパートの中身を消せませんでした（" + r.cleared.skipped + " 個）" : "";
	} catch (err) {
		out.ok = false;
		out.message = "エラー：" + (err && err.message ? err.message : String(err));
	}
	return out;
}

function ChordeleyWriteTask() {
	this.interfaces = [Host.Interfaces.IEditTask];
	this.prepareEdit = function (context) { return Host.Results.kResultOk; };
	this.performEdit = function (context) {
		var out = null;
		try { out = cwRun(context); } catch (e) {}
		if (out) cwWrite("result.json", out);
		return Host.Results.kResultOk;
	};
}

function createChordeleyWrite() { return new ChordeleyWriteTask(); }
