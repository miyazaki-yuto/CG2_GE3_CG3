#include "BehaviorModel.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptParameters.h"
#include <algorithm>
using N = VisualScriptNodeType;
using K = BehaviorParameter::Kind;
using J = VisualScriptJson::JsonValue;
using namespace VisualScriptJson;
namespace {
J RGB(float r, float g, float b) {
    auto v = Array();
    v.array = {Number(r), Number(g), Number(b)};
    return v;
}
} // namespace
namespace Behaviors {
bool AddPreset(VisualScriptGraph &document, int preset, int &call, std::string &error) {
    try {
        if (preset < 0 || preset > 2) {
            error = "目的別処理の作例がありません。";
            return false;
        }
        auto edited = document;
        const char *names[] = {"スプリント中に画面端をぼかす", "被弾時に点滅して戻す",
                               "攻撃の演出セット"};
        auto &d = edited.AddBehavior(names[preset], preset == 0);
        d.defaultCondition = preset == 0 ? 1 : 4;
        d.category = preset == 0 ? "画面演出" : preset == 1 ? "見た目" : "戦闘";
        d.description =
            preset == 0
                ? "実際にスプリントしている間だけ表示します。停止・中断・削除時に自動解除します。"
            : preset == 1 ? "開始前の見た目へ戻します。別の処理の変更は上書きしません。"
                          : "音・アニメーション・パーティクル・画面効果を組み合わせます。必要な演出"
                            "を有効にして素材を選んでください。";
        auto &g = d.graph;
        const auto add = [&](N type, float x, float y) { return g.AddNode(type, x, y).id; };
        const auto wire = [&](int a, int ap, int b, int bp) {
            if (!g.Connect(a, ap, b, bp, &error))
                throw std::runtime_error(error);
        };
        const auto param = [&](const char *id, const char *name, K kind, J value, float low = 0,
                               float high = 1, const char *unit = "",
                               const char *role = "") -> BehaviorParameter & {
            BehaviorParameter p;
            p.id = id;
            p.name = name;
            p.description = name;
            p.kind = kind;
            p.defaultValue = std::move(value);
            p.minimum = low;
            p.maximum = high;
            p.step = .01f;
            p.hasRange = kind == K::Float;
            p.unit = unit;
            p.role = role;
            d.parameters.push_back(p);
            return d.parameters.back();
        };
        const auto variable = [&](N type, const char *name, float x, float y) {
            int id = add(type, x, y);
            g.FindNode(id)->stringValue = name;
            return id;
        };
        if (preset == 0) {
            const int hold = add(N::HoldPostEffect, 420, 100),
                      end = add(N::ReleaseHeldPostEffects, 420, 940),
                      cancel = add(N::ReleaseHeldPostEffects, 420, 1360);
            const int camera = variable(N::GetGameObjectVariable, "カメラ", 40, 1780);
            const int sustain = add(N::HoldPostEffect, 420, 520);
            auto sustainNode = *g.FindNode(hold);
            sustainNode.id = sustain;
            sustainNode.authoringId = VisualScriptParameters::NewId();
            sustainNode.y = 520;
            *g.FindNode(sustain) = std::move(sustainNode);
            g.FindNode(hold)->effectOptions.strength = .8f;
            g.FindNode(hold)->effectOptions.attack = .1f;
            g.FindNode(hold)->effectOptions.release = .22f;
            g.FindNode(hold)->effectOptions.scope = 1;
            wire(1, 0, hold, 0);
            wire(2, 0, sustain, 0);
            wire(3, 0, end, 0);
            wire(4, 0, cancel, 0);
            wire(camera, 0, hold, 1);
            wire(camera, 0, sustain, 1);
            param("camera", "カメラ", K::GameObject, Number(0), 0, 1, "", "camera");
            param("effect", "画面効果", K::Asset, String("d4090426-5d3a-4395-b0fd-54cf79598ef9"), 0,
                  1, "", "effect")
                .bindings = {{hold, "Asset"}, {sustain, "Asset"}};
            param("strength", "強さ", K::Float, Number(.8)).bindings = {{hold, "Strength"},
                                                                        {sustain, "Strength"}};
            param("attack", "入る時間", K::Float, Number(.1), 0, 10, "秒").bindings = {
                {hold, "FadeIn"}, {sustain, "FadeIn"}};
            param("release", "戻る時間", K::Float, Number(.22), 0, 10, "秒", "release").bindings = {
                {hold, "FadeOut"}, {sustain, "FadeOut"}, {end, "Duration"}, {cancel, "Duration"}};
        } else if (preset == 1) {
            const int target = variable(N::GetGameObjectVariable, "対象", 40, 1780),
                      color = add(N::SetRendererColor, 420, 100), wait = add(N::Delay, 780, 100),
                      done = add(N::CompleteBehavior, 1140, 100);
            g.FindNode(color)->floatValue = 1;
            wire(1, 0, color, 0);
            wire(target, 0, color, 1);
            wire(color, 0, wait, 0);
            wire(wait, 0, done, 0);
            param("target", "対象", K::GameObject, Number(0), 0, 1, "", "self");
            param("color", "点滅の色", K::Color, RGB(1, .1f, .1f)).bindings = {{color, "Color"}};
            param("alpha", "不透明度", K::Float, Number(1)).bindings = {{color, "Alpha"}};
            param("duration", "表示時間", K::Float, Number(.12), 0, 10, "秒").bindings = {
                {wait, "Duration"}};
        } else {
            const int target = variable(N::GetGameObjectVariable, "対象", 40, 1780),
                      camera = variable(N::GetGameObjectVariable, "カメラ", 400, 1780);
            param("target", "対象", K::GameObject, Number(0), 0, 1, "", "self");
            param("camera", "カメラ", K::GameObject, Number(0), 0, 1, "", "camera");
            int sequence = add(N::Sequence, 420, 100);
            wire(1, 0, sequence, 0);
            const N types[] = {N::PlayAudio, N::PlayAnimation, N::PlayParticles, N::HoldPostEffect};
            const char *flags[] = {"soundEnabled", "animationEnabled", "particleEnabled",
                                   "screenEnabled"};
            const char *labels[] = {"音を鳴らす", "アニメーションを再生", "パーティクルを出す",
                                    "画面効果を出す"};
            for (int i = 0; i < 4; ++i) {
                const float y = 100 + 420.f * i;
                const int branch = add(N::Branch, 780, y),
                          read = variable(N::GetBooleanVariable, labels[i], 420, y + 220),
                          action = add(types[i], 1140, y);
                param(flags[i], labels[i], K::Boolean, Boolean(false));
                wire(sequence, 0, branch, 0);
                wire(read, 0, branch, 1);
                wire(branch, 0, action, 0);
                if (i == 0) {
                    g.FindNode(action)->boolValue = false;
                    param("sound", "効果音（WAV／OGG／MP3）", K::Asset, String("Resources/Audio/attack.wav"), 0,
                          1, "", "audio")
                        .bindings = {{action, "WaveFile"}};
                    d.parameters.back().visibleWhen = flags[i];
                    param("volume", "音量", K::Float, Number(.7)).bindings = {{action, "Volume"}};
                    d.parameters.back().visibleWhen = flags[i];
                }
                if (i == 1) {
                    wire(target, 0, action, 1);
                    g.FindNode(action)->boolValue = false;
                    g.FindNode(action)->key = 1;
                    param("clip", "再生クリップ", K::Asset, String("Attack"), 0, 1, "", "animation")
                        .bindings = {{action, "Clip"}};
                    d.parameters.back().visibleWhen = flags[i];
                }
                if (i == 2)
                    wire(target, 0, action, 1);
                if (i == 3) {
                    wire(camera, 0, action, 1);
                    g.FindNode(action)->effectOptions.strength = .5f;
                    g.FindNode(action)->effectOptions.scope = 1;
                    param("effect", "画面効果", K::Asset,
                          String("d4090426-5d3a-4395-b0fd-54cf79598ef9"), 0, 1, "", "effect")
                        .bindings = {{action, "Asset"}};
                    d.parameters.back().visibleWhen = flags[i];
                    param("strength", "画面効果の強さ", K::Float, Number(.5)).bindings = {
                        {action, "Strength"}};
                    d.parameters.back().visibleWhen = flags[i];
                }
                const int next = add(N::Sequence, 420, y + 420);
                wire(sequence, 1, next, 0);
                sequence = next;
            }
            const int wait = add(N::Delay, 780, 1780), done = add(N::CompleteBehavior, 1140, 1780);
            wire(sequence, 0, wait, 0);
            wire(wait, 0, done, 0);
            param("duration", "演出の長さ", K::Float, Number(.2), 0, 30, "秒").bindings = {
                {wait, "Duration"}};
        }
        Synchronize(d);
        float y = 80;
        for (const auto &n : edited.GetNodes())
            y = (std::max)(y, n.y + VisualScriptGraph::GetNodeHeight(n) + 80);
        const auto definition = d.id;
        call = edited.AddBehaviorCall(d, 440, y).id;
        auto *n = edited.FindNode(call);
        n->behaviorCondition = preset == 0 ? 1 : 4;
        const int event = edited.AddNode(preset == 0 ? N::EventUpdate : N::EventCustom, 80, y).id;
        if (preset != 0)
            edited.FindNode(event)->stringValue = preset == 1 ? "Damage" : "Attack";
        if (!edited.Connect(event, 0, call, 0, &error))
            return false;
        const auto errors = VisualScriptAuthoring::Validate(edited);
        if (!errors.empty()) {
            error = errors.front();
            return false;
        }
        document = std::move(edited);
        error.clear();
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
} // namespace Behaviors
