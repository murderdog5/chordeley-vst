/*
  ChordeleyWrite.js を Studio One の代わりの偽物で動かして確かめる（node Tests/studio_one_mock.js）
  偽物の曲：120BPM（1拍 = 0.5秒）。トラック「Chordeley」「Piano」「Bass」、Piano を選択中
*/
"use strict";
const fs = require("fs"), path = require("path"), vm = require("vm"), assert = require("assert");

const files = {};   // 受け渡し用フォルダの中身（名前 → 文字列）
const MAILBOX = "file:///C:/Users/Public/Chordeley/mailbox/";
const fileName = (url) => url.replace(MAILBOX, "");

// mode "real"：実際の Studio One で起きたこと（deleteEvent では消えない）を真似る。removeEvent はすぐ消える
// mode "none"：消す機能がない
// mode "partsOnly"：removeEvent はパートだけ消せて、ノートは消せない
function makeSong(mode = "real") {
  const deleted = [];
  const mkTrack = (name) => ({ name, parts: [], createIterator() { return iter(this.parts.filter(p => !p.deleted)); } });
  const tracks = [mkTrack("Chordeley"), mkTrack("Piano"), mkTrack("Bass")];
  const time = (sec) => ({ seconds: sec, as(fmt) { return fmt === 2 ? this.seconds / 0.5 : this.seconds; } });
  // 実際の Studio One と同じく、パートの createIterator() はノートを返さず、
  // createSequenceIterator() が「曲の頭からの秒」付きのノートを返す
  const mkPart = (track, s, e, notes) => {
    const p = { startTime: time(s), endTime: time(e), notes: notes || [], track,
                createIterator() { return iter([]); },
                createSequenceIterator() {
                  const list = this.notes.filter(n => !n.deleted).map(n => {
                    const st = n.startTime.time;
                    const en = n.endTime && typeof n.endTime.time === "number" ? n.endTime.time : st + (n.length || 0);
                    return { pitch: n.pitch, _orig: n,
                             startTime: { seconds: s + st * 0.5, musical: s / 0.5 + st },
                             endTime: { seconds: s + en * 0.5, musical: s / 0.5 + en } };
                  });
                  let i = 0;
                  return { done: () => i >= list.length, next: () => list[i++] };
                } };
    track.parts.push(p); return p;
  };
  const selected = { list: [tracks[1]] };
  const mainTrackList = {
    get numTracks() { return tracks.length; }, getTrack: (i) => tracks[i],
    get numSelectedTracks() { return selected.list.length; }, getSelectedTrack: (i) => selected.list[i]
  };
  const context = {
    mainTrackList,
    functions: {
      newMediaTime: () => time(0),
      executeImmediately: false,
      deleteEvent: mode === "real" ? () => {} : undefined,   // トラック単位の編集では効かなかった
      removeEvent: mode === "real" ? function (ev) { if (this.executeImmediately) { ev.deleted = true; if (ev._orig) ev._orig.deleted = true; } }
                 : mode === "partsOnly" ? function (ev) { if (this.executeImmediately && ev.createSequenceIterator) ev.deleted = true; } : undefined,
      root: { createFunctions(kind) {
        if (kind === "MusicPartFunctions") return { addMusicPart: (s, e, t) => mkPart(t, s.seconds, e.seconds) };
        if (kind === "MusicFunctions") return {
          createEvent: () => ({ pitch: 0, velocity: 0, startTime: { time: 0 }, length: 0 }),
          insertEvent: (part, n) => part.notes.push(n),
          modifyPitch: (n, p) => { n.pitch = p; }, modifyVelocity: (n, v) => { n.velocity = v; },
          resizeEvent: (n, l) => { n.length = l; }, moveEvent: (n, b) => { n.startTime.time = b; }
        };
        return null;
      } }
    }
  };
  const finishEdit = () => { deleted.forEach(ev => { ev.deleted = true; }); deleted.length = 0; };
  return { tracks, context, selected, mkPart, finishEdit };
}

function iter(list) { let i = 0; return { next: () => (i < list.length ? list[i++] : null) }; }

const Host = {
  Url: (u) => u,
  IO: {
    File: (u) => ({ exists: () => fileName(u) in files }),
    openTextFile: (u) => ({ readLine: () => files[fileName(u)].split("\n")[0], close() {} }),
    createTextFile: (u) => { files[fileName(u)] = ""; return { writeString: (s) => { files[fileName(u)] += s; }, close() {} }; }
  },
  Objects: { getObjectByUrl: () => null },
  Interfaces: { IEditTask: "IEditTask" },
  Results: { kResultOk: 0 }
};

