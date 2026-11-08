// The table of engine messages and how to explain them to the team. Add a row when a new message
// keeps confusing people; the left column is the start (or a part) of the message the engine writes.
#include "Diagnostics.h"

#include <array>
#include <string_view>

namespace {
struct Row {
    std::string_view pattern;
    bool prefix; // false: the pattern may be anywhere in the message.
    std::string_view title; // {x} is replaced by the rest of the message (usually a file or ID).
    std::string_view hint;
};

constexpr std::string_view kMissingFile = "ファイル名と置き場所を確認してください。アセット画面に同じ名前のファイルがあるか、名前を変えていないかを見ます。";
constexpr std::string_view kMissingGuid =
    "そのアセットを消したか、.metaファイルを付けずに移動した可能性があります。インスペクターでアセットを選び直してください。git pullの直後なら、相手が.metaを入れ忘れていないか確認します。";
constexpr std::string_view kBrokenJson =
    "ファイルが途中で切れているか、gitの競合の印（<<<<<<< や >>>>>>>）が残っています。テキストエディターで開いて確認するか、チーム開発パネルの比較を使ってください。";

constexpr std::array kRows{
    // Sound
    Row{"WAV file could not be opened: ", true, "WAVファイルを開けません: {x}", kMissingFile},
    Row{"OGG file could not be opened: ", true, "OGGファイルを開けません: {x}", kMissingFile},
    Row{"MP3 file could not be opened: ", true, "MP3ファイルを開けません: {x}", kMissingFile},
    Row{"Not a valid OGG Vorbis file", true, "OGGファイルが壊れているか、OGG Vorbis形式ではありません",
        "音声編集ソフト（Audacityなど）で「OGG Vorbis」として書き出し直してください。拡張子だけ変えたファイルは読めません。"},
    Row{"Not a valid MP3 file: ", true, "MP3ファイルが壊れているか、MP3形式ではありません: {x}",
        "音声編集ソフトでMP3として書き出し直してください。拡張子だけ変えたファイルは読めません。"},
    Row{"MP3 file has no audio: ", true, "MP3ファイルに音が入っていません: {x}", "書き出し直したファイルを使ってください。"},
    Row{"MP3 needs Windows Media Foundation", true, "このPCではMP3を再生できません",
        "Windowsの「メディア機能パック」を入れるか、音声をOGGかWAVに変換してください。WAVとOGGはそのまま使えます。"},
    Row{"Unsupported MP3 format: ", true, "このMP3の形式には対応していません: {x}", "44100Hzか48000Hzのステレオで書き出し直してください。"},
    Row{"Unsupported OGG format: ", true, "このOGGの形式には対応していません: {x}", "1ch（モノラル）か2ch（ステレオ）で書き出し直してください。"},
    Row{"Invalid RIFF/WAVE header: ", true, "WAVファイルではないか、壊れています: {x}", "音声編集ソフトで16bit PCMのWAVとして書き出し直してください。"},
    Row{"Unsupported WAV format chunk: ", true, "このWAVの形式には対応していません: {x}", "16bit PCMのWAVとして書き出し直してください。"},
    Row{"WAV ", true, "WAVファイルの中身が壊れています", "16bit PCMのWAVとして書き出し直してください。"},
    Row{"This audio format cannot stream: ", true, "この音声は少しずつ読む再生（ストリーミング）ができません: {x}",
        "長い曲はOGGかMP3にしてください。WAVは全部をメモリに読み込みます。"},
    Row{"Too many sounds have been loaded.", true, "読み込んだ音声の数が多すぎます",
        "使っていない音声がシーンに残っていないか確認してください。ゲームではシーンを移動すると使っていない音声を解放します。"},
    Row{"Too many audio instances.", true, "同時に鳴らしている音が多すぎます",
        "同じ効果音を毎フレーム鳴らしていないか確認してください。「当たった瞬間」など1回だけのイベントで鳴らします。"},
    Row{"XAudio2", true, "音声の機能を起動できません", "スピーカーやヘッドホンがつながっているか確認してください。音なしで続けます。"},
    Row{"X3DAudio", true, "3D音響を起動できません", "音は鳴りますが、位置による左右の聞こえ方は付きません。"},
    Row{"CreateSourceVoice failed", true, "音を鳴らす準備に失敗しました", "音声ファイルの形式（サンプリング周波数とチャンネル数）を確認してください。"},
    Row{"SubmitSourceBuffer failed", true, "音のデータを送れませんでした", "同時に鳴らしている音が多すぎないか確認してください。"},
    // Images and models
    Row{"Texture could not be loaded: ", true, "画像を読み込めません: {x}",
        "PNG・JPG・DDSのどれかか、ファイルが壊れていないか確認してください。画像編集ソフトで保存し直すと直ることがあります。"},
    Row{"Texture GUID could not be resolved: ", true, "使っている画像が見つかりません（GUID {x}）", kMissingGuid},
    Row{"Texture limit reached", true, "画像の数が上限に達しました",
        "同じ画像を別名で何枚も入れていないか確認してください。シーンを分けると、使っていない画像は解放されます。"},
    Row{"Model could not be loaded: ", true, "モデルを読み込めません: {x}",
        "OBJ・glTF・FBXのどれかか確認してください。Blenderなどで書き出し直すと直ることがあります。"},
    Row{"Model GUID could not be resolved: ", true, "使っているモデルが見つかりません（GUID {x}）", kMissingGuid},
    Row{"Prefab GUID could not be resolved: ", true, "使っているPrefabが見つかりません（GUID {x}）", kMissingGuid},
    Row{"Duplicate Asset GUID was found: ", true, "同じGUIDのアセットが2つあります（{x}）",
        "ファイルを.metaごとコピーした可能性があります。コピーした方の.metaを消してから、エディターを開き直してください。"},
    Row{"The .meta could not be written.", true, ".metaファイルを書き込めません", "ファイルが読み取り専用か、ほかのソフトで開いていないか確認してください。"},
    // Scenes
    Row{"Unsupported Scene JSON format or version.", true, "このシーンファイルは読めない形式です",
        "新しいエンジンで保存したシーンかもしれません。git pullしてエンジンをビルドし直してください。"},
    Row{"Scene JSON root must be an object.", true, "シーンファイルの書式が壊れています", kBrokenJson},
    Row{"Scene JSON exceeds 16 MiB.", true, "シーンファイルが大きすぎます（16MBまで）", "シーンを分けるか、Prefabにまとめてください。"},
    Row{"Duplicate GameObject ID: ", true, "同じIDのオブジェクトが2つあります（ID {x}）",
        "マージしたシーンで起きやすい問題です。片方のオブジェクトを消すか、チーム開発パネルで比較してください。"},
    Row{"Parent ID does not exist: ", true, "親のオブジェクトが見つかりません（ID {x}）",
        "親を消したか、マージで片方だけ残った可能性があります。ヒエラルキーで親を付け直してください。"},
    Row{"Hierarchy cycle detected at ID ", true, "親子関係がループしています（ID {x}）", "マージで起きた可能性があります。チーム開発パネルで比較してください。"},
    Row{"Only one Camera component is currently supported.", true, "カメラが2つ以上あります",
        "シーンに置けるカメラは1つです。ヒエラルキーで余分なカメラを消してください。"},
    Row{"Prefab root is missing.", true, "Prefabの一番上のオブジェクトがありません", kBrokenJson},
    Row{"Prefab ID conflict.", true, "PrefabのIDが重なっています", "Prefabを開き直して保存し直してください。"},
    Row{"Debug startup Scene load failed.", true, "起動するシーンを読み込めませんでした",
        "エディターは空のシーンで開いています。ゲーム構成で起動シーン（星）を確認し、下の元のメッセージにある原因を直してください。"},
    Row{"Release Scene load failed.", true, "ゲームのシーンを読み込めませんでした", "書き出したフォルダーにResourcesがそろっているか確認してください。"},
    Row{"Failed to start Play Mode.", true, "ゲームを開始できませんでした", "下の元のメッセージの原因を直してから、もう一度再生してください。"},
    Row{"Scene file is not registered: ", true, "ゲーム構成のシーンが見つかりません（{x}）",
        "シーンファイルを消したか移動した可能性があります。ゲーム構成から外すか、ファイルを戻してください。"},
    // Project check (the same checks as --validate-project). The message starts with where it was found.
    Row{": unresolved asset GUID ", false, "参照しているアセットが見つかりません（GUID {x}）", kMissingGuid},
    Row{": missing screen effect asset GUID ", false, "画面効果のアセットが見つかりません（GUID {x}）", kMissingGuid},
    Row{": missing Material GUID ", false, "材質が見つかりません（GUID {x}）", kMissingGuid},
    Row{": missing image GUID ", false, "UIの画像が見つかりません（GUID {x}）", kMissingGuid},
    Row{": missing Prefab GUID ", false, "Prefabが見つかりません（GUID {x}）", kMissingGuid},
    Row{": missing scene GUID ", false, "移動先のシーンが見つかりません（GUID {x}）", "シーンを消した可能性があります。ノードで移動先を選び直してください。"},
    Row{": missing file ", false, "参照しているファイルが見つかりません: {x}", kMissingFile},
    Row{": absolute path is not portable: ", false, "ほかのPCでは見つからない書き方のファイル指定です: {x}",
        "C:\\ から始まる指定は、ほかの人のPCにはありません。Resources の中へファイルを入れて、選び直してください。"},
    Row{"Missing asset GUID.", true, ".metaファイルにGUIDがありません", ".metaファイルを消して、エディターを開き直すと作り直されます。"},
    Row{"Duplicate GUID also used by ", true, "同じGUIDの.metaファイルがほかにもあります: {x}",
        "ファイルを.metaごとコピーした可能性があります。コピーした方の.metaを消してから、エディターを開き直してください。"},
    Row{"Orphan .meta: source asset is missing.", true, "元のファイルがない.metaファイルがあります",
        "元のファイルを消したなら、この.metaも消してください。消していないなら、元のファイルをgitで戻してください。"},
    Row{"Asset type does not match extension.", true, ".metaの種類とファイルの拡張子が合っていません",
        "拡張子を変えた可能性があります。.metaを消してエディターを開き直すと作り直されますが、参照は選び直しになります。"},
    Row{"Unsupported asset extension for .meta.", true, "この種類のファイルはアセットとして使えません", "使わないファイルなら、.metaと一緒にResourcesの外へ移してください。"},
    Row{"Resources directory is missing.", true, "Resourcesフォルダーがありません", "プロジェクトのフォルダーで開いているか確認してください。"},
    Row{"Game composition is missing.", true, "ゲーム構成のファイル（GameProject.json）がありません", "ゲーム構成画面でシーンを追加して保存すると作られます。"},
    // JSON in general
    Row{"Unexpected end of JSON.", true, "ファイルが途中で切れています", kBrokenJson},
    Row{"Unterminated JSON string.", true, "ファイルの書式が壊れています（文字列が閉じていません）", kBrokenJson},
    Row{"Unexpected characters after the root value.", true, "ファイルの書式が壊れています（余分な文字があります）", kBrokenJson},
    Row{"Invalid JSON", true, "ファイルの書式が壊れています", kBrokenJson},
    Row{"JSON nesting is too deep.", true, "ファイルの入れ子が深すぎます", kBrokenJson},
    // Settings
    Row{"Localization: ", true, "翻訳ファイルを読み込めません: {x}", "Resources/Game の翻訳ファイルの書式を確認してください。"},
    Row{"Display settings: ", true, "画面設定を読み込めません: {x}", "設定ファイルを消すと、初期値で起動し直せます。"},
    Row{"Game project settings: ", true, "ゲームの設定を読み込めません: {x}", "ゲーム設定パネルで設定し直して保存してください。"},
    Row{"Render graph: ", true, "描画の設定に問題があります: {x}", "最近変えた画面効果やシェーダーを戻してみてください。"},
};

std::string Fill(std::string_view title, std::string rest) {
    while (!rest.empty() && (rest.back() == '.' || rest.back() == '\n' || rest.back() == '\r' || rest.back() == ' ')) {
        rest.pop_back();
    }
    while (!rest.empty() && (rest.front() == ':' || rest.front() == ' ')) {
        rest.erase(0, 1);
    }
    std::string result(title);
    if (const auto at = result.find("{x}"); at != std::string::npos) {
        result.replace(at, 3, rest);
    }
    return result;
}

std::string_view DefaultHint(Diagnostics::Source source) {
    using S = Diagnostics::Source;
    switch (source) {
    case S::Script: return "「問題」の行をクリックするとノードへ移動します。そのノードの入力の値とつながりを確認してください。";
    case S::Audio: return "音声ファイルの名前と形式（WAV・OGG・MP3）を確認してください。";
    case S::Texture: return "画像ファイルの名前と形式（PNG・JPG・DDS）を確認してください。";
    case S::Asset: return "アセット画面でファイルがあるか、.metaファイルが一緒にあるか確認してください。";
    case S::Scene: return "シーンを保存し直すか、チーム開発パネルで外部の変更と比べてください。";
    case S::Validation: return "行をクリックすると、問題のある場所を選びます。";
    default: return "直し方が分からないときは、この行の内容をエンジン担当に伝えてください。";
    }
}
} // namespace

Diagnostics::Explanation Diagnostics::Explain(const std::string& detail, Source source) {
    for (const auto& row : kRows) {
        size_t at = std::string::npos;
        if (row.prefix) {
            if (detail.compare(0, row.pattern.size(), row.pattern) == 0) at = 0;
        } else {
            at = detail.find(row.pattern);
        }
        if (at == std::string::npos) continue;
        return {Fill(row.title, detail.substr(at + row.pattern.size())), std::string(row.hint)};
    }
    // Unknown: the text itself is the best title (many messages are already in Japanese).
    auto title = detail;
    while (!title.empty() && (title.back() == '\n' || title.back() == '\r')) title.pop_back();
    return {title, std::string(DefaultHint(source))};
}
