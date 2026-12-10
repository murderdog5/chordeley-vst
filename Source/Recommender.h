#pragma once

#include "ChordModel.h"
#include <juce_core/juce_core.h>
#include <atomic>
#include <functional>
#include <memory>

/*
  推薦エンジン（Chordeley アプリ）に問い合わせる。
  アプリを起動すると 127.0.0.1:8000 に窓口ができる（main.py）。
  そこへ「今の進行・選択中の位置・モデル・冒険度」を送ると、選択中のコードの置き換え候補が返る。
  例：C → [選択中] → F → G、モデル Pitch12 → 候補 Am, Em, Dm …
*/
namespace chordeley
{
    // アプリと同じモデルの一覧（先頭が既定）
    struct RecommendModel { const char* id; const char* name; };
    const std::vector<RecommendModel>& recommendModels();

    struct RecommendSettings
    {
        juce::String modelId = "pitch12_full_v1_epoch2";
        double adventure = 0.1;   // 冒険度 0〜1（アプリの Adventure と同じ。0.1 = 10%）
        int topK = 3;             // 上位いくつまで受け取るか
    };

    struct Recommendation
    {
        juce::String label;        // モデルのコード名（例："Am7"）
        Chord chord;               // 読めたときの中身
        bool usable = false;       // VST のコードにできたか（分数コードなどは false）
        double probability = 0.0;  // 0〜1
        int rank = 0;              // 何位か（1〜）
    };

    struct RecommendResult
    {
        std::vector<Recommendation> items;
        juce::String error;        // 空なら成功
    };

    // アプリの形式のコード：{"root":"A","third":"min","fifth":"perfect","seventh":"none","tensions":["9"]}
    juce::var chordToAppVar (const Chord& chord);
    // 推薦の「部品」（root_pc・third・fifth・seventh・tensions）からコードを作る。読めなければ false
    bool chordFromParts (const juce::var& parts, Chord& out);

    // 依頼の本文（1行の JSON）
    juce::String buildRecommendRequest (const std::vector<Chord>& chords, int selectedIndex, const RecommendSettings& settings);
    // 返事の本文を読む
    RecommendResult parseRecommendResponse (const juce::String& json);

    // 冒険度から、「別の候補」で選ぶ順位の範囲の終わりを決める（アプリと同じ：10%→19位、100%→100位）
    int rerollEndRank (double adventure);

    // ローカルのアプリとだけ話す、最小限の HTTP（POST して本文を返す）
    // 返り値：成功なら本文。失敗なら空で、error に理由（日本語）を入れる
    struct HttpReply { int status = 0; juce::String body; juce::String error; };
    HttpReply httpPostJson (const juce::String& host, int port, const juce::String& path, const juce::String& body,
                            int timeoutMs, const std::function<bool()>& shouldStop);

    // 別の処理の流れで問い合わせる（画面を止めない）。新しい依頼が来たら、古い依頼の結果は捨てる
    class RecommendClient : private juce::Thread
    {
    public:
        RecommendClient();
        ~RecommendClient() override;

        // 依頼する。番号を返す（結果の番号と比べて、古い結果を見分ける）
        int request (const juce::String& body);

        // 結果はメッセージスレッドで呼ばれる
        std::function<void (int id, const RecommendResult&)> onResult;
        // 結果の渡し方を変える（確認用。空ならメッセージスレッドへ送る）
        std::function<void (std::function<void()>)> post;

        juce::String host { "127.0.0.1" };
        int port = 8000;
        int timeoutMs = 30000;   // 初回はアプリがモデルを読み込むので長めに待つ

    private:
        void run() override;

        juce::CriticalSection lock;
        juce::String pendingBody;
        int pendingId = 0, nextId = 0;
        bool hasPending = false;
        std::shared_ptr<std::atomic<bool>> alive;
    };
}