const sandbox = { Host, JSON, Math, Array, String };
vm.createContext(sandbox);
vm.runInContext(fs.readFileSync(path.join(__dirname, "../studio-one/package/ChordeleyWrite.js"), "utf8"), sandbox);

function runTask(song, request) {
  files["request.json"] = "\uFEFF" + JSON.stringify(request) + "\n";
  const task = sandbox.createChordeleyWrite();
  assert.strictEqual(task.performEdit(song.context), 0);
  song.finishEdit();
  return JSON.parse(files["result.json"]);
}

const live = (t) => t.parts.filter(p => !p.deleted);
const liveNotes = (p) => p.notes.filter(n => !n.deleted);
let passed = 0;
function ok(cond, what) { assert.ok(cond, what); console.log("  OK   " + what); passed++; }

const song = makeSong();
const [chordeleyTrack, piano, bass] = song.tracks;
const C = [48, 52, 55], G = [55, 59, 62];
const notesOf = (chords, beats) => chords.flatMap((c, i) => c.map(p => ({ pitch: p, beat: i * beats, length: beats })));

// 1回目：選択中（Piano）へ C G を1小節ずつ（0〜4秒）
let r = runTask(song, { id: "a", target: "", startSeconds: 0, endSeconds: 4, clear: [[0, 4]], velocity: 0.5, notes: notesOf([C, G], 4) });
ok(r.ok && r.track === "Piano" && r.added === 6, "選択中の Piano に6音書く: " + JSON.stringify(r));
ok(live(piano).length === 1 && live(chordeleyTrack).length === 0, "パートは Piano に1つだけ");
const p1 = live(piano)[0];
ok(p1.startTime.seconds === 0 && p1.endTime.seconds === 4 && liveNotes(p1)[3].startTime.time === 4 && liveNotes(p1)[3].length === 4, "G は4拍目から4拍");

// 同じ依頼が2回来ても書かない
r = runTask(song, { id: "a", target: "", startSeconds: 0, endSeconds: 4, clear: [[0, 4]], velocity: 0.5, notes: notesOf([C, G], 4) });
ok(live(piano).length === 1, "同じ id の依頼は1回だけ");

// ユーザーのパート：範囲を越える 3〜8秒（6拍目と14拍目にノート）を置いておく
const user = song.mkPart(piano, 3, 8, [{ pitch: 70, startTime: { time: 0 } }, { pitch: 72, startTime: { time: 8 } }]);

// 2回目：宛先 Piano、コードを3つにして 0〜6秒。前回の範囲 0〜4秒 も消す
song.selected.list = [bass];   // 選択が変わっても宛先は Piano のまま
r = runTask(song, { id: "b", target: "Piano", startSeconds: 0, endSeconds: 6, clear: [[0, 6], [0, 4]], velocity: 0.5, notes: notesOf([C, G, C], 4) });
ok(r.ok && r.track === "Piano" && r.added === 9 && r.deletedParts === 1 && r.removedWith === "removeEvent" && r.message === "", "宛先 Piano に書き直し、前のパートは removeEvent で丸ごと消す: " + JSON.stringify(r));
ok(live(bass).length === 0, "選択中の Bass には書かない");
ok(liveNotes(user).length === 1 && liveNotes(user)[0].pitch === 72 && r.deletedNotes === 1,
   "はみ出すユーザーのパートは、範囲内（6拍目）のノートだけ消え、範囲外（14拍目）は残る");

// 消す機能がないときは、理由を返す
{
  const s2 = makeSong("none");
  runTask(s2, { id: "n1", target: "Piano", startSeconds: 0, endSeconds: 2, clear: [[0, 2]], velocity: 0.5, notes: notesOf([C], 4) });
  const r2 = runTask(s2, { id: "n2", target: "Piano", startSeconds: 0, endSeconds: 2, clear: [[0, 2]], velocity: 0.5, notes: notesOf([C], 4) });
  ok(r2.ok && /消せませんでした/.test(r2.message) && /使える機能：なし/.test(r2.message), "消せないときは理由を表示: " + r2.message);
}

