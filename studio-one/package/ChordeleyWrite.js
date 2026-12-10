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

  消し方：範囲にすっぽり入るパートはパートごと消す。はみ出すパートは、範囲内で始まるノートだけ消す。
  部品の呼び方は studio-one-mcp（MIT ライセンス）を参考にした https://github.com/NeanderthalMan/studio-one-mcp
*/

var CW_MAILBOX = "file:///C:/Users/Public/Chordeley/mailbox/";
var CW_EPS = 0.001;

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

function cwDeleter(context, mf) {
	var fns = context.functions;
	if (cwHas(fns, "deleteEvent")) return function (ev) { fns.deleteEvent(ev); };
	if (cwHas(mf, "deleteEvent")) return function (ev) { mf.deleteEvent(ev); };
	if (cwHas(fns, "removeEvent")) return function (ev) { fns.removeEvent(ev); };
	return null;
}

// 消す範囲にかかっているパートとノートを消す
function cwClear(context, track, ranges, mf) {
	var result = { parts: 0, notes: 0, skipped: 0 };
	if (!ranges.length) return result;
	var del = cwDeleter(context, mf);
	var parts = cwIterate(track) || [];
	var beatRanges = [];
	for (var r = 0; r < ranges.length; r++) {
		var bs = cwBeats(context, ranges[r][0]), be = cwBeats(context, ranges[r][1]);
		if (bs !== null && be !== null) beatRanges.push([bs, be]);
	}

	for (var i = 0; i < parts.length; i++) {
		var p = parts[i];
		var s = cwSeconds(p.startTime), e = cwSeconds(p.endTime);
		if (s === null || e === null || !cwOverlaps(s, e, ranges)) continue;

		if (del && cwInside(s, e, ranges)) { del(p); result.parts++; continue; }

		// はみ出すパート：範囲内で始まるノートだけ消す
		var notes = cwIterate(p), partBeat = cwBeats(context, s);
		if (!del || notes === null || partBeat === null) { result.skipped++; continue; }
		for (var n = 0; n < notes.length; n++) {
			var st = notes[n].startTime;
			if (!st || typeof st.time !== "number") continue;
			var abs = partBeat + st.time;
			for (var k = 0; k < beatRanges.length; k++) {
				if (abs >= beatRanges[k][0] - CW_EPS && abs < beatRanges[k][1] - CW_EPS) { del(notes[n]); result.notes++; break; }
			}
		}
	}
	return result;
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
	var cleared = cwClear(context, track, ranges, mf);

	var notes = Array.isArray(req.notes) ? req.notes : [];
	if (!notes.length) return { added: 0, cleared: cleared };

	var s = cwMediaTime(context, req.startSeconds), e = cwMediaTime(context, req.endSeconds);
	if (!s || !e) return { error: "時間の指定が作れません" };

	mp.executeImmediately = true;
	var part = mp.addMusicPart(s, e, track);
	mp.executeImmediately = false;
	if (!part) return { error: "パートを作れませんでした（インストゥルメントトラックを選んでください）" };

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
		mf.moveEvent(note, src.beat);
		added++;
	}
	mf.executeImmediately = false;
	return { added: added, cleared: cleared };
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

		var r = cwWriteNotes(context, found.track, req);
		if (r.error) { out.message = r.error; return out; }
		out.ok = true;
		out.added = r.added;
		out.deletedParts = r.cleared.parts;
		out.deletedNotes = r.cleared.notes;
		out.message = r.cleared.skipped
			? "一部のパートの中身を消せませんでした（" + r.cleared.skipped + " 個）"
			: "";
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
