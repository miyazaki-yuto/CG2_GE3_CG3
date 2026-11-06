#include "AssetPreviewCache.h"
#include "AssetCatalog.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "Graphics.h"
#include "PrefabManager.h"
#include "VisualScriptAuthoring.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "LightComponent.h"
#include "CameraComponent.h"
#include "UIElementComponent.h"
#include "TransformComponent.h"
#include "externals/DirectXTex/DirectXTex.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
namespace {
bool Image(const std::string& path, std::vector<uint8_t>& pixels, std::string& error) {
    DirectX::ScratchImage source, resized, converted;
    DirectX::TexMetadata metadata;
    const auto file = AssetPaths::From(path);
    const auto extension = file.extension();
    HRESULT result =
        extension == L".dds" || extension == L".DDS"
            ? DirectX::LoadFromDDSFile(file.c_str(), DirectX::DDS_FLAGS_NONE, &metadata, source)
            : DirectX::LoadFromWICFile(file.c_str(), DirectX::WIC_FLAGS_NONE, &metadata, source);
    if (FAILED(result)) {
        error = "画像を読み込めません。";
        return false;
    }
    const auto* image = source.GetImage(0, 0, 0);
    if (!image) {
        error = "画像が空です。";
        return false;
    }
    DirectX::ScratchImage decompressed;
    if (DirectX::IsCompressed(image->format)) {
        if (FAILED(DirectX::Decompress(*image, DXGI_FORMAT_R8G8B8A8_UNORM, decompressed))) {
            error = "DDSを展開できません。";
            return false;
        }
        image = decompressed.GetImage(0, 0, 0);
    }
    const double scale = (std::min)(256.0 / static_cast<double>(image->width),
                                    144.0 / static_cast<double>(image->height));
    const auto width = (std::max)(size_t(1),
                                  static_cast<size_t>(static_cast<double>(image->width) * scale)),
               height = (std::max)(size_t(1),
                                   static_cast<size_t>(static_cast<double>(image->height) * scale));
    if (FAILED(DirectX::Resize(*image, width, height, DirectX::TEX_FILTER_DEFAULT, resized))) {
        error = "画像を縮小できません。";
        return false;
    }
    image = resized.GetImage(0, 0, 0);
    if (image->format != DXGI_FORMAT_R8G8B8A8_UNORM) {
        if (FAILED(DirectX::Convert(*image, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT,
                                    DirectX::TEX_THRESHOLD_DEFAULT, converted))) {
            error = "画像形式を変換できません。";
            return false;
        }
        image = converted.GetImage(0, 0, 0);
    }
    pixels.assign(256u * 144u * 4u, 0);
    const size_t left = (256 - width) / 2, top = (144 - height) / 2;
    for (size_t y = 0; y < height; ++y)
        std::memcpy(pixels.data() + ((top + y) * 256 + left) * 4,
                    image->pixels + y * image->rowPitch, width * 4);
    return true;
}
struct RestoreLights {
    Scene& active;
    Scene& preview;
    ~RestoreLights() {
        preview.Clear();
        active.ResumeRuntimeCallbacks();
    }
};
} // namespace
void AssetPreviewCache::Request(const std::string& guid, bool force) {
    if (guid.empty())
        return;
    if (force) {
        attempted_.erase(guid);
        errors_.erase(guid);
        for (auto& slot : slots_)
            if (slot.guid == guid)
                slot.stamp.clear();
    }
    if (std::find(pending_.begin(), pending_.end(), guid) == pending_.end())
        pending_.push_back(guid);
}
uint64_t AssetPreviewCache::Texture(const std::string& guid) const {
    for (const auto& slot : slots_)
        if (slot.guid == guid)
            return slot.texture;
    return 0;
}
const std::string& AssetPreviewCache::Error(const std::string& guid) const {
    static const std::string empty;
    const auto it = errors_.find(guid);
    return it == errors_.end() ? empty : it->second;
}
bool AssetPreviewCache::Process(AssetManager& assets, Graphics* graphics, PrefabManager* prefabs,
                                Scene& active, std::string& error) {
    if (!graphics || active.IsRuntimeUpdateEnabled() || active.HasPendingDebugFrame() ||
        pending_.empty())
        return false;
    const auto guid = pending_.front();
    pending_.pop_front();
    const auto* record = assets.FindAsset(guid);
    if (!record)
        return false;
    const auto asset = *record;
    const auto stamp = AssetPaths::Stamp(asset.filePath);
    if (attempted_.contains(guid) && attempted_[guid] == stamp) {
        for (auto& slot : slots_)
            if (slot.guid == guid)
                slot.age = ++age_;
        return false;
    }
    attempted_[guid] = stamp;
    try {
        std::vector<uint8_t> pixels;
        std::string notice;
        if (asset.type == AssetType::Texture) {
            if (!Image(asset.filePath, pixels, error)) {
                errors_[guid] = error;
                return false;
            }
        } else {
            if (whiteHandle_ < 0) {
                std::vector<uint8_t> white(256u * 144u * 4u, 255);
                if (!graphics->UploadScenePreview("__AssetBrowserWhite", white, whiteHandle_)) {
                    error = "プレビュー用の白テクスチャを作成できません。";
                    errors_[guid] = error;
                    return false;
                }
            }
            Scene preview("Asset Preview");
            active.SuspendRuntimeCallbacks();
            RestoreLights restore{active, preview};
            preview.SetAssetManager(&assets);
            if (asset.type == AssetType::Prefab || asset.type == AssetType::Scene) {
                if (!prefabs) {
                    error = "PrefabManagerが必要です。";
                    errors_[guid] = error;
                    return false;
                }
                std::string text;
                if (!VisualScriptAuthoring::ReadText(asset.filePath, text, error) ||
                    !prefabs->Serializer().DeserializeFromString(preview, text, error, false)) {
                    errors_[guid] = error;
                    return false;
                }
            } else if (asset.type == AssetType::Model) {
                auto model = assets.LoadModel(guid, false, &error);
                if (!model) {
                    errors_[guid] = error;
                    return false;
                }
                auto* renderer =
                    preview.CreateGameObject("Preview Model")
                        .AddComponent<ModelRendererComponent>(std::move(model), whiteHandle_, guid);
                renderer->SetLightingEnabled(false);
            } else if (asset.type == AssetType::Font) {
                auto* text =
                    preview.CreateGameObject("Font sample").AddComponent<UIElementComponent>();
                text->text = "AaBbCc 0123456789\n日本語 あいうえお\nアセット プレビュー";
                text->position = {64, 160, 0};
                text->size = {1152, 480, 0};
                text->fontSize = 64;
                text->textAppearance.fontGuid = guid;
            } else
                return false;
            if (error.find("Warning:") != std::string::npos)
                notice = error;
            for (const auto& object : preview.GetGameObjects())
                if (auto* renderer = object->GetComponent<ModelRendererComponent>();
                    renderer && renderer->GetFallbackTextureHandle() < 0)
                    renderer->SetFallbackTextureAsset(whiteHandle_, {});
            CameraComponent* camera = nullptr;
            for (const auto& object : preview.GetGameObjects())
                if (auto* value = object->GetComponent<CameraComponent>();
                    value && value->IsEnabled() && object->IsActiveInHierarchy()) {
                    camera = value;
                    break;
                }
            if (!camera) {
                Vector3 low{1e20f, 1e20f, 1e20f}, high{-1e20f, -1e20f, -1e20f};
                bool bounded = false;
                for (const auto& object : preview.GetGameObjects())
                    if (auto* renderer = object->GetComponent<ModelRendererComponent>();
                        renderer && renderer->GetModel() && renderer->GetModel()->HasBounds()) {
                        const auto* model = renderer->GetModel();
                        for (int corner = 0; corner < 8; ++corner) {
                            const auto p = Transform(
                                {corner & 1 ? model->GetBoundsMax().x : model->GetBoundsMin().x,
                                 corner & 2 ? model->GetBoundsMax().y : model->GetBoundsMin().y,
                                 corner & 4 ? model->GetBoundsMax().z : model->GetBoundsMin().z},
                                object->GetTransform().GetWorldMatrix());
                            low.x = (std::min)(low.x, p.x);
                            low.y = (std::min)(low.y, p.y);
                            low.z = (std::min)(low.z, p.z);
                            high.x = (std::max)(high.x, p.x);
                            high.y = (std::max)(high.y, p.y);
                            high.z = (std::max)(high.z, p.z);
                            bounded = true;
                        }
                    }
                const auto center = bounded ? (low + high) * 0.5f : Vector3{};
                const float radius = bounded ? (high - low).Length() * 0.5f : 1.0f;
                camera = preview.CreateGameObject("Preview Camera")
                             .AddComponent<CameraComponent>(nullptr, nullptr, nullptr);
                camera->SetInputEnabled(false);
                camera->SetCameraState(center, 0.65f, 0.25f, (std::max)(2.0f, radius * 5), false,
                                       0.6f, 0.01f, (std::max)(1000.f, radius * 20));
            }
            bool hasLight = false;
            for (const auto& object : preview.GetGameObjects())
                if (auto* value = object->GetComponent<LightComponent>();
                    value && value->IsEnabled() && value->IsLightEnabled() &&
                    object->IsActiveInHierarchy())
                    hasLight = true;
            if (!hasLight && asset.type != AssetType::Font) {
                auto* light =
                    preview.CreateGameObject("Preview Light")
                        .AddComponent<LightComponent>(graphics->GetLightingManager(),
                                                      LightComponent::LightType::Directional);
                light->GetOwner()->GetTransform().SetLocalRotation({-0.7f, 0.4f, 0});
                light->SetLightEnabled(true);
                light->SetIntensity(1.5f);
                // The preview never ticks components; publish the configured light explicitly.
                light->ApplyLight();
                auto* fill =
                    preview.CreateGameObject("Preview Fill Light")
                        .AddComponent<LightComponent>(graphics->GetLightingManager(),
                                                      LightComponent::LightType::Directional);
                fill->GetOwner()->GetTransform().SetLocalRotation({0.7f, 3.54f, 0});
                fill->SetLightEnabled(true);
                fill->SetIntensity(0.6f);
                fill->ApplyLight();
            }
            if (!graphics->CaptureScenePreview(preview, pixels, error)) {
                errors_[guid] = error;
                return false;
            }
            if (asset.type == AssetType::Font && !graphics->GetUIError().empty())
                notice = graphics->GetUIError();
        }
        auto slot = std::find_if(slots_.begin(), slots_.end(),
                                 [&](const auto& value) { return value.guid == guid; });
        if (slot == slots_.end()) {
            if (slots_.size() < 16) {
                slots_.push_back({});
                slot = slots_.end() - 1;
            } else
                slot = std::min_element(slots_.begin(), slots_.end(),
                                        [](const auto& a, const auto& b) { return a.age < b.age; });
        }
        const auto index = static_cast<size_t>(slot - slots_.begin());
        slot->texture = graphics->UploadScenePreview(
            "__AssetBrowserPreview_" + std::to_string(index), pixels, slot->handle);
        if (!slot->texture) {
            error = "プレビュー用テクスチャを確保できません。";
            errors_[guid] = error;
            return false;
        }
        if (!slot->guid.empty() && slot->guid != guid)
            attempted_.erase(slot->guid);
        slot->guid = guid;
        slot->stamp = stamp;
        slot->age = ++age_;
        if (notice.empty())
            errors_.erase(guid);
        else
            errors_[guid] = notice;
        error.clear();
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        errors_[guid] = error;
        return false;
    }
}