// 宛先の名前が見つからない
r = runTask(song, { id: "c", target: "Strings", startSeconds: 0, endSeconds: 2, clear: [], velocity: 0.5, notes: notesOf([C], 4) });
ok(!r.ok && /見つかりません/.test(r.message), "宛先がなければエラー: " + r.message);

// 何も選択していない
song.selected.list = [];
r = runTask(song, { id: "d", target: "", startSeconds: 0, endSeconds: 2, clear: [], velocity: 0.5, notes: notesOf([C], 4) });
ok(!r.ok && /選択/.test(r.message), "選択なしならエラー: " + r.message);

// コードが空：消すだけ
r = runTask(song, { id: "e", target: "Piano", startSeconds: 0, endSeconds: 0, clear: [[0, 6]], velocity: 0.5, notes: [] });
ok(r.ok && r.added === 0 && live(piano).length === 1, "空の進行なら消すだけ（ユーザーのパートは残る）");

// ===== リズム入力 =====
// 例（ご要望の通り）：C → G → C、Chordeley のトラックの C-1（12）に
//   1/8音符、1/8休符、1/4音符、3/8休符、1/8音符 → 拍で [0,0.5] [1,2] [3.5,4]
{
  const s3 = makeSong();
  const [chordeleyT, pianoT] = s3.tracks;
  const rnote = (t, len) => ({ pitch: 12, startTime: { time: t }, endTime: { time: t + len } });
  s3.mkPart(chordeleyT, 0, 2, [rnote(0, 0.5), rnote(1, 1), rnote(3.5, 0.5), { pitch: 60, startTime: { time: 2 }, endTime: { time: 3 } }]);
  const rreq = (id, extra) => Object.assign({ id, target: "Piano", self: "Chordeley", mode: "rhythm", secondsPerBeat: 0.5, velocity: 0.5, clear: [],
      rhythm: { track: "Chordeley", pitch: 12, startBeat: 0 }, chords: [C, G, C] }, extra || {});

  let rr = runTask(s3, rreq("r1"));
  const part = live(pianoT)[0];
  const placed = liveNotes(part).map(n => n.pitch + "@" + n.startTime.time + "+" + n.length).join(" ");
  ok(rr.ok && rr.added === 9 && live(pianoT).length === 1 && part.startTime.seconds === 0 && part.endTime.seconds === 2,
     "リズム入力：0〜1小節のパートに9音: " + JSON.stringify(rr.range));
  ok(placed === "48@0+0.5 52@0+0.5 55@0+0.5 55@1+1 59@1+1 62@1+1 48@3.5+0.5 52@3.5+0.5 55@3.5+0.5",
     "C が 0〜1/8、G が 1/4〜1/2、C が 7/8〜1小節: " + placed);
  ok(rr.rhythm.length === 3 && rr.rhythm[1][0] === 1 && rr.rhythm[1][1] === 2, "読んだリズム音の位置を返す（C-1 以外のノートは無視）");

  // コードがあふれる（4つ・リズム3つ）→ 3つまで。2回目は前のパートを置き換える
  rr = runTask(s3, rreq("r2", { chords: [G, C, G, C], clear: [[0, 2]] }));
  ok(rr.ok && rr.chordsPlaced === 3 && live(pianoT).length === 1, "コードがあふれたら3つまで書き、前のパートは置き換え");

  // 開始位置を 1拍目にすると、1つ目のコードは [1,2] から
  rr = runTask(s3, rreq("r3", { rhythm: { track: "Chordeley", pitch: 12, startBeat: 1 }, clear: [[0, 2]] }));
  ok(rr.ok && rr.chordsPlaced === 2 && rr.range[0] === 0.5 && rr.range[1] === 2, "開始を1拍目にすると、C は1拍目・G は3.5拍目（リズムが足りない分は書かない）");

  // Chordeley 自身のトラックには書かない
  rr = runTask(s3, rreq("r4", { target: "Chordeley" }));
  ok(!rr.ok && /自身のトラック/.test(rr.message), "書き込み先が Chordeley 自身ならエラー: " + rr.message);

  // Studio One がトラック名を教えてくれないとき：C-1 のあるトラックを探す
  const noName = { track: "", pitch: 12, startBeat: 0 };
  rr = runTask(s3, rreq("r5", { self: "", rhythm: noName, clear: [[0, 2]] }));
  ok(rr.ok && rr.rhythmTrack === "Chordeley" && rr.chordsPlaced === 3, "名前なしでも C-1 のあるトラック「Chordeley」を見つけて書く: " + rr.rhythmTrack);
  rr = runTask(s3, rreq("r6", { self: "", rhythm: noName, target: "Chordeley" }));
  ok(!rr.ok && /C-1 のノートがあります/.test(rr.message), "名前なしで書き込み先が Chordeley のトラックならエラー: " + rr.message);
  rr = runTask(s3, rreq("r7", { self: "", rhythm: { track: "", pitch: 12, startBeat: 10 } }));
  ok(!rr.ok && /より後に C-1 のノートがありません/.test(rr.message), "開始位置より後に C-1 がなければエラー: " + rr.message);
}

