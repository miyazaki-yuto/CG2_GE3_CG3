#include "BehaviorResources.h"
#include "GameObject.h"
#include "Material.h"
#include "MaterialAPI.h"
#include "ModelRendererComponent.h"
#include "ParticleEmitterComponent.h"
#include "PrimitiveRendererComponent.h"
#include "Scene.h"
#include "SpriteRendererComponent.h"
#include "VisualScriptJson.h"
#include <algorithm>
#include <map>
#include <tuple>
using J = VisualScriptJson::JsonValue;
using namespace VisualScriptJson;
namespace {
using Key = std::tuple<Scene *, uint64_t, std::string>;
struct Entry {
    uint64_t token;
    J before, expected;
    std::function<bool()> ownsTween;
    std::function<void()> cancelTween;
};
struct State {
    std::vector<Entry> entries;
    std::function<J()> read;
    std::function<void(const J &)> write;
};
std::map<Key, State> leases;
J Color(const Vector4 &c) {
    auto j = Array();
    j.array = {Number(c.x), Number(c.y), Number(c.z), Number(c.w)};
    return j;
}
Vector4 Color(const J &j) {
    return {static_cast<float>(j.array[0].number), static_cast<float>(j.array[1].number),
            static_cast<float>(j.array[2].number), static_cast<float>(j.array[3].number)};
}
BehaviorResources::Cleanup Acquire(Key key, uint64_t token, J expected, std::function<J()> read,
                                   std::function<void(const J &)> write) {
    auto &state = leases[key];
    state.read = std::move(read);
    state.write = std::move(write);
    auto existing = std::find_if(state.entries.begin(), state.entries.end(),
                                 [&](const auto &x) { return x.token == token; });
    if (existing == state.entries.end())
        state.entries.push_back({token, state.read(), std::move(expected)});
    else
        existing->expected = std::move(expected);
    return [key, token] {
        auto found = leases.find(key);
        if (found == leases.end())
            return;
        auto &state = found->second;
        auto e = std::find_if(state.entries.begin(), state.entries.end(),
                              [&](const auto &x) { return x.token == token; });
        if (e == state.entries.end())
            return;
        if (e + 1 != state.entries.end())
            (e + 1)->before = e->before;
        else if (Dump(state.read()) == Dump(e->expected) || (e->ownsTween && e->ownsTween())) {
            if (e->cancelTween)
                e->cancelTween();
            state.write(e->before);
        }
        if (e->cancelTween)
            e->cancelTween();
        state.entries.erase(e);
        if (state.entries.empty())
            leases.erase(found);
    };
}
J MaterialValue(const ShaderParameterValue &v) {
    auto j = Object(), f = Array();
    for (float x : v.floats)
        f.array.push_back(Number(x));
    j.object = {
        {"type", Number(static_cast<int>(v.type))}, {"integer", Number(v.integer)}, {"floats", f}};
    return j;
}
} // namespace
namespace BehaviorResources {
Cleanup RendererColor(GameObject &object, uint64_t token, const Vector4 &value) {
    auto *scene = object.GetScene();
    const auto id = object.GetId();
    auto expected = Object();
    if (object.GetComponent<ModelRendererComponent>())
        expected.object["model"] = Color(value);
    if (object.GetComponent<SpriteRendererComponent>())
        expected.object["sprite"] = Color(value);
    if (object.GetComponent<PrimitiveRendererComponent>())
        expected.object["primitive"] = Color(value);
    return Acquire(
        {scene, id, "renderer-color"}, token, expected,
        [scene, id] {
            auto result = Object();
            if (auto *o = scene->FindGameObject(id)) {
                if (auto *c = o->GetComponent<ModelRendererComponent>())
                    result.object["model"] = Color(c->GetColor());
                if (auto *c = o->GetComponent<SpriteRendererComponent>())
                    result.object["sprite"] = Color(c->GetColor());
                if (auto *c = o->GetComponent<PrimitiveRendererComponent>())
                    result.object["primitive"] = Color(c->GetColor());
            }
            return result;
        },
        [scene, id](const J &j) {
            if (auto *o = scene->FindGameObject(id)) {
                if (auto *c = o->GetComponent<ModelRendererComponent>())
                    if (auto *v = j.Find("model"))
                        c->SetColor(Color(*v));
                if (auto *c = o->GetComponent<SpriteRendererComponent>())
                    if (auto *v = j.Find("sprite"))
                        c->SetColor(Color(*v));
                if (auto *c = o->GetComponent<PrimitiveRendererComponent>())
                    if (auto *v = j.Find("primitive"))
                        c->SetColor(Color(*v));
            }
        });
}
Cleanup Material(GameObject &object, uint64_t token, uint32_t slot, const std::string &field,
                 const ShaderParameterValue &value) {
    auto *scene = object.GetScene();
    const auto id = object.GetId();
    return Acquire(
        {scene, id, "material." + std::to_string(slot) + "." + field}, token, MaterialValue(value),
        [scene, id, slot, field] {
            ShaderParameterValue v;
            std::string ignored;
            if (auto *o = scene->FindGameObject(id))
                if (EngineAPI::Materials::Get(*o, slot, field, v, ignored))
                    return MaterialValue(v);
            return J{};
        },
        [scene, id, slot, field](const J &j) {
            if (j.type != J::Type::Object)
                return;
            ShaderParameterValue v;
            v.type = static_cast<ShaderParameterType>(static_cast<int>(j.Find("type")->number));
            v.integer = static_cast<int32_t>(j.Find("integer")->number);
            for (int i = 0; i < 4; ++i)
                v.floats[i] = static_cast<float>(j.Find("floats")->array[i].number);
            std::string ignored;
            if (auto *o = scene->FindGameObject(id))
                EngineAPI::Materials::Set(*o, slot, field, v, ignored);
        });
}
void AttachTween(GameObject &object, uint64_t token, uint32_t slot, const std::string &field,
                 uint64_t request) {
    auto *scene = object.GetScene();
    const auto id = object.GetId();
    auto found = leases.find({scene, id, "material." + std::to_string(slot) + "." + field});
    if (found == leases.end())
        return;
    for (auto &e : found->second.entries)
        if (e.token == token) {
            e.ownsTween = [scene, id, request] {
                if (auto *o = scene->FindGameObject(id))
                    if (auto *r = o->GetComponent<ModelRendererComponent>())
                        return r->MaterialTweenStatus(request) ==
                               ModelRendererComponent::TweenStatus::Running;
                return false;
            };
            e.cancelTween = [scene, id, request] {
                if (auto *o = scene->FindGameObject(id))
                    if (auto *r = o->GetComponent<ModelRendererComponent>())
                        r->CancelMaterialTween(request);
            };
        }
}
Cleanup Image(GameObject &object, uint64_t token, uint32_t slot, const std::string &field,
              const std::string &image, bool srgb) {
    auto *scene = object.GetScene();
    const auto id = object.GetId();
    auto expected = Object();
    expected.object = {{"guid", String(image)}, {"srgb", Boolean(srgb)}};
    return Acquire(
        {scene, id, "image." + std::to_string(slot) + "." + field}, token, expected,
        [scene, id, slot, field] {
            if (auto *o = scene->FindGameObject(id))
                if (auto *r = o->GetComponent<ModelRendererComponent>())
                    if (auto m = r->GetShaderMaterial(slot))
                        for (const auto &image : m->TextureDefinitions())
                            if (image.id == field || image.name == field) {
                                auto value = Object();
                                value.object = {{"guid", String(image.guid)},
                                                {"srgb", Boolean(image.srgb)}};
                                return value;
                            }
            return J{};
        },
        [scene, id, slot, field](const J &value) {
            if (auto *o = scene->FindGameObject(id))
                if (auto *r = o->GetComponent<ModelRendererComponent>()) {
                    std::string ignored;
                    if (value.type == J::Type::Object && !value.Find("guid")->string.empty())
                        EngineAPI::Materials::SetImage(*o, slot, field, value.Find("guid")->string,
                                                       value.Find("srgb")->boolean, ignored);
                    else if (auto m = r->GetShaderMaterial(slot))
                        m->ResetImage(field, ::Material::Layer::Runtime);
                }
        });
}
Cleanup MaterialSlot(GameObject &object, uint64_t token, uint32_t slot,
                     std::shared_ptr<::Material> before, bool inherited,
                     std::shared_ptr<::Material> after) {
    struct SlotEntry {
        uint64_t token;
        std::shared_ptr<::Material> before, expected;
        bool inherited;
    };
    using SlotKey = std::tuple<Scene *, uint64_t, uint32_t>;
    static std::map<SlotKey, std::vector<SlotEntry>> slots;
    auto *scene = object.GetScene();
    const auto id = object.GetId();
    const SlotKey key{scene, id, slot};
    auto &entries = slots[key];
    auto found = std::find_if(entries.begin(), entries.end(),
                              [&](const auto &e) { return e.token == token; });
    if (found == entries.end())
        entries.push_back({token, before, after, inherited});
    else
        found->expected = after;
    return [key, token] {
        auto it = slots.find(key);
        if (it == slots.end())
            return;
        auto &entries = it->second;
        auto e = std::find_if(entries.begin(), entries.end(),
                              [&](const auto &x) { return x.token == token; });
        if (e == entries.end())
            return;
        if (e + 1 != entries.end()) {
            (e + 1)->before = e->before;
            (e + 1)->inherited = e->inherited;
        } else if (auto *o = std::get<0>(key)->FindGameObject(std::get<1>(key)))
            if (auto *r = o->GetComponent<ModelRendererComponent>())
                if (r->GetShaderMaterial(std::get<2>(key)) == e->expected) {
                    if (e->inherited)
                        r->ResetRuntimeMaterial(std::get<2>(key));
                    else if (e->before)
                        r->SetRuntimeMaterial(std::get<2>(key), e->before);
                    else
                        r->ClearRuntimeMaterial(std::get<2>(key));
                }
        entries.erase(e);
        if (entries.empty())
            slots.erase(it);
    };
}
Cleanup Particles(GameObject &object, uint64_t token) {
    auto *scene = object.GetScene();
    const auto id = object.GetId();
    return Acquire(
        {scene, id, "particles"}, token, Boolean(true),
        [scene, id] {
            if (auto *o = scene->FindGameObject(id))
                if (auto *c = o->GetComponent<ParticleEmitterComponent>())
                    return Boolean(c->IsPlaying());
            return J{};
        },
        [scene, id](const J &value) {
            if (auto *o = scene->FindGameObject(id))
                if (auto *c = o->GetComponent<ParticleEmitterComponent>()) {
                    if (value.type == J::Type::Boolean && value.boolean)
                        c->Play();
                    else
                        c->Stop(false);
                }
        });
}
} // namespace BehaviorResources
