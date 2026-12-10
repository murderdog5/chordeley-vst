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
- **Studio One のピアノロールへ自動で書く**（下の「ピアノロールへ自動で書く」）

## 入手方法
1. GitHub の **Actions** → 最新の「Build VST3 (Windows)」を開く
2. 下の **Artifacts** から `Chordeley-Windows` をダウンロードして展開する
3. Studio One を終了し、`Chordeley\install.bat` をダブルクリック（管理者の確認が出たら「はい」）
   - VST3・編集コマンド・外部デバイスを、それぞれの場所へコピーする
4. Studio One を起動し、プラグインの再スキャンを行う

## Studio One での使い方（2本方式）
Studio One は他社製の MIDI エフェクトを差し込めないため、トラックを2本使う。

1. インストゥルメントトラック A に **Chordeley** を読み込む（音は出ない）
2. インストゥルメントトラック B に好きな音源（例：EZkeys 2）を読み込む
3. トラック B の **入力** を「Chordeley」に変える
4. トラック B の **モニター**（スピーカーのボタン）をオンにする
5. 再生すると、Chordeley のコードがトラック B の音源で鳴る

ピアノロールに残したいときは、トラック B を録音するか、「MIDI」枠をドラッグする。
または次の「ピアノロールへ自動で書く」を使う。

## ピアノロールへ自動で書く（Studio One 6）
コードを変えると、0.3秒後に書き込み先トラックの該当範囲が書き換わる。

### 最初に1回だけ
1. [loopMIDI](https://www.tobias-erichsen.de/software/loopmidi.html) を入れ、ポート名 `Chordeley` で「+」を押してポートを作る
   - loopMIDI は Windows 起動時に自動で起動する設定にしておく
2. `install.bat` を実行済みであること
3. Studio One を起動 → **Studio One メニュー → オプション → 外部デバイス → 追加**
4. 左の一覧から **Chordeley → Chordeley Link** を選び、
   **受信元＝Chordeley**（loopMIDI のポート）、**送信先＝なし** で OK

### 使うとき
1. 書き込み先のインストゥルメントトラック（例：トラック B）をクリックして選ぶ
2. Chordeley の画面下の **「選択中のトラックへ」** を押す → そのトラックに書かれ、以後の書き込み先になる
3. あとはコードや長さを変えるたびに自動で書き換わる（「Studio One に反映」のチェックで オン・オフ）

### 書き換えのルール
- 範囲＝「開始小節」から、最後のコードの終わりまで（例：4コード・1小節・開始1小節目 → 1〜4小節目）
- 範囲にすっぽり入るパートは消して、新しいパートに書き直す
- 範囲からはみ出すパートは、範囲内で始まるノートだけ消す
- 書くたびに Studio One の「元に戻す」（Ctrl+Z）の履歴に1つ残る
- テンポが途中で変わる曲では位置がずれる（テンポ一定を前提にしている）

## 自分でビルドする場合
```
cmake -B build -DCHORDELEY_BUILD_TESTS=ON
cmake --build build --config Release --target Chordeley_VST3 ChordeleyTests
```
JUCE 8 を使用（ライセンス：AGPLv3 または JUCE の商用ライセンス）。
Studio One 用スクリプトの作り方は [studio-one-mcp](https://github.com/NeanderthalMan/studio-one-mcp)（MIT ライセンス）を参考にした。