// ===== 再生なしで読める：パートが2小節目から（曲の頭からの位置で読む） =====
{
  const s5 = makeSong();
  const [chordeleyT, pianoT] = s5.tracks;
  const rnote = (t, len) => ({ pitch: 12, startTime: { time: t }, endTime: { time: t + len } });
  s5.mkPart(chordeleyT, 2, 4, [rnote(0, 0.5), rnote(1, 1), rnote(3.5, 0.5)]);   // 2小節目（4拍目〜8拍目）
  const r5 = runTask(s5, { id: "q1", target: "Piano", self: "", mode: "rhythm", secondsPerBeat: 0.5, velocity: 0.5, clear: [],
                           rhythm: { track: "", pitch: 12, startBeat: 4 }, chords: [C, G, C] });
  const part = live(pianoT)[0];
  const placed = liveNotes(part).map(n => n.pitch + "@" + n.startTime.time).join(" ");
  ok(r5.ok && r5.rhythmTrack === "Chordeley" && part.startTime.seconds === 2 && part.endTime.seconds === 4
     && placed === "48@0 52@0 55@0 55@1 59@1 62@1 48@3.5 52@3.5 55@3.5" && r5.rhythm[0][0] === 4,
     "再生なしで、2小節目の C-1 を読んで2小節目に書く: " + placed);
}

// ===== パートの中のノートを読めないとき =====
{
  const s4 = makeSong();
  const [chordeleyT, pianoT] = s4.tracks;
  const hidden = s4.mkPart(chordeleyT, 0, 2, [{ pitch: 12, startTime: { time: 1 }, endTime: { time: 2 } }]);
  hidden.createIterator = undefined;   // 中身を読む方法がない
  hidden.createSequenceIterator = undefined;
  const base = { target: "Piano", self: "", mode: "rhythm", secondsPerBeat: 0.5, velocity: 0.5, clear: [],
                 rhythm: { track: "", pitch: 12, startBeat: 0 }, chords: [C, G, C] };

  let r4 = runTask(s4, Object.assign({ id: "h1" }, base));
  ok(!r4.ok && /再生して/.test(r4.message) && JSON.parse(files["debug.json"]).tracks.length === 3,
     "読めず、再生で覚えた位置もなければ案内を出し、調査用の debug.json を残す: " + r4.message);

  r4 = runTask(s4, Object.assign({ id: "h2", rhythmMap: [[0, 0.5], [1, 2], [3.5, 4]] }, base));
  const placed = liveNotes(live(pianoT)[0]).map(n => n.pitch + "@" + n.startTime.time + "+" + n.length).join(" ");
  ok(r4.ok && r4.rhythmTrack === "再生で覚えた位置" && r4.rhythm === undefined
     && placed === "48@0+0.5 52@0+0.5 55@0+0.5 55@1+1 59@1+1 62@1+1 48@3.5+0.5 52@3.5+0.5 55@3.5+0.5",
     "再生で覚えた位置があれば、その位置で書く: " + placed);
}

