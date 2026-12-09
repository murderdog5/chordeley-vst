# Chordeley VST3

Chordeley のコード進行を、DAW の再生に合わせて MIDI で送るプラグイン（Windows / VST3）。

## できること
- コードを並べる（Root・Third・Fifth・Seventh・Tension を選ぶ）
- コードの長さを 1/4・1/2・1・2・4 小節から選ぶ（全部のコードに同じ長さを使う）
  - 例：5コードで「1小節」→ 5小節分。「1/4小節」→ 1と1/4小節分
- 「開始小節」から順に鳴らし、最後のコードの後は止まる（繰り返さない）
- 再生中にコードを変えると、その場で鳴り直す
- 「MIDI」枠を DAW へドラッグすると、進行を .mid として置ける（トラック名＝タイトル）
- 入力した進行は曲ファイルに保存される

## 入手方法
1. GitHub の **Actions** → 最新の「Build VST3 (Windows)」を開く
2. 下の **Artifacts** から `Chordeley-VST3-Windows` をダウンロードして展開する
3. 中の `Chordeley.vst3` フォルダを `C:\Program Files\Common Files\VST3\` に置く
4. Studio One を起動し、プラグインの再スキャンを行う

## Studio One での使い方（2本方式）
Studio One は他社製の MIDI エフェクトを差し込めないため、トラックを2本使う。

1. インストゥルメントトラック A に **Chordeley** を読み込む（音は出ない）
2. インストゥルメントトラック B に好きな音源（例：EZkeys 2）を読み込む
3. トラック B の **入力** を「Chordeley」に変える
4. トラック B の **モニター**（スピーカーのボタン）をオンにする
5. 再生すると、Chordeley のコードがトラック B の音源で鳴る

ピアノロールに残したいときは、トラック B を録音するか、「MIDI」枠をドラッグする。

## 自分でビルドする場合
```
cmake -B build -DCHORDELEY_BUILD_TESTS=ON
cmake --build build --config Release --target Chordeley_VST3 ChordeleyTests
```
JUCE 8 を使用（ライセンス：AGPLv3 または JUCE の商用ライセンス）。