// ===== ノートだけ編集：同じ範囲を覆うパートがあれば、パートは残して中のノートだけ入れ替える =====
{
  const s6 = makeSong();
  const pianoT = s6.tracks[1];
  const F = [53, 57, 60];
  let r6 = runTask(s6, { id: "e1", target: "Piano", startSeconds: 0, endSeconds: 4, clear: [[0, 4]], velocity: 0.5, notes: notesOf([C, G], 4) });
  const first = live(pianoT)[0];
  ok(r6.ok && r6.reusedPart === false, "1回目はパートを作る");

  // コードを1か所（G → F）変えて書き直す：同じパートのまま、ノートだけ F に
  r6 = runTask(s6, { id: "e2", target: "Piano", startSeconds: 0, endSeconds: 4, clear: [[0, 4], [0, 4]], velocity: 0.5, notes: notesOf([C, F], 4) });
  const pitches = liveNotes(first).map(n => n.pitch + "@" + n.startTime.time).join(" ");
  ok(r6.ok && r6.reusedPart === true && r6.deletedParts === 0 && r6.deletedNotes === 6 && live(pianoT).length === 1 && live(pianoT)[0] === first,
     "コードを変えても、パートは同じ物のまま（作り直さない）: " + JSON.stringify(r6));
  ok(pitches === "48@0 52@0 55@0 53@4 57@4 60@4", "中のノートだけ C F に入れ替わる: " + pitches);

  // 進行が短くなった（C だけ・0〜2秒）：パートは残し、0〜4秒にあったノートは全部消して C だけ
  r6 = runTask(s6, { id: "e3", target: "Piano", startSeconds: 0, endSeconds: 2, clear: [[0, 2], [0, 4]], velocity: 0.5, notes: notesOf([C], 4) });
  ok(r6.ok && r6.reusedPart === true && live(pianoT)[0] === first && liveNotes(first).map(n => n.pitch).join(",") === "48,52,55",
     "短くなってもパートは残り、余ったノートは消える");

  // 重なって残っていた同じ位置のパートは1つにまとめる（前の不具合で重なったもの）
  s6.mkPart(pianoT, 0, 4, [{ pitch: 40, startTime: { time: 0 }, length: 1 }]);
  r6 = runTask(s6, { id: "e4", target: "Piano", startSeconds: 0, endSeconds: 2, clear: [[0, 2], [0, 4]], velocity: 0.5, notes: notesOf([G], 4) });
  ok(r6.ok && r6.reusedPart === true && live(pianoT).length === 1 && live(pianoT)[0] === first, "重なった同じ位置のパートは消して1つにする");
}

// ===== 長いパートの途中に書く：パートの頭からずらして入れる。範囲外のノートは残す =====
{
  const s7 = makeSong();
  const pianoT = s7.tracks[1];
  const big = s7.mkPart(pianoT, 0, 8, [{ pitch: 40, startTime: { time: 4 }, length: 1 }, { pitch: 41, startTime: { time: 12 }, length: 1 }]);
  const r7 = runTask(s7, { id: "l1", target: "Piano", startSeconds: 2, endSeconds: 4, clear: [[2, 4]], velocity: 0.5, notes: notesOf([C], 4) });
  const placed = liveNotes(big).map(n => n.pitch + "@" + n.startTime.time).join(" ");
  ok(r7.ok && r7.reusedPart === true && live(pianoT).length === 1 && placed === "41@12 48@4 52@4 55@4",
     "0〜8秒のパートの 2〜4秒（4拍目〜）に書き、範囲外（12拍目）のノートは残す: " + placed);
}

// ===== ノートを消せない Studio One：これまで通りパートごと作り直す（重ならない） =====
{
  const s8 = makeSong("partsOnly");
  const pianoT = s8.tracks[1];
  runTask(s8, { id: "p1", target: "Piano", startSeconds: 0, endSeconds: 4, clear: [[0, 4]], velocity: 0.5, notes: notesOf([C, G], 4) });
  const r8 = runTask(s8, { id: "p2", target: "Piano", startSeconds: 0, endSeconds: 4, clear: [[0, 4], [0, 4]], velocity: 0.5, notes: notesOf([G, C], 4) });
  ok(r8.ok && r8.reusedPart === false && /作り直し/.test(r8.reuseCheck) && live(pianoT).length === 1 && liveNotes(live(pianoT)[0]).length === 6,
     "ノートを消せなければ、パートごと作り直す（重ならない）: " + r8.reuseCheck);
}

// ===== リズム入力でも、コードを変えたらノートだけ入れ替える =====
{
  const s9 = makeSong();
  const [chordeleyT, pianoT] = s9.tracks;
  const rnote = (t, len) => ({ pitch: 12, startTime: { time: t }, endTime: { time: t + len } });
  s9.mkPart(chordeleyT, 0, 2, [rnote(0, 0.5), rnote(1, 1), rnote(3.5, 0.5)]);
  const rreq = (id, chords, clear) => ({ id, target: "Piano", self: "", mode: "rhythm", secondsPerBeat: 0.5, velocity: 0.5, clear,
      rhythm: { track: "", pitch: 12, startBeat: 0 }, chords });
  runTask(s9, rreq("k1", [C, G, C], []));
  const first = live(pianoT)[0];
  const r9 = runTask(s9, rreq("k2", [C, C, G], [[0, 2]]));
  const placed = liveNotes(first).map(n => n.pitch + "@" + n.startTime.time).join(" ");
  ok(r9.ok && r9.reusedPart === true && live(pianoT).length === 1 && live(pianoT)[0] === first
     && placed === "48@0 52@0 55@0 48@1 52@1 55@1 55@3.5 59@3.5 62@3.5",
     "リズム入力でもパートはそのまま、ノートだけ入れ替わる: " + placed);
}

// ===== 変えたコードの場所だけ書き直す（手で直したボイシングは残る） =====
// 例：C → G → Am → F（1コード1小節 = 2秒）を書き、G と Am を手で直した後、F を Dm に変える
{
  const s10 = makeSong();
  const pianoT = s10.tracks[1];
  const Am = [57, 60, 64], F = [53, 57, 60], Dm = [50, 53, 57];
  const withIndex = (chords, beats) => chords.flatMap((c, i) => c.map(p => ({ pitch: p, beat: i * beats, length: beats, chord: i })));
  const show = (part) => liveNotes(part).map(n => n.pitch + "@" + n.startTime.time).sort().join(" ");
  runTask(s10, { id: "w1", target: "Piano", startSeconds: 0, endSeconds: 8, clear: [[0, 8]], velocity: 0.5, notes: withIndex([C, G, Am, F], 4) });
  const part = live(pianoT)[0];
  liveNotes(part).find(n => n.pitch === 59).pitch = 71;   // G の B を1オクターブ上へ（手で直した）
  liveNotes(part).find(n => n.pitch === 64).pitch = 76;   // Am の E を1オクターブ上へ
  part.notes.push({ pitch: 79, startTime: { time: 10 }, length: 1 });   // Am の途中に1音足した

  let r10 = runTask(s10, { id: "w2", target: "Piano", startSeconds: 0, endSeconds: 8, clear: [[0, 8], [0, 8]], velocity: 0.5,
                           notes: withIndex([C, G, Am, Dm], 4), changed: [3], slots: [[3, 6, 8]] });
  ok(r10.ok && JSON.stringify(r10.partial) === "[3]" && r10.reusedPart === true && r10.added === 3 && r10.deletedNotes === 3
     && JSON.stringify(r10.range) === "[0,8]" && live(pianoT).length === 1 && live(pianoT)[0] === part,
     "F → Dm：4番目の場所だけ書き直す（パートは同じ物）: " + JSON.stringify(r10));
  ok(show(part) === "48@0 50@12 52@0 53@12 55@0 55@4 57@12 57@8 60@8 62@4 71@4 76@8 79@10",
     "手で直した G（B → 1オクターブ上）と Am（E → 上・足した音）は残り、F だけ Dm に: " + show(part));

  // 最後のコードを消した：4番目の場所のノートだけ消える。全体の範囲は 0〜6秒に
  r10 = runTask(s10, { id: "w3", target: "Piano", startSeconds: 0, endSeconds: 6, clear: [[0, 6], [0, 8]], velocity: 0.5,
                       notes: withIndex([C, G, Am], 4), changed: [3], slots: [[3, 6, 8]] });
  ok(r10.ok && r10.added === 0 && JSON.stringify(r10.range) === "[0,6]" && show(part) === "48@0 52@0 55@0 55@4 57@8 60@8 62@4 71@4 76@8 79@10",
     "最後のコードを消すと、その場所のノートだけ消え、手で直した音は残る: " + show(part));

  // 後ろにコードを足した：足した場所（6〜8秒）だけ書く。パートは 0〜8秒 のまま残っているので、その中に入れる
  r10 = runTask(s10, { id: "w4", target: "Piano", startSeconds: 0, endSeconds: 8, clear: [[0, 8], [0, 6]], velocity: 0.5,
                       notes: withIndex([C, G, Am, F], 4), changed: [3], slots: [[3, 6, 8]] });
  ok(r10.ok && r10.added === 3 && r10.reusedPart === true && live(pianoT).length === 1 && show(part) === "48@0 52@0 53@12 55@0 55@4 57@12 57@8 60@12 60@8 62@4 71@4 76@8 79@10",
     "後ろに足したコードだけ書き、手で直した音は触らない: " + show(part));

  // パートの外（8〜10秒）に5つ目を足した：その場所に新しいパートを作り、前のパートは触らない
  r10 = runTask(s10, { id: "w4b", target: "Piano", startSeconds: 0, endSeconds: 10, clear: [[0, 10], [0, 8]], velocity: 0.5,
                       notes: withIndex([C, G, Am, F, C], 4), changed: [4], slots: [[4, 8, 10]] });
  ok(r10.ok && r10.added === 3 && live(pianoT).length === 2 && liveNotes(part).length === 13
     && live(pianoT)[1].startTime.seconds === 8 && live(pianoT)[1].endTime.seconds === 10 && JSON.stringify(r10.range) === "[0,10]",
     "パートの外に足したコードは、その場所（8〜10秒）に新しいパートで書く");

  // 依頼に changed がなければ（「もう一度書く」）、これまで通り全部書き直す
  r10 = runTask(s10, { id: "w5", target: "Piano", startSeconds: 0, endSeconds: 10, clear: [[0, 10], [0, 10]], velocity: 0.5, notes: withIndex([C, G, Am, F, C], 4) });
  const all = live(pianoT).map(show).join(" ");
  ok(r10.ok && r10.partial === undefined && r10.added === 15 && all.indexOf("71@4") < 0 && all.indexOf("79@10") < 0,
     "「もう一度書く」は全部書き直す（手で直した音も戻る）: " + all);
}

// ===== リズム入力でも、変えたコードの場所だけ書き直す =====
{
  const s11 = makeSong();
  const [chordeleyT, pianoT] = s11.tracks;
  const Am = [57, 60, 64], F = [53, 57, 60], Dm = [50, 53, 57];
  const rnote = (t, len) => ({ pitch: 12, startTime: { time: t }, endTime: { time: t + len } });
  const marks = s11.mkPart(chordeleyT, 0, 4, [rnote(0, 2), rnote(2, 2), rnote(4, 1), rnote(6, 2)]);
  const show = (part) => liveNotes(part).map(n => n.pitch + "@" + n.startTime.time).sort().join(" ");
  const rreq = (id, chords, extra) => Object.assign({ id, target: "Piano", self: "", mode: "rhythm", secondsPerBeat: 0.5, velocity: 0.5,
      clear: [[0, 4]], rhythm: { track: "", pitch: 12, startBeat: 0 }, chords }, extra || {});
  const r1 = runTask(s11, rreq("y1", [C, G, Am, F]));
  const part = live(pianoT)[0];
  liveNotes(part).find(n => n.pitch === 59).pitch = 71;   // G を手で直した

  let r11 = runTask(s11, rreq("y2", [C, G, Am, Dm], { changed: [3], writtenRhythm: r1.rhythm, span: 4 }));
  ok(r11.ok && JSON.stringify(r11.partial) === "[3]" && live(pianoT).length === 1 && show(part) === "48@0 50@6 52@0 53@6 55@0 55@2 57@4 57@6 60@4 62@2 64@4 71@2",
     "リズム入力：F → Dm で4番目の場所だけ書き直し、手で直した G は残る: " + show(part));

  // リズム音（C-1）を動かした後にコードを変えた：位置が変わっているので全部書き直す
  marks.notes[3].startTime.time = 7; marks.notes[3].endTime.time = 8;
  r11 = runTask(s11, rreq("y3", [C, G, Am, F], { changed: [3], writtenRhythm: r1.rhythm, span: 4 }));
  ok(r11.ok && r11.partial === undefined && /リズム音が動いた/.test(r11.fullReason) && r11.added === 12 && show(part).indexOf("71@2") < 0,
     "リズム音が動いていたら、全部書き直す: " + r11.fullReason);

  // 重なったリズム音（[0,2] と [1,3]）：1番目を変えても、1拍目から始まる2番目の音は消さない
  const s12 = makeSong();
  const [ct, pt] = s12.tracks;
  s12.mkPart(ct, 0, 2, [rnote(0, 2), rnote(1, 2)]);
  const q1 = runTask(s12, rreq("z1", [C, G]));
  runTask(s12, rreq("z2", [F, G], { changed: [0], writtenRhythm: q1.rhythm, span: 2 }));
  ok(show(live(pt)[0]) === "53@0 55@1 57@0 59@1 60@0 62@1", "重なったリズム音でも、変えたコードの音だけ入れ替わる: " + show(live(pt)[0]));
}

console.log("ALL PASSED (" + passed + ")");
