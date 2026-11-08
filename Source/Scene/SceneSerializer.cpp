#include "PlayerControlsGraph.h"
#include "SceneSerializer.h"
#include "TeamWorkspace.h"
#include "Source/Rendering/RenderPipeline.h"
#include "VisualScriptAuthoring.h"
#include "CharacterMotorComponent.h"
#include "PlayerCameraRig.h"

#include "VisualScriptJson.h"

#include "AssetManager.h"
#include "CameraComponent.h"
#include "ColliderComponent.h"
#include "Component.h"
#include "DebugCamera.h"
#include "GameObject.h"
#include "Graphics.h"
#include "InputManager.h"
#include "LightComponent.h"
#include "LightingManager.h"
#include "Material.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "ParticleEmitterComponent.h"
#include "PrimitiveRendererComponent.h"
#include "PrefabInstanceComponent.h"
#include "PrefabOverrideService.h"
#include "RendererComponent.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "SpriteRendererComponent.h"
#include "TransformComponent.h"
#include "VisualScriptComponent.h"
#include "AssetGuideComponent.h"
#include "NativeScriptComponent.h"
#include "UIElementComponent.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr int kSceneFormatVersion = 2;

const char* LightingModeToString(LightingMode mode) {
    switch (mode) {
    case LightingMode::Lambert:
        return "Lambert";
    case LightingMode::HalfLambert:
        return "HalfLambert";
    case LightingMode::PBR:
        return "PBR";
    case LightingMode::Current:
    default:
        return "Current";
    }
}

bool ParseLightingMode(const std::string& text, LightingMode& mode) {
    if (text == "Lambert") {
        mode = LightingMode::Lambert;
        return true;
    }
    if (text == "HalfLambert") {
        mode = LightingMode::HalfLambert;
        return true;
    }
    if (text == "Current") {
        mode = LightingMode::Current;
        return true;
    }
    if (text == "PBR") {
        mode = LightingMode::PBR;
        return true;
    }
    return false;
}

const char* ToneMappingModeToString(ToneMappingMode mode) {
    switch (mode) {
    case ToneMappingMode::None:
        return "None";
    case ToneMappingMode::Reinhard:
        return "Reinhard";
    case ToneMappingMode::ACES:
    default:
        return "ACES";
    }
}

bool ParseToneMappingMode(
    const std::string& text,
    ToneMappingMode& mode) {
    if (text == "None") {
        mode = ToneMappingMode::None;
        return true;
    }
    if (text == "Reinhard") {
        mode = ToneMappingMode::Reinhard;
        return true;
    }
    if (text == "ACES") {
        mode = ToneMappingMode::ACES;
        return true;
    }
    return false;
}

const char* AntiAliasingModeToString(AntiAliasingMode mode) {
    switch (mode) {
    case AntiAliasingMode::None: return "None";
    case AntiAliasingMode::TAA: return "TAA";
    case AntiAliasingMode::MAA: return "MAA";
    case AntiAliasingMode::FXAA:
    default: return "FXAA";
    }
}

bool ParseAntiAliasingMode(
    const std::string& text,
    AntiAliasingMode& mode) {
    if (text == "None") { mode = AntiAliasingMode::None; return true; }
    if (text == "FXAA") { mode = AntiAliasingMode::FXAA; return true; }
    if (text == "TAA") { mode = AntiAliasingMode::TAA; return true; }
    if (text == "MAA") { mode = AntiAliasingMode::MAA; return true; }
    return false;
}

// 外部JSONライブラリを増やさずに学習できるよう、Scene用の小さなJSON値を用意する。
struct JsonValue {
    enum class Type {
        Null,
        Boolean,
        Number,
        String,
        Array,
        Object
    };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<JsonValue> array;
    std::unordered_map<std::string, JsonValue> object;

    const JsonValue* Find(const std::string& key) const {
        if (type != Type::Object) {
            return nullptr;
        }
        const auto iterator = object.find(key);
        return iterator == object.end() ? nullptr : &iterator->second;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : text_(text) {}

    bool Parse(JsonValue& result, std::string& error) {
        SkipWhitespace();
        if (!ParseValue(result, 0)) {
            error = error_;
            return false;
        }
        SkipWhitespace();
        if (position_ != text_.size()) {
            SetError("Unexpected characters after the root value.");
            error = error_;
            return false;
        }
        return true;
    }

private:
    static constexpr size_t kMaximumDepth = 128;

    void SkipWhitespace() {
        while (position_ < text_.size() &&
            std::isspace(static_cast<unsigned char>(text_[position_])) != 0) {
            ++position_;
        }
    }

    void SetError(const std::string& message) {
        if (error_.empty()) {
            error_ = message + " (byte " + std::to_string(position_) + ")";
        }
    }

    bool Consume(char expected) {
        if (position_ >= text_.size() || text_[position_] != expected) {
            SetError(std::string("Expected '") + expected + "'.");
            return false;
        }
        ++position_;
        return true;
    }

    bool ParseValue(JsonValue& result, size_t depth) {
        if (depth > kMaximumDepth) {
            SetError("JSON nesting is too deep.");
            return false;
        }
        SkipWhitespace();
        if (position_ >= text_.size()) {
            SetError("Unexpected end of JSON.");
            return false;
        }

        switch (text_[position_]) {
        case 'n': return ParseLiteral("null", JsonValue::Type::Null, result);
        case 't': return ParseLiteral("true", JsonValue::Type::Boolean, result, true);
        case 'f': return ParseLiteral("false", JsonValue::Type::Boolean, result, false);
        case '"':
            result.type = JsonValue::Type::String;
            return ParseString(result.string);
        case '[': return ParseArray(result, depth + 1);
        case '{': return ParseObject(result, depth + 1);
        default:
            if (text_[position_] == '-' ||
                std::isdigit(static_cast<unsigned char>(text_[position_])) != 0) {
                return ParseNumber(result);
            }
            SetError("Invalid JSON value.");
            return false;
        }
    }

    bool ParseLiteral(
        const char* literal,
        JsonValue::Type type,
        JsonValue& result,
        bool boolean = false) {
        const size_t length = std::char_traits<char>::length(literal);
        if (text_.compare(position_, length, literal) != 0) {
            SetError("Invalid JSON literal.");
            return false;
        }
        position_ += length;
        result.type = type;
        result.boolean = boolean;
        return true;
    }

    static void AppendUtf8(std::string& result, uint32_t codePoint) {
        if (codePoint <= 0x7f) {
            result.push_back(static_cast<char>(codePoint));
        } else if (codePoint <= 0x7ff) {
            result.push_back(static_cast<char>(0xc0 | (codePoint >> 6)));
            result.push_back(static_cast<char>(0x80 | (codePoint & 0x3f)));
        } else {
            result.push_back(static_cast<char>(0xe0 | (codePoint >> 12)));
            result.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3f)));
            result.push_back(static_cast<char>(0x80 | (codePoint & 0x3f)));
        }
    }

    bool ParseHex4(uint32_t& result) {
        if (position_ + 4 > text_.size()) {
            SetError("Incomplete Unicode escape.");
            return false;
        }
        result = 0;
        for (int index = 0; index < 4; ++index) {
            const char character = text_[position_++];
            result <<= 4;
            if (character >= '0' && character <= '9') {
                result |= static_cast<uint32_t>(character - '0');
            } else if (character >= 'a' && character <= 'f') {
                result |= static_cast<uint32_t>(character - 'a' + 10);
            } else if (character >= 'A' && character <= 'F') {
                result |= static_cast<uint32_t>(character - 'A' + 10);
            } else {
                SetError("Invalid Unicode escape.");
                return false;
            }
        }
        return true;
    }

    bool ParseString(std::string& result) {
        if (!Consume('"')) {
            return false;
        }
        result.clear();
        while (position_ < text_.size()) {
            const char character = text_[position_++];
            if (character == '"') {
                return true;
            }
            if (static_cast<unsigned char>(character) < 0x20) {
                SetError("Control character in JSON string.");
                return false;
            }
            if (character != '\\') {
                result.push_back(character);
                continue;
            }
            if (position_ >= text_.size()) {
                SetError("Incomplete string escape.");
                return false;
            }
            const char escaped = text_[position_++];
            switch (escaped) {
            case '"': result.push_back('"'); break;
            case '\\': result.push_back('\\'); break;
            case '/': result.push_back('/'); break;
            case 'b': result.push_back('\b'); break;
            case 'f': result.push_back('\f'); break;
            case 'n': result.push_back('\n'); break;
            case 'r': result.push_back('\r'); break;
            case 't': result.push_back('\t'); break;
            case 'u': {
                uint32_t codePoint = 0;
                if (!ParseHex4(codePoint)) {
                    return false;
                }
                // SceneWriterはUTF-8を直接保存する。外部JSONの基本的な\uXXXXにも対応する。
                if (codePoint >= 0xd800 && codePoint <= 0xdfff) {
                    SetError("UTF-16 surrogate escapes are not supported.");
                    return false;
                }
                AppendUtf8(result, codePoint);
                break;
            }
            default:
                SetError("Invalid string escape.");
                return false;
            }
        }
        SetError("Unterminated JSON string.");
        return false;
    }

    bool ParseNumber(JsonValue& result) {
        const size_t start = position_;
        if (text_[position_] == '-') {
            ++position_;
        }
        if (position_ >= text_.size()) {
            SetError("Incomplete number.");
            return false;
        }
        if (text_[position_] == '0') {
            ++position_;
        } else if (std::isdigit(static_cast<unsigned char>(text_[position_])) != 0) {
            while (position_ < text_.size() &&
                std::isdigit(static_cast<unsigned char>(text_[position_])) != 0) {
                ++position_;
            }
        } else {
            SetError("Invalid number.");
            return false;
        }
        if (position_ < text_.size() && text_[position_] == '.') {
            ++position_;
            const size_t fractionStart = position_;
            while (position_ < text_.size() &&
                std::isdigit(static_cast<unsigned char>(text_[position_])) != 0) {
                ++position_;
            }
            if (fractionStart == position_) {
                SetError("Invalid number fraction.");
                return false;
            }
        }
        if (position_ < text_.size() &&
            (text_[position_] == 'e' || text_[position_] == 'E')) {
            ++position_;
            if (position_ < text_.size() &&
                (text_[position_] == '+' || text_[position_] == '-')) {
                ++position_;
            }
            const size_t exponentStart = position_;
            while (position_ < text_.size() &&
                std::isdigit(static_cast<unsigned char>(text_[position_])) != 0) {
                ++position_;
            }
            if (exponentStart == position_) {
                SetError("Invalid number exponent.");
                return false;
            }
        }

        const std::string numberText = text_.substr(start, position_ - start);
        char* end = nullptr;
        const double value = std::strtod(numberText.c_str(), &end);
        if (end == nullptr || *end != '\0' || !std::isfinite(value)) {
            SetError("Number is outside the supported range.");
            return false;
        }
        result.type = JsonValue::Type::Number;
        result.number = value;
        return true;
    }

    bool ParseArray(JsonValue& result, size_t depth) {
        if (!Consume('[')) {
            return false;
        }
        result.type = JsonValue::Type::Array;
        result.array.clear();
        SkipWhitespace();
        if (position_ < text_.size() && text_[position_] == ']') {
            ++position_;
            return true;
        }
        while (true) {
            JsonValue element;
            if (!ParseValue(element, depth)) {
                return false;
            }
            result.array.push_back(std::move(element));
            SkipWhitespace();
            if (position_ < text_.size() && text_[position_] == ']') {
                ++position_;
                return true;
            }
            if (!Consume(',')) {
                return false;
            }
            SkipWhitespace();
        }
    }

    bool ParseObject(JsonValue& result, size_t depth) {
        if (!Consume('{')) {
            return false;
        }
        result.type = JsonValue::Type::Object;
        result.object.clear();
        SkipWhitespace();
        if (position_ < text_.size() && text_[position_] == '}') {
            ++position_;
            return true;
        }
        while (true) {
            std::string key;
            if (!ParseString(key)) {
                return false;
            }
            SkipWhitespace();
            if (!Consume(':')) {
                return false;
            }
            JsonValue value;
            if (!ParseValue(value, depth)) {
                return false;
            }
            result.object[std::move(key)] = std::move(value);
            SkipWhitespace();
            if (position_ < text_.size() && text_[position_] == '}') {
                ++position_;
                return true;
            }
            if (!Consume(',')) {
                return false;
            }
            SkipWhitespace();
        }
    }

    const std::string& text_;
    size_t position_ = 0;
    std::string error_;
};

std::filesystem::path MakePathFromUtf8(const std::string& text) {
    const auto* first = reinterpret_cast<const char8_t*>(text.data());
    const std::u8string utf8(first, first + text.size());
    return std::filesystem::path(utf8);
}

void WriteIndent(std::ostream& output, int indent) {
    for (int index = 0; index < indent; ++index) {
        output.put(' ');
    }
}

void WriteString(std::ostream& output, const std::string& text) {
    static constexpr char kHex[] = "0123456789abcdef";
    output.put('"');
    for (const unsigned char character : text) {
        switch (character) {
        case '"': output << "\\\""; break;
        case '\\': output << "\\\\"; break;
        case '\b': output << "\\b"; break;
        case '\f': output << "\\f"; break;
        case '\n': output << "\\n"; break;
        case '\r': output << "\\r"; break;
        case '\t': output << "\\t"; break;
        default:
            if (character < 0x20) {
                output << "\\u00"
                    << kHex[(character >> 4) & 0x0f]
                    << kHex[character & 0x0f];
            } else {
                output.put(static_cast<char>(character));
            }
            break;
        }
    }
    output.put('"');
}

void WriteVector2(std::ostream& output, const Vector2& value) {
    output << '[' << value.x << ", " << value.y << ']';
}

void WriteVector3(std::ostream& output, const Vector3& value) {
    output << '[' << value.x << ", " << value.y << ", " << value.z << ']';
}

void WriteVector4(std::ostream& output, const Vector4& value) {
    output << '[' << value.x << ", " << value.y << ", "
        << value.z << ", " << value.w << ']';
}

void WriteColor4(std::ostream& output, const Color4& value) {
    output << '[' << value.r << ", " << value.g << ", "
        << value.b << ", " << value.a << ']';
}

void WriteUVTransform(
    std::ostream& output,
    const UVTransform& transform,
    int indent) {
    output << "{\n";
    WriteIndent(output, indent + 2);
    output << "\"scale\": ";
    WriteVector2(output, transform.scale);
    output << ",\n";
    WriteIndent(output, indent + 2);
    output << "\"rotation\": " << transform.rotate << ",\n";
    WriteIndent(output, indent + 2);
    output << "\"position\": ";
    WriteVector2(output, transform.translate);
    output << '\n';
    WriteIndent(output, indent);
    output << '}';
}

bool IsSerializableComponent(const Component& component) {
    return dynamic_cast<const AssetGuideComponent*>(&component)!=nullptr || dynamic_cast<const CharacterMotorComponent*>(&component)!=nullptr || dynamic_cast<const PlayerCameraRig*>(&component)!=nullptr || dynamic_cast<const UIElementComponent*>(&component) != nullptr ||
        dynamic_cast<const ModelRendererComponent*>(&component) != nullptr ||
        dynamic_cast<const SpriteRendererComponent*>(&component) != nullptr ||
        dynamic_cast<const PrimitiveRendererComponent*>(&component) != nullptr ||
        dynamic_cast<const ParticleEmitterComponent*>(&component) != nullptr ||
        dynamic_cast<const ColliderComponent*>(&component) != nullptr ||
        dynamic_cast<const RigidbodyComponent*>(&component) != nullptr ||
        dynamic_cast<const VisualScriptComponent*>(&component) != nullptr ||
        dynamic_cast<const EngineAPI::NativeScriptComponent*>(&component) != nullptr ||
        dynamic_cast<const PrefabInstanceComponent*>(&component) != nullptr ||
        dynamic_cast<const LightComponent*>(&component) != nullptr ||
        dynamic_cast<const CameraComponent*>(&component) != nullptr;
}

void WriteRendererCommon(
    std::ostream& output,
    const RendererComponent& renderer,
    int indent) {
    output << ",\n";
    WriteIndent(output, indent);
    output << "\"renderOrder\": " << renderer.RendererComponent::GetRenderOrder() << ",\n";
    WriteIndent(output, indent);
    output << "\"blendMode\": ";
    WriteString(output, GetBlendModeName(renderer.GetBlendMode()));
}

void WriteComponent(
    std::ostream& output,
    const Component& component,
    int indent, bool prefabExport = false) {
    WriteIndent(output, indent);
    output << "{\n";
    WriteIndent(output, indent + 2);

    output << "\"prefabComponentId\": ";WriteString(output,component.GetPrefabComponentId());output<<",\n";WriteIndent(output,indent+2);
    if (const auto* modelRenderer =
        dynamic_cast<const ModelRendererComponent*>(&component)) {
        output << "\"type\": \"ModelRenderer\",\n";
        WriteIndent(output, indent + 2);
        output << "\"enabled\": " << (modelRenderer->IsEnabled() ? "true" : "false");
        WriteRendererCommon(output, *modelRenderer, indent + 2);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"color\": ";
        WriteVector4(output, modelRenderer->GetColor());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"uvTransform\": ";
        WriteUVTransform(output, modelRenderer->GetUVTransform(), indent + 2);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"lighting\": "
            << (modelRenderer->IsLightingEnabled() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"frustumCulling\": "
            << (modelRenderer->IsFrustumCullingEnabled() ? "true" : "false")
            << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"modelGuid\": ";
        WriteString(output, modelRenderer->GetModelGuid());
        output << ",\n";
        // Written only when used, so scenes without LODs keep their file unchanged.
        if (!modelRenderer->GetLodLevels().empty()) {
            WriteIndent(output, indent + 2);
            output << "\"lods\": [";
            bool firstLod = true;
            for (const auto& level : modelRenderer->GetLodLevels()) {
                output << (firstLod ? "" : ", ") << "{\"modelGuid\": ";
                WriteString(output, level.modelGuid);
                output << ", \"distance\": " << level.distance << "}";
                firstLod = false;
            }
            output << "],\n";
        }
        WriteIndent(output, indent + 2);
        output << "\"animationSettings\": ";
        WriteString(output, modelRenderer->GetAnimationInitialSettings().ToJson());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"skySphere\": "
            << (modelRenderer->GetModel() != nullptr &&
                modelRenderer->GetModel()->IsSkySphere() ? "true" : "false")
            << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"animationName\": ";
        WriteString(output, modelRenderer->GetAnimationInitialSettings().clip.empty() &&
                                    modelRenderer->GetModel() &&
                                    modelRenderer->GetModel()->GetAnimationCount()
                                ? modelRenderer->GetModel()->GetAnimation(0)->name
                                : modelRenderer->GetAnimationInitialSettings().clip);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"animationLoop\": "
               << (modelRenderer->GetAnimationInitialSettings().loop ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"animationSpeed\": " << modelRenderer->GetAnimationInitialSettings().speed
               << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"animationPlayOnStart\": "
               << (modelRenderer->GetAnimationInitialSettings().autoPlay ? "true" : "false")
               << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"fallbackTextureGuid\": ";
        WriteString(output, modelRenderer->GetFallbackTextureGuid());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"materialTextureOverrides\": [";
        bool wroteMaterialTexture = false;
        const Model* model = modelRenderer->GetModel();

        // MTLと同じ状態のSlotは保存せず、Inspectorで上書きしたものだけを書き出す。
        // Material名とIndexを両方持たせ、MTLの並びが変わった場合にも復元しやすくする。
        if (model != nullptr) {
            for (uint32_t materialIndex = 0;
                materialIndex < model->GetMaterialCount();
                ++materialIndex) {
                const std::string& textureGuid =
                    modelRenderer->GetMaterialTextureGuid(materialIndex);
                const ModelMaterial* material = model->GetMaterial(materialIndex);
                if (textureGuid.empty() || material == nullptr) {
                    continue;
                }
                output << (wroteMaterialTexture ? ",\n" : "\n");
                WriteIndent(output, indent + 4);
                output << "{\"materialIndex\": " << materialIndex
                    << ", \"materialName\": ";
                WriteString(output, material->name);
                output << ", \"textureGuid\": ";
                WriteString(output, textureGuid);
                output << '}';
                wroteMaterialTexture = true;
            }
        }
        if (wroteMaterialTexture) {
            output << '\n';
            WriteIndent(output, indent + 2);
        }
        output << "],\n";
        WriteIndent(output, indent + 2);
        output << "\"materialNormalTextureOverrides\": [";
        bool wroteMaterialNormalTexture = false;

        // Normal Mapも色Textureと同じく、MTLから変更したSlotだけをSceneへ保存する。
        // 方向データなので、読み込み側ではsRGB変換を行わないLinear Textureとして復元する。
        if (model != nullptr) {
            for (uint32_t materialIndex = 0;
                materialIndex < model->GetMaterialCount();
                ++materialIndex) {
                const std::string& textureGuid =
                    modelRenderer->GetMaterialNormalTextureGuid(materialIndex);
                const ModelMaterial* material = model->GetMaterial(materialIndex);
                if (textureGuid.empty() || material == nullptr) {
                    continue;
                }
                output << (wroteMaterialNormalTexture ? ",\n" : "\n");
                WriteIndent(output, indent + 4);
                output << "{\"materialIndex\": " << materialIndex
                    << ", \"materialName\": ";
                WriteString(output, material->name);
                output << ", \"textureGuid\": ";
                WriteString(output, textureGuid);
                output << '}';
                wroteMaterialNormalTexture = true;
            }
        }
        if (wroteMaterialNormalTexture) {
            output << '\n';
            WriteIndent(output, indent + 2);
        }
        output << "],\n";
        WriteIndent(output, indent + 2);
        output << "\"materialPbrOverrides\": [";
        bool wroteMaterialPbr = false;
        if (model != nullptr) {
            for (uint32_t materialIndex = 0;
                materialIndex < model->GetMaterialCount();
                ++materialIndex) {
                const ModelMaterial* material =
                    model->GetMaterial(materialIndex);
                if (material == nullptr ||
                    !modelRenderer->IsMaterialPbrOverridden(materialIndex)) {
                    continue;
                }
                output << (wroteMaterialPbr ? ",\n" : "\n");
                WriteIndent(output, indent + 4);
                output << "{\"materialIndex\": " << materialIndex
                    << ", \"materialName\": ";
                WriteString(output, material->name);
                output << ", \"metallic\": "
                    << modelRenderer->GetMaterialMetallic(materialIndex)
                    << ", \"roughness\": "
                    << modelRenderer->GetMaterialRoughness(materialIndex)
                    << '}';
                wroteMaterialPbr = true;
            }
        }
        if (wroteMaterialPbr) {
            output << '\n';
            WriteIndent(output, indent + 2);
        }
        output << "],\n";
        WriteIndent(output, indent + 2);
        output << "\"materialUvOverrides\": [";
        bool wroteMaterialUV = false;

        // UVも個別設定がONのSlotだけを保存する。
        // OFFのSlotは読み込み後もModel Renderer全体のUVを使うため、JSONを小さく保てる。
        if (model != nullptr) {
            for (uint32_t materialIndex = 0;
                materialIndex < model->GetMaterialCount();
                ++materialIndex) {
                const ModelMaterial* material = model->GetMaterial(materialIndex);
                if (material == nullptr ||
                    !modelRenderer->IsMaterialUVTransformOverridden(
                        materialIndex)) {
                    continue;
                }
                output << (wroteMaterialUV ? ",\n" : "\n");
                WriteIndent(output, indent + 4);
                output << "{\n";
                WriteIndent(output, indent + 6);
                output << "\"materialIndex\": " << materialIndex << ",\n";
                WriteIndent(output, indent + 6);
                output << "\"materialName\": ";
                WriteString(output, material->name);
                output << ",\n";
                WriteIndent(output, indent + 6);
                output << "\"uvTransform\": ";
                WriteUVTransform(
                    output,
                    modelRenderer->GetMaterialUVTransform(materialIndex),
                    indent + 6);
                output << '\n';
                WriteIndent(output, indent + 4);
                output << '}';
                wroteMaterialUV = true;
            }
        }
        if (wroteMaterialUV) {
            output << '\n';
            WriteIndent(output, indent + 2);
        }
        output << "],\n";
        WriteIndent(output, indent + 2);
        output << "\"shaderMaterials\": [";
        bool wroteShaderMaterial = false;
        if (model != nullptr) {
            for (uint32_t materialIndex = 0;
                materialIndex < model->GetMaterialCount();
                ++materialIndex) {
                const std::shared_ptr<Material> shaderMaterial =
                    modelRenderer->GetAuthoredShaderMaterial(materialIndex);
                const ModelMaterial* modelMaterial =
                    model->GetMaterial(materialIndex);
                if (shaderMaterial == nullptr || modelMaterial == nullptr) {
                    continue;
                }
                output << (wroteShaderMaterial ? ",\n" : "\n");
                WriteIndent(output, indent + 4);
                output << "{\"materialIndex\": " << materialIndex
                    << ", \"materialName\": ";
                WriteString(output, modelMaterial->name);
                output << ", \"shader\": ";
                WriteString(output, shaderMaterial->AssetGuid().empty()
                                        ? shaderMaterial->GetShaderName()
                                        : std::string{});
                if (!shaderMaterial->AssetGuid().empty()) {
                    output << ", \"binding\": "
                           << VisualScriptJson::Dump(shaderMaterial->BindingJson());
                }

                output << ", \"parameters\": [";
                bool wroteParameter = false;
                for (const ShaderParameterDefinition& definition :
                    shaderMaterial->GetParameterDefinitions()) {
                    const ShaderParameterValue* value =
                        shaderMaterial->GetParameter(definition.name);
                    if (value == nullptr || !shaderMaterial->AssetGuid().empty()) {
                        continue;
                    }
                    output << (wroteParameter ? ", " : "");
                    output << "{\"name\": ";
                    WriteString(output, definition.name);
                    output << ", \"id\": ";
                    WriteString(output, definition.id);
                    output << ", \"type\": "
                        << static_cast<int>(definition.type)
                        << ", \"values\": ["
                        << value->floats[0] << ", "
                        << value->floats[1] << ", "
                        << value->floats[2] << ", "
                        << value->floats[3] << "], \"integer\": "
                        << value->integer << '}';
                    wroteParameter = true;
                }
                output << "], \"textures\": [";
                bool firstTexture = true;
                std::map<std::string, MaterialTextureOverride> textureOverrides(
                    shaderMaterial->TextureOverrides().begin(),
                    shaderMaterial->TextureOverrides().end());
                for (const auto& [id, texture] : textureOverrides) {
                    if (!firstTexture)
                        output << ", ";
                    firstTexture = false;
                    output << "{\"id\":";
                    WriteString(output, id);
                    output << ",\"guid\":";
                    WriteString(output, texture.guid);
                    output << ",\"srgb\":" << (texture.srgb ? "true" : "false") << '}';
                }
                output << "]}";
                wroteShaderMaterial = true;
            }
        }
        if (wroteShaderMaterial) {
            output << '\n';
            WriteIndent(output, indent + 2);
        }
        output << "]\n";
    } else if (const auto* spriteRenderer =
        dynamic_cast<const SpriteRendererComponent*>(&component)) {
        output << "\"type\": \"SpriteRenderer\",\n";
        WriteIndent(output, indent + 2);
        output << "\"enabled\": " << (spriteRenderer->IsEnabled() ? "true" : "false");
        WriteRendererCommon(output, *spriteRenderer, indent + 2);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"color\": ";
        WriteVector4(output, spriteRenderer->GetColor());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"uvTransform\": ";
        WriteUVTransform(output, spriteRenderer->GetUVTransform(), indent + 2);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"textureGuid\": ";
        WriteString(output, spriteRenderer->GetTextureGuid());
        output << '\n';
    } else if (const auto* motor=dynamic_cast<const CharacterMotorComponent*>(&component)) {
        output<<"\"type\": \"CharacterMotor\", \"enabled\": "<<(motor->IsEnabled()?"true":"false")<<", \"settingsJson\": ";WriteString(output,motor->settings.ToJson());output<<", \"graphDriven\": "<<(motor->graphDriven?"true":"false");output<<", \"referenceId\": "<<motor->referenceId<<'\n';
    } else if (const auto* rig=dynamic_cast<const PlayerCameraRig*>(&component)) {
        output<<"\"type\": \"PlayerCameraRig\", \"enabled\": "<<(rig->IsEnabled()?"true":"false")<<", \"settingsJson\": ";WriteString(output,rig->settings.ToJson());output<<", \"targetId\": "<<rig->targetId<<", \"cameraId\": "<<rig->cameraId<<", \"visualId\": "<<rig->visualId<<'\n';
    } else if (const auto* primitiveRenderer =
        dynamic_cast<const PrimitiveRendererComponent*>(&component)) {
        output << "\"type\": \"PrimitiveRenderer\",\n";
        WriteIndent(output, indent + 2);
        output << "\"enabled\": " << (primitiveRenderer->IsEnabled() ? "true" : "false");
        WriteRendererCommon(output, *primitiveRenderer, indent + 2);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"lightingEnabled\": " << (primitiveRenderer->IsLightingEnabled() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"primitiveType\": ";
        WriteString(output,
            primitiveRenderer->GetPrimitiveType() ==
            PrimitiveRendererComponent::PrimitiveType::Triangle
            ? "Triangle" : "Sphere");
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"color\": ";
        WriteVector4(output, primitiveRenderer->GetColor());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"uvTransform\": ";
        WriteUVTransform(output, primitiveRenderer->GetUVTransform(), indent + 2);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"textureGuid\": ";
        WriteString(output, primitiveRenderer->GetTextureGuid());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"triangleVertices\": [\n";
        const auto& vertices = primitiveRenderer->GetTriangleVertices();
        for (size_t index = 0; index < vertices.size(); ++index) {
            const TextureVertexData& vertex = vertices[index];
            WriteIndent(output, indent + 4);
            output << "{ \"position\": ";
            WriteVector4(output, vertex.position);
            output << ", \"uv\": ";
            WriteVector2(output, vertex.texcoord);
            output << ", \"normal\": ";
            WriteVector3(output, vertex.normal);
            output << " }" << (index + 1 < vertices.size() ? "," : "") << '\n';
        }
        WriteIndent(output, indent + 2);
        output << "]\n";
    } else if (const auto* particleEmitter =
        dynamic_cast<const ParticleEmitterComponent*>(&component)) {
        output << "\"type\": \"ParticleEmitter\",\n";
        WriteIndent(output, indent + 2);
        output << "\"enabled\": "
            << (particleEmitter->IsEnabled() ? "true" : "false");
        WriteRendererCommon(output, *particleEmitter, indent + 2);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"textureGuid\": ";
        WriteString(output, particleEmitter->GetTextureGuid());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"maxParticles\": " << particleEmitter->GetMaxParticles() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"emissionRate\": " << particleEmitter->GetEmissionRate() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"burstCount\": " << particleEmitter->GetBurstCount() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"playOnAwake\": "
            << (particleEmitter->IsPlayOnAwake() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"useAttachedLight\": "
            << (particleEmitter->UsesAttachedLight() ? "true" : "false")
            << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"inheritLightColor\": "
            << (particleEmitter->InheritsLightColor() ? "true" : "false")
            << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"lifetimeMin\": " << particleEmitter->GetLifetimeMin() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"lifetimeMax\": " << particleEmitter->GetLifetimeMax() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"speedMin\": " << particleEmitter->GetSpeedMin() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"speedMax\": " << particleEmitter->GetSpeedMax() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"direction\": ";
        WriteVector3(output, particleEmitter->GetDirection());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"spread\": " << particleEmitter->GetSpread() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"gravity\": ";
        WriteVector3(output, particleEmitter->GetGravity());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"startSize\": " << particleEmitter->GetStartSize() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"endSize\": " << particleEmitter->GetEndSize() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"startColor\": ";
        WriteColor4(output, particleEmitter->GetStartColor());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"endColor\": ";
        WriteColor4(output, particleEmitter->GetEndColor());
        output << '\n';
    } else if (const auto* ui = dynamic_cast<const UIElementComponent*>(&component)) {
        output << R"("type":"UIElement","enabled":)" << (ui->IsEnabled() ? "true" : "false");
        output << R"(,"kind":)" << static_cast<int>(ui->kind) << R"(,"position":)"; WriteVector3(output,ui->position);
        output << R"(,"size":)"; WriteVector3(output,ui->size);
        output << R"(,"anchorMin":)";
        WriteVector3(output, ui->anchorMin);
        output << R"(,"anchorMax":)";
        WriteVector3(output, ui->anchorMax);
        output << R"(,"pivot":)";
        WriteVector3(output, ui->pivot);
        output << R"(,"color":)"; WriteVector4(output,ui->color);
        output << R"(,"textColor":)"; WriteVector4(output,ui->textColor);
        output << R"(,"text":)"; WriteString(output,ui->text);
        output << R"(,"clickEvent":)"; WriteString(output,ui->clickEvent);
        const auto& appearance=ui->textAppearance;
        output << R"(,"fontGuid":)"; WriteString(output,appearance.fontGuid);
        output << R"(,"fontWeight":)" << appearance.fontWeight << R"(,"fontItalic":)" << (appearance.italic?"true":"false");
        output << R"(,"outlineEnabled":)" << (appearance.outlineEnabled?"true":"false") << R"(,"outlineColor":)";WriteVector4(output,appearance.outlineColor);
        output << R"(,"outlineWidth":)" << appearance.outlineWidth << R"(,"shadowEnabled":)" << (appearance.shadowEnabled?"true":"false") << R"(,"shadowColor":)";WriteVector4(output,appearance.shadowColor);
        output << R"(,"shadowOffset":)";WriteVector3(output,{appearance.shadowOffsetX,appearance.shadowOffsetY,0});
        output << R"(,"shadowSoftness":)" << appearance.shadowSoftness;

        if (ui->contentHeight != 0) { output << R"(,"contentHeight":)" << ui->contentHeight; }
        if (const auto style = WriteUIStyle(ui->style); !style.object.empty()) { output << R"(,"uiStyle":)" << VisualScriptJson::Dump(style); }
        output << R"(,"fontSize":)" << ui->fontSize << R"(,"value":)" << ui->value << R"(,"maximum":)" << ui->maximum
            << R"(,"order":)" << ui->order << R"(,"visible":)" << (ui->visible ? "true" : "false") << R"(,"interactable":)" << (ui->interactable ? "true" : "false") << '\n';
    } else if (const auto* native = dynamic_cast<const EngineAPI::NativeScriptComponent*>(&component)) {
        output << "\"type\": \"NativeScript\",\n";
        WriteIndent(output, indent + 2); output << "\"enabled\": " << (native->IsEnabled() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2); output << "\"scriptType\": "; WriteString(output, native->GetScriptType()); output << ",\n";
        WriteIndent(output, indent + 2); output << "\"propertiesJson\": "; WriteString(output, native->GetProperties().ToJson()); output << '\n';
    } else if (const auto* visualScript =
        dynamic_cast<const VisualScriptComponent*>(&component)) {
        output << "\"type\": \"VisualScript\",\n";
        WriteIndent(output, indent + 2);
        output << "\"enabled\": "
            << (visualScript->IsEnabled() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        if(visualScript->RunsWhilePaused()){output << "\"runsWhilePaused\": true,\n";WriteIndent(output,indent+2);}
        output << "\"customizationJson\": ";WriteString(output,visualScript->CustomizationJson());output << ",\n";WriteIndent(output,indent+2);
        output << "\"scriptGuid\": ";WriteString(output,visualScript->GetScriptGuid());output << ",\n";WriteIndent(output,indent+2);
        if(visualScript->GetScriptPath().empty()||visualScript->IsGraphDirty()){output << "\"graphJson\": ";WriteString(output,visualScript->GraphJson());output << ",\n";WriteIndent(output,indent+2);}
        output << "\"scriptPath\": ";
        WriteString(output, visualScript->GetScriptPath());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"breakpoints\": [";
        bool firstBreakpoint = true;
        for (int id : visualScript->GetBreakpoints()) {
            if (visualScript->GetGraph().FindNode(id) == nullptr) { continue; }
            if (!firstBreakpoint) { output << ", "; }
            firstBreakpoint = false; output << id;
        }
        output << "],\n";
        WriteIndent(output, indent + 2);
        output << "\"functionBreakpoints\": {";
        bool firstFunction=true;
        for(const auto& [graph,points]:visualScript->GetFunctionBreakpoints()) {
            const auto* body=visualScript->GetGraph().FindGraph(graph);if(!body)continue;
            if(!firstFunction)output<<", ";firstFunction=false;WriteString(output,graph);output<<": [";bool firstPoint=true;
            for(int id:points)if(body->FindNode(id)){if(!firstPoint)output<<", ";firstPoint=false;output<<id;}output<<"]";
        }
        output<<"},\n";WriteIndent(output,indent+2);
        output << "\"parametersJson\": ";
        auto parameters=visualScript->GetParameterState();
        if(prefabExport){for(const auto& [id,value]:parameters.overrides)parameters.prefabDefaults[id]=value;parameters.overrides=parameters.prefabDefaults;parameters.prefabDefaults.clear();parameters.prefabGuid.clear();}
        WriteString(output,VisualScriptParameters::Serialize(parameters));output << ",\n";
        WriteIndent(output,indent+2);
        output << "\"objectReferences\": [";
        bool firstReference = true;
        for (const auto& [name, id] : visualScript->GetObjectReferences()) {
            if (id == 0) { continue; }
            if (!firstReference) { output << ", "; }
            firstReference = false;
            output << "{\"name\": ";
            WriteString(output, name);
            output << ", \"id\": " << id << '}';
        }
        output << "]\n";
    } else if(const auto* guide=dynamic_cast<const AssetGuideComponent*>(&component)){
        output << "\"type\": \"AssetGuide\", \"enabled\": " << (guide->IsEnabled()?"true":"false") << ", \"guideGuid\": ";WriteString(output,guide->guideGuid);output << ", \"roles\": {";bool first=true;for(const auto& [role,key]:guide->roles){if(!first)output << ",";first=false;WriteString(output,role);output << ":";WriteString(output,key);}output << "}\n";
    } else if (const auto* rigidbody =
        dynamic_cast<const RigidbodyComponent*>(&component)) {
        output << "\"type\": \"Rigidbody\",\n";
        WriteIndent(output, indent + 2);
        output << "\"enabled\": "
            << (rigidbody->IsEnabled() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"bodyType\": ";
        const char* bodyType = "Dynamic";
        if (rigidbody->GetBodyType() ==
            RigidbodyComponent::BodyType::Static) {
            bodyType = "Static";
        } else if (rigidbody->GetBodyType() ==
            RigidbodyComponent::BodyType::Kinematic) {
            bodyType = "Kinematic";
        }
        WriteString(output, bodyType);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"mass\": " << rigidbody->GetMass() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"velocity\": ";
        WriteVector3(output, rigidbody->GetVelocity());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"acceleration\": ";
        WriteVector3(output, rigidbody->GetAcceleration());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"useGravity\": "
            << (rigidbody->UsesGravity() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"drag\": " << rigidbody->GetDrag() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"restitution\": "
            << rigidbody->GetRestitution() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"friction\": " << rigidbody->GetFriction() << '\n';
    } else if (const auto* collider =
        dynamic_cast<const ColliderComponent*>(&component)) {
        output << "\"type\": \"Collider\",\n";
        WriteIndent(output, indent + 2);
        output << "\"enabled\": "
            << (collider->IsEnabled() ? "true" : "false");
        WriteRendererCommon(output, *collider, indent + 2);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"colliderType\": ";
        const char* colliderType = "Sphere";
        if (collider->GetColliderType() ==
            ColliderComponent::ColliderType::Aabb) {
            colliderType = "AABB";
        } else if (collider->GetColliderType() ==
            ColliderComponent::ColliderType::Obb) {
            colliderType = "OBB";
        } else if (collider->GetColliderType() == ColliderComponent::ColliderType::Mesh) {
            colliderType = "Mesh";
        } else if (collider->GetColliderType() == ColliderComponent::ColliderType::Capsule) {
            colliderType = "Capsule";
        }
        WriteString(output, colliderType);
        if (collider->GetColliderType() == ColliderComponent::ColliderType::Mesh) {
            output << ",\n";
            WriteIndent(output, indent + 2);
            output << "\"meshTriangles\": [";
            bool first = true;
            for (const auto& triangle : collider->GetMeshTriangles()) {
                if (!first)
                    output << ',';
                first = false;
                output << '[';
                for (size_t i = 0; i < 3; ++i) {
                    if (i)
                        output << ',';
                    WriteVector3(output, triangle[i]);
                }
                output << ']';
            }
            output << ']';
        }
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"center\": ";
        WriteVector3(output, collider->GetCenterOffset());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"radius\": " << collider->GetRadius() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"height\": " << collider->GetHeight() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"halfExtents\": ";
        WriteVector3(output, collider->GetHalfExtents());
        output << ",\n";
        WriteIndent(output, indent + 2);
        if (!collider->GetColliderName().empty()) {
            output << "\"colliderName\": ";
            WriteString(output, collider->GetColliderName());
            output << ",\n";
            WriteIndent(output, indent + 2);
        }
        output << "\"trigger\": "
            << (collider->IsTrigger() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"debugDraw\": "
            << (collider->IsDebugDrawEnabled() ? "true" : "false") << '\n';
    } else if (const auto* prefab =
        dynamic_cast<const PrefabInstanceComponent*>(&component)) {
        output << "\"type\": \"PrefabInstance\",\n";
        WriteIndent(output, indent + 2);
        output << "\"enabled\": "
            << (prefab->IsEnabled() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"prefabGuid\": ";
        WriteString(output, prefab->GetPrefabGuid());
        output<<",\n";WriteIndent(output,indent+2);output<<"\"baselineJson\": ";WriteString(output,prefab->GetBaselineJson());
        output<<",\n";WriteIndent(output,indent+2);output<<"\"overridesJson\": ";WriteString(output,prefab->GetOverridesJson());
        output<<",\n";WriteIndent(output,indent+2);output<<"\"sourceRevision\": ";WriteString(output,prefab->GetSourceRevision());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"autoUpdate\": "
            << (prefab->IsAutoUpdateEnabled() ? "true" : "false") << '\n';
    } else if (const auto* light =
        dynamic_cast<const LightComponent*>(&component)) {
        output << "\"type\": \"Light\",\n";
        WriteIndent(output, indent + 2);
        output << "\"enabled\": " << (light->IsEnabled() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"lightType\": ";
        const char* lightTypeName = "Point";
        if (light->GetLightType() == LightComponent::LightType::Directional) {
            lightTypeName = "Directional";
        } else if (light->GetLightType() == LightComponent::LightType::Spot) {
            lightTypeName = "Spot";
        }
        WriteString(output, lightTypeName);
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"lightEnabled\": "
            << (light->IsLightEnabled() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"color\": ";
        WriteColor4(output, light->GetColor());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"intensity\": " << light->GetIntensity() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"radius\": " << light->GetRadius() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"decay\": " << light->GetDecay() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"innerAngle\": " << light->GetInnerAngle() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"outerAngle\": " << light->GetOuterAngle() << '\n';
    } else if (const auto* camera =
        dynamic_cast<const CameraComponent*>(&component)) {
        output << "\"type\": \"Camera\",\n";
        WriteIndent(output, indent + 2);
        output << "\"enabled\": " << (camera->IsEnabled() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"inputEnabled\": "
            << (camera->IsInputEnabled() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"target\": ";
        WriteVector3(output, camera->GetTarget());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"yaw\": " << camera->GetYaw() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"pitch\": " << camera->GetPitch() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"distance\": " << camera->GetDistance() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"orthographic\": "
            << (camera->IsOrthographic() ? "true" : "false") << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"fovY\": " << camera->GetFovY() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"nearClip\": " << camera->GetNearClip() << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"renderFeaturesJson\": ";
        WriteString(output, camera->GetRenderFeatureOverrides());
        output << ",\n";
        WriteIndent(output, indent + 2);
        output << "\"farClip\": " << camera->GetFarClip() << '\n';
    }

    WriteIndent(output, indent);
    output << '}';
}

bool SetReadError(
    std::string& error,
    const std::string& field,
    const std::string& expected) {
    error = "Field '" + field + "' must be " + expected + ".";
    return false;
}

VisualScriptJson::JsonValue SharedMaterialJson(const JsonValue& source) {
    VisualScriptJson::JsonValue j;
    j.type = static_cast<VisualScriptJson::JsonValue::Type>(source.type);
    j.boolean = source.boolean;
    j.number = source.number;
    j.string = source.string;
    for (const auto& v : source.array)
        j.array.push_back(SharedMaterialJson(v));
    for (const auto& [k, v] : source.object)
        j.object[k] = SharedMaterialJson(v);
    return j;
}

bool ReadString(
    const JsonValue& object,
    const char* key,
    std::string& result,
    std::string& error) {
    const JsonValue* value = object.Find(key);
    if (value == nullptr || value->type != JsonValue::Type::String) {
        return SetReadError(error, key, "a string");
    }
    result = value->string;
    return true;
}

bool ReadRendererBlendMode(
    const JsonValue& object,
    BlendMode& result,
    std::string& error) {
    result = BlendMode::Normal;
    const JsonValue* value = object.Find("blendMode");
    if (value == nullptr) {
        // 旧形式のSceneには項目がないため、通常αブレンドとして読み込む。
        return true;
    }
    if (value->type != JsonValue::Type::String) {
        return SetReadError(error, "blendMode", "a string");
    }
    if (!TryParseBlendMode(value->string, result)) {
        error = "Unsupported blend mode: " + value->string;
        return false;
    }
    return true;
}

// version 2はGUID、version 1はファイルパスを持つ。
// 古いSceneを一度読み込んで保存すれば、自動的にGUID形式へ移行される。
bool ReadAssetReference(
    const JsonValue& object,
    const char* guidKey,
    const char* legacyPathKey,
    std::string& result,
    std::string& error) {
    if (object.Find(guidKey) != nullptr) {
        return ReadString(object, guidKey, result, error);
    }
    return ReadString(object, legacyPathKey, result, error);
}

bool ReadBool(
    const JsonValue& object,
    const char* key,
    bool& result,
    std::string& error) {
    const JsonValue* value = object.Find(key);
    if (value == nullptr || value->type != JsonValue::Type::Boolean) {
        return SetReadError(error, key, "a boolean");
    }
    result = value->boolean;
    return true;
}

bool ReadFloat(
    const JsonValue& object,
    const char* key,
    float& result,
    std::string& error) {
    const JsonValue* value = object.Find(key);
    if (value == nullptr || value->type != JsonValue::Type::Number ||
        value->number < -(std::numeric_limits<float>::max)() ||
        value->number > (std::numeric_limits<float>::max)()) {
        return SetReadError(error, key, "a finite float");
    }
    result = static_cast<float>(value->number);
    return true;
}

bool ReadInt(
    const JsonValue& object,
    const char* key,
    int& result,
    std::string& error) {
    const JsonValue* value = object.Find(key);
    if (value == nullptr || value->type != JsonValue::Type::Number ||
        std::floor(value->number) != value->number ||
        value->number < static_cast<double>((std::numeric_limits<int>::min)()) ||
        value->number > static_cast<double>((std::numeric_limits<int>::max)())) {
        return SetReadError(error, key, "an integer");
    }
    result = static_cast<int>(value->number);
    return true;
}

bool ReadIdValue(
    const JsonValue& value,
    GameObject::Id& result,
    std::string& error,
    const char* fieldName) {
    if (value.type != JsonValue::Type::Number ||
        std::floor(value.number) != value.number || value.number <= 0.0 ||
        value.number > static_cast<double>((std::numeric_limits<GameObject::Id>::max)())) {
        return SetReadError(error, fieldName, "a positive integer ID");
    }
    result = static_cast<GameObject::Id>(value.number);
    return true;
}

bool ReadVector2Value(
    const JsonValue& value,
    Vector2& result,
    std::string& error,
    const char* fieldName) {
    if (value.type != JsonValue::Type::Array || value.array.size() != 2) {
        return SetReadError(error, fieldName, "an array of 2 numbers");
    }
    for (const JsonValue& element : value.array) {
        if (element.type != JsonValue::Type::Number ||
            element.number < -(std::numeric_limits<float>::max)() ||
            element.number > (std::numeric_limits<float>::max)()) {
            return SetReadError(error, fieldName, "an array of 2 finite numbers");
        }
    }
    result = {
        static_cast<float>(value.array[0].number),
        static_cast<float>(value.array[1].number)
    };
    return true;
}

bool ReadVector3Value(
    const JsonValue& value,
    Vector3& result,
    std::string& error,
    const char* fieldName) {
    if (value.type != JsonValue::Type::Array || value.array.size() != 3) {
        return SetReadError(error, fieldName, "an array of 3 numbers");
    }
    for (const JsonValue& element : value.array) {
        if (element.type != JsonValue::Type::Number ||
            element.number < -(std::numeric_limits<float>::max)() ||
            element.number > (std::numeric_limits<float>::max)()) {
            return SetReadError(error, fieldName, "an array of 3 finite numbers");
        }
    }
    result = {
        static_cast<float>(value.array[0].number),
        static_cast<float>(value.array[1].number),
        static_cast<float>(value.array[2].number)
    };
    return true;
}

bool ReadVector4Value(
    const JsonValue& value,
    Vector4& result,
    std::string& error,
    const char* fieldName) {
    if (value.type != JsonValue::Type::Array || value.array.size() != 4) {
        return SetReadError(error, fieldName, "an array of 4 numbers");
    }
    for (const JsonValue& element : value.array) {
        if (element.type != JsonValue::Type::Number ||
            element.number < -(std::numeric_limits<float>::max)() ||
            element.number > (std::numeric_limits<float>::max)()) {
            return SetReadError(error, fieldName, "an array of 4 finite numbers");
        }
    }
    result = {
        static_cast<float>(value.array[0].number),
        static_cast<float>(value.array[1].number),
        static_cast<float>(value.array[2].number),
        static_cast<float>(value.array[3].number)
    };
    return true;
}

bool ReadColor4Value(
    const JsonValue& value,
    Color4& result,
    std::string& error,
    const char* fieldName) {
    Vector4 vector{};
    if (!ReadVector4Value(value, vector, error, fieldName)) {
        return false;
    }
    result = { vector.x, vector.y, vector.z, vector.w };
    return true;
}

bool ReadUVTransform(
    const JsonValue& object,
    UVTransform& result,
    std::string& error) {
    const JsonValue* scale = object.Find("scale");
    const JsonValue* position = object.Find("position");
    if (object.type != JsonValue::Type::Object || scale == nullptr ||
        position == nullptr ||
        !ReadVector2Value(*scale, result.scale, error, "uvTransform.scale") ||
        !ReadFloat(object, "rotation", result.rotate, error) ||
        !ReadVector2Value(
            *position, result.translate, error, "uvTransform.position")) {
        return false;
    }
    return true;
}

bool ReadTransform(
    const JsonValue& object,
    TransformData& result,
    std::string& error) {
    const JsonValue* scale = object.Find("scale");
    const JsonValue* rotation = object.Find("rotation");
    const JsonValue* position = object.Find("position");
    if (object.type != JsonValue::Type::Object || scale == nullptr ||
        rotation == nullptr || position == nullptr ||
        !ReadVector3Value(*scale, result.scale, error, "transform.scale") ||
        !ReadVector3Value(
            *rotation, result.rotate, error, "transform.rotation") ||
        !ReadVector3Value(
            *position, result.translate, error, "transform.position")) {
        return false;
    }
    return true;
}

bool ReadTextAppearance(const JsonValue& source,UITextAppearance& appearance,std::string& error) {
    if(source.Find("fontGuid")!=nullptr&&!ReadString(source,"fontGuid",appearance.fontGuid,error)) { return false; }
    if(source.Find("fontWeight")!=nullptr) { float value=0;if(!ReadFloat(source,"fontWeight",value,error)||value<100||value>900||std::floor(value)!=value) { error="Invalid UI font weight.";return false; }appearance.fontWeight=static_cast<int>(value); }
    if(source.Find("fontItalic")!=nullptr&&!ReadBool(source,"fontItalic",appearance.italic,error)) { return false; }
    if(source.Find("outlineEnabled")!=nullptr&&!ReadBool(source,"outlineEnabled",appearance.outlineEnabled,error)) { return false; }
    if(const auto* value=source.Find("outlineColor");value!=nullptr&&!ReadVector4Value(*value,appearance.outlineColor,error,"outlineColor")) { return false; }
    if(source.Find("outlineWidth")!=nullptr&&!ReadFloat(source,"outlineWidth",appearance.outlineWidth,error)) { return false; }
    if(source.Find("shadowEnabled")!=nullptr&&!ReadBool(source,"shadowEnabled",appearance.shadowEnabled,error)) { return false; }
    if(const auto* value=source.Find("shadowColor");value!=nullptr&&!ReadVector4Value(*value,appearance.shadowColor,error,"shadowColor")) { return false; }
    if(const auto* value=source.Find("shadowOffset")) { Vector3 offset{};if(!ReadVector3Value(*value,offset,error,"shadowOffset")||offset.z!=0) { error="UI shadow offset requires [x,y,0].";return false; }appearance.shadowOffsetX=offset.x;appearance.shadowOffsetY=offset.y; }
    if(source.Find("shadowSoftness")!=nullptr&&!ReadFloat(source,"shadowSoftness",appearance.shadowSoftness,error)) { return false; }
    return appearance.Validate(error);
}

bool ReadColliderMesh(const JsonValue& component,
                      std::vector<ColliderComponent::Triangle>& triangles, std::string& error) {
    const auto* mesh = component.Find("meshTriangles");
    if (!mesh || mesh->type != JsonValue::Type::Array || mesh->array.empty() ||
        mesh->array.size() > 1000000) {
        error = "Mesh ColliderのmeshTrianglesが不正です。";
        return false;
    }
    triangles.clear();
    triangles.reserve(mesh->array.size());
    for (const auto& face : mesh->array) {
        if (face.type != JsonValue::Type::Array || face.array.size() != 3) {
            error = "Mesh Colliderは三角形の頂点を3つ指定してください。";
            return false;
        }
        ColliderComponent::Triangle triangle{};
        for (size_t i = 0; i < 3; ++i)
            if (!ReadVector3Value(face.array[i], triangle[i], error, "meshTriangles"))
                return false;
        triangles.push_back(triangle);
    }
    ColliderComponent check(nullptr, -1, ColliderComponent::ColliderType::Mesh);
    return check.SetMeshTriangles(triangles, error);
}

bool ReadHierarchyDrawOrder(const JsonValue& root, bool& enabled, std::string& error) {
    enabled = true;
    if (const auto* value = root.Find("hierarchyDrawOrder")) {
        if (value->type != JsonValue::Type::Boolean) {
            error = "hierarchyDrawOrder must be Boolean.";
            return false;
        }
        enabled = value->boolean;
    }
    return true;
}
bool ReadUICanvas(const JsonValue& root, UICanvasSettings& settings, std::string& error) {
    if (const auto* canvas = root.Find("uiCanvas")) {
        int version = 0;
        if (canvas->type != JsonValue::Type::Object ||
            !ReadInt(*canvas, "version", version, error) || version != 1 ||
            !ReadInt(*canvas, "width", settings.width, error) ||
            !ReadInt(*canvas, "height", settings.height, error) ||
            !ReadInt(*canvas, "scaleMode", settings.scaleMode, error) || !settings.IsValid()) {
            error = "UI Canvas settings are invalid.";
            return false;
        }
    }
    return true;
}
bool ReadUILayout(const JsonValue& source, UIElementComponent& ui, std::string& error) {
    for (const auto& pair : std::vector<std::pair<const char*, Vector3*>>{
             {"anchorMin", &ui.anchorMin}, {"anchorMax", &ui.anchorMax}, {"pivot", &ui.pivot}})
        if (const auto* v = source.Find(pair.first)) {
            if (!ReadVector3Value(*v, *pair.second, error, pair.first))
                return false;
            const auto& p = *pair.second;
            if (p.x < 0 || p.x > 1 || p.y < 0 || p.y > 1 || p.z != 0) {
                error = "UI anchor/pivot must be in [0,1].";
                return false;
            }
        }
    if (ui.anchorMin.x > ui.anchorMax.x || ui.anchorMin.y > ui.anchorMax.y) {
        error = "UI anchor ranges are reversed.";
        return false;
    }
    return true;
}
bool ValidateComponent(const JsonValue& component, std::string& error) {
    if (component.type != JsonValue::Type::Object) {
        return SetReadError(error, "components[]", "an object");
    }
    if(component.Find("prefabComponentId")){std::string id;if(!ReadString(component,"prefabComponentId",id,error)||id.empty()||id.size()>128)return SetReadError(error,"prefabComponentId","a nonempty ID of at most 128 bytes");}
    std::string type;
    bool enabled = false;
    if (!ReadString(component, "type", type, error) ||
        !ReadBool(component, "enabled", enabled, error)) {
        return false;
    }
    (void)enabled;

    if (type == "ModelRenderer" || type == "SpriteRenderer" ||
        type == "PrimitiveRenderer") {
        int renderOrder = 0;
        BlendMode blendMode = BlendMode::Normal;
        Vector4 color{};
        UVTransform uv{};
        const JsonValue* colorValue = component.Find("color");
        const JsonValue* uvValue = component.Find("uvTransform");
        std::string assetReference;
        if (!ReadInt(component, "renderOrder", renderOrder, error) ||
            !ReadRendererBlendMode(component, blendMode, error) ||
            colorValue == nullptr || uvValue == nullptr ||
            !ReadVector4Value(*colorValue, color, error, "color") ||
            !ReadUVTransform(*uvValue, uv, error)) {
            return false;
        }
        (void)renderOrder;
        (void)blendMode;
        (void)color;
        (void)uv;

        if (type == "ModelRenderer") {
            if (component.Find("animationSettings")) {
                std::string text;
                AnimationInitialSettings settings;
                if (!ReadString(component, "animationSettings", text, error) ||
                    !AnimationInitialSettings::FromJson(text, settings, error))
                    return false;
            }
            bool lighting = false;
            bool skySphere = false;
            bool frustumCulling = true;
            std::string modelReference;
            if (!ReadBool(component, "lighting", lighting, error) ||
                !ReadAssetReference(
                    component, "modelGuid", "modelPath",
                    modelReference, error) ||
                !ReadBool(component, "skySphere", skySphere, error) ||
                !ReadAssetReference(
                    component, "fallbackTextureGuid",
                    "fallbackTexturePath", assetReference, error)) {
                return false;
            }
            if (component.Find("frustumCulling") != nullptr &&
                !ReadBool(
                    component,
                    "frustumCulling",
                    frustumCulling,
                    error)) {
                return false;
            }

            const JsonValue* overrides =
                component.Find("materialTextureOverrides");
            if (overrides != nullptr) {
                if (overrides->type != JsonValue::Type::Array) {
                    return SetReadError(
                        error, "materialTextureOverrides", "an array");
                }
                for (const JsonValue& overrideValue : overrides->array) {
                    int materialIndex = -1;
                    std::string materialName;
                    std::string textureGuid;
                    if (overrideValue.type != JsonValue::Type::Object ||
                        !ReadInt(
                            overrideValue,
                            "materialIndex",
                            materialIndex,
                            error) ||
                        materialIndex < 0 ||
                        !ReadString(
                            overrideValue,
                            "materialName",
                            materialName,
                            error) ||
                        !ReadString(
                            overrideValue,
                            "textureGuid",
                            textureGuid,
                            error)) {
                        if (error.empty()) {
                            error = "materialTextureOverrides[] is invalid.";
                        }
                        return false;
                    }
                }
            }

            const JsonValue* normalOverrides =
                component.Find("materialNormalTextureOverrides");
            if (normalOverrides != nullptr) {
                if (normalOverrides->type != JsonValue::Type::Array) {
                    return SetReadError(
                        error, "materialNormalTextureOverrides", "an array");
                }
                for (const JsonValue& overrideValue : normalOverrides->array) {
                    int materialIndex = -1;
                    std::string materialName;
                    std::string textureGuid;
                    if (overrideValue.type != JsonValue::Type::Object ||
                        !ReadInt(
                            overrideValue,
                            "materialIndex",
                            materialIndex,
                            error) ||
                        materialIndex < 0 ||
                        !ReadString(
                            overrideValue,
                            "materialName",
                            materialName,
                            error) ||
                        !ReadString(
                            overrideValue,
                            "textureGuid",
                            textureGuid,
                            error)) {
                        if (error.empty()) {
                            error =
                                "materialNormalTextureOverrides[] is invalid.";
                        }
                        return false;
                    }
                }
            }

            const JsonValue* pbrOverrides =
                component.Find("materialPbrOverrides");
            if (pbrOverrides != nullptr) {
                if (pbrOverrides->type != JsonValue::Type::Array) {
                    return SetReadError(
                        error, "materialPbrOverrides", "an array");
                }
                for (const JsonValue& overrideValue : pbrOverrides->array) {
                    int materialIndex = -1;
                    std::string materialName;
                    float metallic = 0.0f;
                    float roughness = 0.5f;
                    if (overrideValue.type != JsonValue::Type::Object ||
                        !ReadInt(
                            overrideValue,
                            "materialIndex",
                            materialIndex,
                            error) ||
                        materialIndex < 0 ||
                        !ReadString(
                            overrideValue,
                            "materialName",
                            materialName,
                            error) ||
                        !ReadFloat(
                            overrideValue,
                            "metallic",
                            metallic,
                            error) ||
                        !ReadFloat(
                            overrideValue,
                            "roughness",
                            roughness,
                            error) ||
                        metallic < 0.0f || metallic > 1.0f ||
                        roughness < 0.04f || roughness > 1.0f) {
                        if (error.empty()) {
                            error = "materialPbrOverrides[] is invalid.";
                        }
                        return false;
                    }
                }
            }

            const JsonValue* uvOverrides =
                component.Find("materialUvOverrides");

            // Material別UVが存在しない旧Sceneもそのまま読み込めるよう、
            // この項目自体は必須にせず、存在する場合だけ内容を厳密に検証する。
            if (uvOverrides == nullptr) {
                return true;
            }
            if (uvOverrides->type != JsonValue::Type::Array) {
                return SetReadError(
                    error, "materialUvOverrides", "an array");
            }
            for (const JsonValue& overrideValue : uvOverrides->array) {
                int materialIndex = -1;
                std::string materialName;
                UVTransform materialUV{};
                const JsonValue* materialUVValue =
                    overrideValue.Find("uvTransform");
                if (overrideValue.type != JsonValue::Type::Object ||
                    !ReadInt(
                        overrideValue, "materialIndex", materialIndex, error) ||
                    materialIndex < 0 ||
                    !ReadString(
                        overrideValue, "materialName", materialName, error) ||
                    materialUVValue == nullptr ||
                    !ReadUVTransform(
                        *materialUVValue, materialUV, error)) {
                    if (error.empty()) {
                        error = "materialUvOverrides[] is invalid.";
                    }
                    return false;
                }
            }
            return true;
        }
        if (!ReadAssetReference(
            component, "textureGuid", "texturePath",
            assetReference, error)) {
            return false;
        }
        if (type == "PrimitiveRenderer") {
            bool lightingEnabled = true;
            if (component.Find("lightingEnabled") && !ReadBool(component,"lightingEnabled",lightingEnabled,error)) return false;
            std::string primitiveType;
            const JsonValue* vertices = component.Find("triangleVertices");
            if (!ReadString(
                component, "primitiveType", primitiveType, error) ||
                (primitiveType != "Triangle" && primitiveType != "Sphere") ||
                vertices == nullptr || vertices->type != JsonValue::Type::Array ||
                vertices->array.size() !=
                PrimitiveRendererComponent::kTriangleVertexCount) {
                error = "PrimitiveRenderer contains invalid primitive or vertices.";
                return false;
            }
            for (const JsonValue& vertex : vertices->array) {
                if (vertex.type != JsonValue::Type::Object) {
                    error = "triangleVertices[] must be an object.";
                    return false;
                }
                Vector4 position{};
                Vector2 uvValueResult{};
                Vector3 normal{};
                const JsonValue* positionValue = vertex.Find("position");
                const JsonValue* vertexUv = vertex.Find("uv");
                const JsonValue* normalValue = vertex.Find("normal");
                if (positionValue == nullptr || vertexUv == nullptr ||
                    normalValue == nullptr ||
                    !ReadVector4Value(
                        *positionValue, position, error, "vertex.position") ||
                    !ReadVector2Value(*vertexUv, uvValueResult, error, "vertex.uv") ||
                    !ReadVector3Value(
                        *normalValue, normal, error, "vertex.normal")) {
                    return false;
                }
            }
        }
        return true;
    }

    if (type == "PrefabInstance") {
        for(const auto* field:{"baselineJson","overridesJson","sourceRevision"})if(component.Find(field)){std::string value;if(!ReadString(component,field,value,error))return false;}
        if(const auto* ledger=component.Find("overridesJson")){std::vector<PrefabOverrideService::Patch> patches;if(!PrefabOverrideService::Deserialize(ledger->string,patches,error))return false;}
        if(const auto* baseline=component.Find("baselineJson");baseline&&!baseline->string.empty()){
            VisualScriptJson::JsonValue model;if(!VisualScriptJson::JsonParser(baseline->string).Parse(model,error))return false;
            if(!model.Find("root")||model.Find("root")->type!=VisualScriptJson::JsonValue::Type::String||!model.Find("objects")||model.Find("objects")->type!=VisualScriptJson::JsonValue::Type::Object)return SetReadError(error,"baselineJson","a canonical prefab model");
        }
        std::string prefabGuid;
        bool autoUpdate = true;
        return ReadString(component, "prefabGuid", prefabGuid, error) &&
            ReadBool(component, "autoUpdate", autoUpdate, error);
    }

    if (type == "ParticleEmitter") {
        int renderOrder = 0;
        int maxParticles = 0;
        int burstCount = 0;
        BlendMode blendMode = BlendMode::Add;
        bool playOnAwake = true;
        bool useAttachedLight = false;
        bool inheritLightColor = true;
        float value = 0.0f;
        Vector3 vector{};
        Color4 color{};
        std::string textureReference;
        const JsonValue* direction = component.Find("direction");
        const JsonValue* gravity = component.Find("gravity");
        const JsonValue* startColor = component.Find("startColor");
        const JsonValue* endColor = component.Find("endColor");
        const bool valid = ReadInt(component, "renderOrder", renderOrder, error) &&
            ReadRendererBlendMode(component, blendMode, error) &&
            ReadAssetReference(
                component, "textureGuid", "texturePath",
                textureReference, error) &&
            ReadInt(component, "maxParticles", maxParticles, error) &&
            maxParticles > 0 &&
            maxParticles <= static_cast<int>(ParticleDrawer::kMaxParticleCount) &&
            ReadFloat(component, "emissionRate", value, error) && value >= 0.0f &&
            ReadInt(component, "burstCount", burstCount, error) && burstCount >= 0 &&
            ReadBool(component, "playOnAwake", playOnAwake, error) &&
            ReadFloat(component, "lifetimeMin", value, error) && value > 0.0f &&
            ReadFloat(component, "lifetimeMax", value, error) && value > 0.0f &&
            ReadFloat(component, "speedMin", value, error) &&
            ReadFloat(component, "speedMax", value, error) &&
            direction != nullptr &&
            ReadVector3Value(*direction, vector, error, "direction") &&
            ReadFloat(component, "spread", value, error) && value >= 0.0f &&
            gravity != nullptr &&
            ReadVector3Value(*gravity, vector, error, "gravity") &&
            ReadFloat(component, "startSize", value, error) && value >= 0.0f &&
            ReadFloat(component, "endSize", value, error) && value >= 0.0f &&
            startColor != nullptr &&
            ReadColor4Value(*startColor, color, error, "startColor") &&
            endColor != nullptr &&
            ReadColor4Value(*endColor, color, error, "endColor");
        if (!valid) {
            return false;
        }
        if (component.Find("useAttachedLight") != nullptr &&
            !ReadBool(
                component,
                "useAttachedLight",
                useAttachedLight,
                error)) {
            return false;
        }
        return component.Find("inheritLightColor") == nullptr ||
            ReadBool(
                component,
                "inheritLightColor",
                inheritLightColor,
                error);
    }

    if(type=="CharacterMotor"||type=="PlayerCameraRig"){
        std::string text;if(!ReadString(component,"settingsJson",text,error))return false;
        if(type=="CharacterMotor"){if(const auto* flag=component.Find("graphDriven");flag&&flag->type!=JsonValue::Type::Boolean){error="graphDriven must be a boolean.";return false;}CharacterMotorSettings s;if(!CharacterMotorSettings::FromJson(text,s,error))return false;}
        else {PlayerCameraSettings s;if(!PlayerCameraSettings::FromJson(text,s,error))return false;}
        for(const auto* key:type=="CharacterMotor"?std::vector<const char*>{"referenceId"}:std::vector<const char*>{"targetId","cameraId","visualId"}){const auto* value=component.Find(key);if(!value||value->type!=JsonValue::Type::Number||value->number<0||value->number>9007199254740991.0||std::floor(value->number)!=value->number){error="Character object reference is invalid.";return false;}}
        return true;
    }
    if (type == "UIElement") {
        float kind = 0, font = 0, value = 0, maximum = 0, order = 0;
        Vector3 position{}, size{}; Vector4 color{}, textColor{}; std::string text, event; bool visible = true, interactable = true;
        const auto* p = component.Find("position"); const auto* z = component.Find("size");
        const auto* c = component.Find("color"); const auto* t = component.Find("textColor");
        UITextAppearance appearance;
        UIElementComponent layout;
        if (!ReadUILayout(component, layout, error))
            return false;
        if (const auto* style = component.Find("uiStyle")) {
            UIStyle parsed;
            if (!ReadUIStyle(SharedMaterialJson(*style), parsed, error))
                return false;
        }
        return ReadTextAppearance(component, appearance, error) &&
               ReadFloat(component, "kind", kind, error) && kind >= 0 && kind <= 5 &&
               std::floor(kind) == kind && p != nullptr && z != nullptr && c != nullptr &&
               t != nullptr && ReadVector3Value(*p, position, error, "position") &&
               ReadVector3Value(*z, size, error, "size") && size.x >= -10000 && size.y >= -10000 &&
               (size.x > 0 || layout.anchorMax.x > layout.anchorMin.x) &&
               (size.y > 0 || layout.anchorMax.y > layout.anchorMin.y) && size.x <= 10000 &&
               size.y <= 10000 && ReadVector4Value(*c, color, error, "color") &&
               ReadVector4Value(*t, textColor, error, "textColor") &&
               ReadString(component, "text", text, error) && text.size() <= 8192 &&
               ReadString(component, "clickEvent", event, error) && event.size() <= 128 &&
               ReadFloat(component, "fontSize", font, error) && font >= 8 && font <= 128 &&
               ReadFloat(component, "value", value, error) &&
               ReadFloat(component, "maximum", maximum, error) && maximum > 0 &&
               ReadFloat(component, "order", order, error) && order >= -10000 && order <= 10000 &&
               std::floor(order) == order && ReadBool(component, "visible", visible, error) &&
               ReadBool(component, "interactable", interactable, error);
    }

    if (type == "NativeScript") {
        std::string id, json;
        EngineAPI::ScriptProperties properties;
        if (!ReadString(component, "scriptType", id, error) || id.empty() || id.size() > 128 ||
            !ReadString(component, "propertiesJson", json, error) || !properties.LoadJson(json, error)) { return false; }
        const auto* registered = EngineAPI::ScriptRegistry::Find(id);
        return registered == nullptr || properties.MergeDefaults(registered->defaults, error);
    }

    if(type=="AssetGuide"){std::string guid;if(!ReadString(component,"guideGuid",guid,error))return false;const auto* roles=component.Find("roles");if(!roles||roles->type!=JsonValue::Type::Object||roles->object.size()>32){error="Invalid guide roles.";return false;}for(const auto& [key,value]:roles->object)if(key.empty()||value.type!=JsonValue::Type::String){error="Invalid guide role identity.";return false;}return true;}
    if (type == "VisualScript") {
        std::string scriptPath;
        if (!ReadString(component, "scriptPath", scriptPath, error)) {return false;}
        if(const auto* custom=component.Find("customizationJson")){if(custom->type!=JsonValue::Type::String){error="customizationJson must be a string.";return false;}if(!custom->string.empty()){JsonValue data;if(!JsonParser(custom->string).Parse(data,error))return false;}}
        std::string scriptGuid;if(component.Find("scriptGuid")&&!ReadString(component,"scriptGuid",scriptGuid,error))return false;
        if(const auto* embedded=component.Find("graphJson")){VisualScriptGraph graph;if(embedded->type!=JsonValue::Type::String||!graph.LoadFromJson(embedded->string,error)||graph.GetGraphId()!="main")return SetReadError(error,"graphJson","a valid main graph");const auto issues=VisualScriptAuthoring::Validate(graph,false);if(!issues.empty()){error=issues.front();return false;}}
        if(scriptPath.empty()&&scriptGuid.empty()&&!component.Find("graphJson"))return SetReadError(error,"scriptPath/scriptGuid/graphJson","a script path, GUID or embedded graph");
        if (const JsonValue* points = component.Find("breakpoints")) {
            if (points->type != JsonValue::Type::Array || points->array.size() > 1024) { return SetReadError(error, "breakpoints", "array of at most 1024 node IDs"); }
            std::set<uint64_t> ids;
            for (const auto& point : points->array) {
                uint64_t id = 0;
                if (!ReadIdValue(point, id, error, "breakpoints") || id == 0 || id > 2147483647 || !ids.insert(id).second) {
                    error = "Invalid or duplicate breakpoint node ID."; return false;
                }
            }
        }
        if(const auto* functions=component.Find("functionBreakpoints")) {
            if(functions->type!=JsonValue::Type::Object||functions->object.size()>128){error="Invalid function breakpoint map.";return false;}
            for(const auto& [graph,points]:functions->object) {
                if(graph.empty()||graph=="main"||graph.size()>128||points.type!=JsonValue::Type::Array||points.array.size()>1024){error="Invalid function breakpoint graph/array.";return false;}
                std::set<uint64_t> unique;for(const auto& point:points.array){uint64_t id=0;if(!ReadIdValue(point,id,error,"functionBreakpoints")||id==0||id>=2147483647||!unique.insert(id).second){error="Invalid function breakpoint ID.";return false;}}
            }
        }
        if(component.Find("parametersJson")){std::string json;VisualScriptParameterState state;
            if(!ReadString(component,"parametersJson",json,error)||!VisualScriptParameters::Deserialize(json,state,error))return false;
        }
        if (const JsonValue* refs = component.Find("objectReferences")) {
            if (refs->type != JsonValue::Type::Array) { return SetReadError(error, "objectReferences", "array"); }
            std::set<std::string> names;
            for (const auto& ref : refs->array) {
                std::string name;
                GameObject::Id id = 0;
                const JsonValue* value = ref.Find("id");
                if (!ReadString(ref, "name", name, error) || name.empty() || !names.insert(name).second ||
                    value == nullptr || !ReadIdValue(*value, id, error, "id")) { return false; }
            }
        }
        return true;
    }

    if (type == "Rigidbody") {
        std::string bodyType;
        float mass = 0.0f;
        float drag = 0.0f;
        float restitution = 0.0f;
        float friction = 0.0f;
        bool useGravity = true;
        Vector3 velocity{};
        Vector3 acceleration{};
        const JsonValue* velocityValue = component.Find("velocity");
        const JsonValue* accelerationValue = component.Find("acceleration");
        return ReadString(component, "bodyType", bodyType, error) &&
            (bodyType == "Static" || bodyType == "Dynamic" ||
                bodyType == "Kinematic") &&
            ReadFloat(component, "mass", mass, error) && mass > 0.0f &&
            velocityValue != nullptr &&
            ReadVector3Value(
                *velocityValue, velocity, error, "velocity") &&
            accelerationValue != nullptr &&
            ReadVector3Value(
                *accelerationValue, acceleration, error, "acceleration") &&
            ReadBool(component, "useGravity", useGravity, error) &&
            ReadFloat(component, "drag", drag, error) && drag >= 0.0f &&
            ReadFloat(component, "restitution", restitution, error) &&
            restitution >= 0.0f && restitution <= 1.0f &&
            ReadFloat(component, "friction", friction, error) &&
            friction >= 0.0f && friction <= 1.0f;
    }

    if (type == "Collider") {
        int renderOrder = 0;
        BlendMode blendMode = BlendMode::Normal;
        std::string colliderType;
        Vector3 center{};
        Vector3 halfExtents{};
        float radius = 0.0f;
        bool trigger = false;
        bool debugDraw = true;
        const JsonValue* centerValue = component.Find("center");
        const JsonValue* halfExtentsValue = component.Find("halfExtents");
        return ReadInt(component, "renderOrder", renderOrder, error) &&
               ReadRendererBlendMode(component, blendMode, error) &&
               ReadString(component, "colliderType", colliderType, error) &&
               (colliderType == "Sphere" || colliderType == "AABB" || colliderType == "OBB" ||
                colliderType == "Mesh" || colliderType == "Capsule") &&
               (!component.Find("height") ||
                [&]() {
                    float height = 0;
                    return ReadFloat(component, "height", height, error) && height > 0;
                }()) &&
               (colliderType != "Mesh" ||
                [&]() {
                    std::vector<ColliderComponent::Triangle> triangles;
                    return ReadColliderMesh(component, triangles, error);
                }()) &&
               centerValue != nullptr && ReadVector3Value(*centerValue, center, error, "center") &&
               ReadFloat(component, "radius", radius, error) && radius > 0.0f &&
               halfExtentsValue != nullptr &&
               ReadVector3Value(*halfExtentsValue, halfExtents, error, "halfExtents") &&
               halfExtents.x > 0.0f && halfExtents.y > 0.0f && halfExtents.z > 0.0f &&
               ReadBool(component, "trigger", trigger, error) &&
               ReadBool(component, "debugDraw", debugDraw, error);
    }

    if (type == "Light") {
        std::string lightType;
        bool lightEnabled = false;
        Color4 color{};
        float value = 0.0f;
        const JsonValue* colorValue = component.Find("color");
        if (!ReadString(component, "lightType", lightType, error) ||
            (lightType != "Directional" && lightType != "Point" &&
             lightType != "Spot") ||
            !ReadBool(component, "lightEnabled", lightEnabled, error) ||
            colorValue == nullptr ||
            !ReadColor4Value(*colorValue, color, error, "color") ||
            !ReadFloat(component, "intensity", value, error) ||
            !ReadFloat(component, "radius", value, error) ||
            !ReadFloat(component, "decay", value, error)) {
            return false;
        }
        if (lightType == "Spot") {
            float innerAngle = 0.0f;
            float outerAngle = 0.0f;
            return ReadFloat(component, "innerAngle", innerAngle, error) &&
                ReadFloat(component, "outerAngle", outerAngle, error) &&
                innerAngle > 0.0f && outerAngle >= innerAngle;
        }
        return true;
    }

    if (type == "Camera") {
        if (component.Find("renderFeaturesJson")) {
            std::string text;
            if (!ReadString(component, "renderFeaturesJson", text, error) ||
                !Rendering::RenderPipeline::ValidateSettings(text, error, true))
                return false;
        }
        bool valueBool = false;
        float valueFloat = 0.0f;
        Vector3 target{};
        const JsonValue* targetValue = component.Find("target");
        return ReadBool(component, "inputEnabled", valueBool, error) &&
            targetValue != nullptr &&
            ReadVector3Value(*targetValue, target, error, "target") &&
            ReadFloat(component, "yaw", valueFloat, error) &&
            ReadFloat(component, "pitch", valueFloat, error) &&
            ReadFloat(component, "distance", valueFloat, error) &&
            ReadBool(component, "orthographic", valueBool, error) &&
            ReadFloat(component, "fovY", valueFloat, error) &&
            ReadFloat(component, "nearClip", valueFloat, error) &&
            ReadFloat(component, "farClip", valueFloat, error);
    }

    // 未知Componentは将来バージョンとの互換性のため、読み込み時に警告して飛ばす。
    return true;
}

bool ValidateDocument(const JsonValue& root, std::string& error) {
    if (root.type != JsonValue::Type::Object) {
        error = "Scene JSON root must be an object.";
        return false;
    }
    bool hierarchyDrawOrder = true;
    if (!ReadHierarchyDrawOrder(root, hierarchyDrawOrder, error))
        return false;
    UICanvasSettings canvas;
    if (!ReadUICanvas(root, canvas, error))
        return false;
    int version = 0;
    std::string format;
    std::string sceneName;
    if (!ReadString(root, "format", format, error) ||
        format != "CG2Scene" ||
        !ReadInt(root, "version", version, error) ||
        (version != 1 && version != kSceneFormatVersion)) {
        error = "Unsupported Scene JSON format or version.";
        return false;
    }
    if (!ReadString(root, "name", sceneName, error)) {
        return false;
    }
    const JsonValue* gameObjects = root.Find("gameObjects");
    const JsonValue* lighting = root.Find("lighting");
    if (gameObjects == nullptr || gameObjects->type != JsonValue::Type::Array) {
        return SetReadError(error, "gameObjects", "an array");
    }
    if (lighting == nullptr || lighting->type != JsonValue::Type::Object) {
        return SetReadError(error, "lighting", "an object");
    }
    if (const JsonValue* lightingMode = lighting->Find("mode")) {
        LightingMode parsedMode = LightingMode::Current;
        if (lightingMode->type != JsonValue::Type::String ||
            !ParseLightingMode(lightingMode->string, parsedMode)) {
            error =
                "lighting.mode must be Lambert, HalfLambert, Current, or PBR.";
            return false;
        }
    }
    float lightingValue = 0.0f;
    if (!ReadFloat(*lighting, "specularStrength", lightingValue, error) ||
        !ReadFloat(*lighting, "specularShininess", lightingValue, error)) {
        return false;
    }
    if (lighting->Find("environmentEnabled") != nullptr) {
        bool environmentEnabled = false;
        if (!ReadBool(
                *lighting, "environmentEnabled", environmentEnabled, error)) {
            return false;
        }
    }
    if (lighting->Find("environmentIntensity") != nullptr &&
        !ReadFloat(
            *lighting, "environmentIntensity", lightingValue, error)) {
        return false;
    }
    if (lighting->Find("environmentRotation") != nullptr &&
        !ReadFloat(
            *lighting, "environmentRotation", lightingValue, error)) {
        return false;
    }
    if (lighting->Find("environmentTextureGuid") != nullptr) {
        std::string environmentTextureGuid;
        if (!ReadString(
                *lighting,
                "environmentTextureGuid",
                environmentTextureGuid,
                error)) {
            return false;
        }
    }
    if (const JsonValue* toneMapping =
        lighting->Find("toneMapping")) {
        ToneMappingMode parsedToneMapping = ToneMappingMode::ACES;
        if (toneMapping->type != JsonValue::Type::String ||
            !ParseToneMappingMode(
                toneMapping->string, parsedToneMapping)) {
            error =
                "lighting.toneMapping must be None, Reinhard, or ACES.";
            return false;
        }
    }
    if (lighting->Find("exposure") != nullptr &&
        !ReadFloat(*lighting, "exposure", lightingValue, error)) {
        return false;
    }
    if (const JsonValue* antiAliasing =
        lighting->Find("antiAliasing")) {
        AntiAliasingMode parsedMode = AntiAliasingMode::FXAA;
        if (antiAliasing->type != JsonValue::Type::String ||
            !ParseAntiAliasingMode(antiAliasing->string, parsedMode)) {
            error = "lighting.antiAliasing must be None, FXAA, TAA, or MAA.";
            return false;
        }
    }
    bool postEnabled = false;
    if (lighting->Find("ssaoEnabled") != nullptr &&
        !ReadBool(*lighting, "ssaoEnabled", postEnabled, error)) {
        return false;
    }
    if (lighting->Find("bloomEnabled") != nullptr &&
        !ReadBool(*lighting, "bloomEnabled", postEnabled, error)) {
        return false;
    }
    if (lighting->Find("ssaoStrength") != nullptr &&
        !ReadFloat(*lighting, "ssaoStrength", lightingValue, error)) {
        return false;
    }
    if (lighting->Find("bloomIntensity") != nullptr &&
        !ReadFloat(*lighting, "bloomIntensity", lightingValue, error)) {
        return false;
    }
    if (lighting->Find("bloomThreshold") != nullptr &&
        !ReadFloat(*lighting, "bloomThreshold", lightingValue, error)) {
        return false;
    }

    std::unordered_set<GameObject::Id> ids;
    std::unordered_set<std::string> authoringIds;
    std::unordered_map<GameObject::Id, GameObject::Id> parents;
    size_t cameraCount = 0;
    for (const JsonValue& object : gameObjects->array) {
        if (object.type != JsonValue::Type::Object) {
            return SetReadError(error, "gameObjects[]", "an object");
        }
        const JsonValue* idValue = object.Find("id");
        const JsonValue* parentValue = object.Find("parentId");
        const JsonValue* transformValue = object.Find("transform");
        const JsonValue* components = object.Find("components");
        GameObject::Id id = 0;
        std::string name;
        bool active = false;
        TransformData transform{};
        if (idValue == nullptr || !ReadIdValue(*idValue, id, error, "id") ||
            !ReadString(object, "name", name, error) ||
            !ReadBool(object, "active", active, error) ||
            transformValue == nullptr ||
            !ReadTransform(*transformValue, transform, error) ||
            components == nullptr || components->type != JsonValue::Type::Array) {
            if (error.empty()) {
                error = "GameObject contains invalid fields.";
            }
            return false;
        }
        if (const auto* identity = object.Find("authoringId");
            identity &&
            (identity->type != JsonValue::Type::String || identity->string.empty() ||
             identity->string.size() > 128 || !authoringIds.insert(identity->string).second))
            return SetReadError(error, "authoringId", "a nonempty string of at most 128 bytes");
        if(object.Find("prefabObjectId")){std::string sourceId;if(!ReadString(object,"prefabObjectId",sourceId,error)||sourceId.empty()||sourceId.size()>128)return SetReadError(error,"prefabObjectId","a nonempty string of at most 128 bytes");}
        std::string tag;
        float layer = 0.0f;
        if ((object.Find("tag") != nullptr && !ReadString(object, "tag", tag, error)) ||
            (object.Find("layer") != nullptr && (!ReadFloat(object, "layer", layer, error) || layer < 0 || layer > 31 || std::floor(layer) != layer))) {
            return SetReadError(error, "tag/layer", "a string tag and integer layer 0..31");
        }
        if (!ids.insert(id).second) {
            error = "Duplicate GameObject ID: " + std::to_string(id);
            return false;
        }
        if (parentValue == nullptr) {
            return SetReadError(error, "parentId", "null or an ID");
        }
        if (parentValue->type == JsonValue::Type::Null) {
            parents[id] = 0;
        } else {
            GameObject::Id parentId = 0;
            if (!ReadIdValue(*parentValue, parentId, error, "parentId")) {
                return false;
            }
            parents[id] = parentId;
        }
        if(const auto* order=object.Find("siblingOrder"))if(order->type!=JsonValue::Type::Number||order->number<0||order->number>10000||std::floor(order->number)!=order->number)return SetReadError(error,"siblingOrder","an integer 0..10000");
        std::set<std::string> componentIds;
        for (const JsonValue& component : components->array) {
            if(const auto* cid=component.Find("prefabComponentId"))if(!componentIds.insert(cid->string).second)return SetReadError(error,"prefabComponentId","unique component IDs within an object");
            if (!ValidateComponent(component, error)) {
                return false;
            }
            std::string type;
            if (ReadString(component, "type", type, error) && type == "Camera") {
                ++cameraCount;
            }
        }
    }
    if (cameraCount > 1) {
        error = "Only one Camera component is currently supported.";
        return false;
    }
    for (const auto& [id, parentId] : parents) {
        if (parentId != 0 && ids.find(parentId) == ids.end()) {
            error = "Parent ID does not exist: " + std::to_string(parentId);
            return false;
        }
        std::unordered_set<GameObject::Id> chain;
        GameObject::Id current = id;
        while (current != 0) {
            if (!chain.insert(current).second) {
                error = "Hierarchy cycle detected at ID " + std::to_string(current);
                return false;
            }
            current = parents[current];
        }
    }
    return true;
}

void AppendWarning(std::string& warnings, const std::string& warning) {
    if (!warnings.empty()) {
        warnings += '\n';
    }
    warnings += "Warning: " + warning;
}

AssetGuid ResolveAssetGuid(
    const JsonValue& source,
    const char* guidKey,
    const char* legacyPathKey,
    AssetType type,
    AssetManager* assetManager,
    std::string& warnings) {
    const JsonValue* guidValue = source.Find(guidKey);
    const JsonValue* pathValue = source.Find(legacyPathKey);
    if (guidValue != nullptr) {
        return guidValue->string;
    }
    if (pathValue == nullptr || pathValue->string.empty()) {
        return {};
    }
    if (assetManager == nullptr) {
        AppendWarning(warnings, "AssetManager is not available.");
        return {};
    }

    // version 1のパス参照をImportし、対応する.metaとGUIDを作る。
    std::string importError;
    const AssetGuid guid = type == AssetType::Model
        ? assetManager->ImportModel(pathValue->string, &importError)
        : assetManager->ImportTexture(pathValue->string, &importError);
    if (guid.empty()) {
        AppendWarning(warnings, importError);
    }
    return guid;
}

struct LoadedTextureAsset {
    int textureHandle = -1;
    AssetGuid guid;
};

LoadedTextureAsset LoadTextureOrDefault(
    const JsonValue& source,
    const char* guidKey,
    const char* legacyPathKey,
    AssetManager* assetManager,
    int defaultTextureHandle,
    const AssetGuid& defaultTextureGuid,
    std::string& warnings) {
    const AssetGuid guid = ResolveAssetGuid(
        source, guidKey, legacyPathKey,
        AssetType::Texture, assetManager, warnings);
    if (guid.empty() || assetManager == nullptr) {
        return { defaultTextureHandle, defaultTextureGuid };
    }

    std::string loadError;
    const int textureHandle = assetManager->LoadTexture(guid, &loadError);
    if (textureHandle < 0) {
        AppendWarning(warnings, loadError);
        return { defaultTextureHandle, defaultTextureGuid };
    }
    return { textureHandle, guid };
}

struct CameraRestoreState {
    bool valid = false;
    GameObject::Id ownerId = 0;
    Vector3 target{};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float distance = 8.0f;
    bool orthographic = false;
    float fovY = 0.45f;
    float nearClip = 0.1f;
    float farClip = 1000.0f;
};

bool AddComponentFromJson(
    const JsonValue& source,
    GameObject& owner,
    AssetManager* assetManager,
    Graphics* graphics,
    InputManager* inputManager,
    int defaultTextureHandle,
    const AssetGuid& defaultTextureGuid,
    CameraRestoreState& cameraState,
    std::string& warnings,
    std::string& error) {
    std::string type;
    bool enabled = true;
    if (!ReadString(source, "type", type, error) ||
        !ReadBool(source, "enabled", enabled, error)) {
        return false;
    }

    if (type == "ModelRenderer") {
        int renderOrder = 0;
        BlendMode blendMode = BlendMode::Normal;
        Vector4 color{};
        UVTransform uv{};
        bool lighting = true;
        bool frustumCulling = true;
        bool skySphere = false;
        const JsonValue* colorValue = source.Find("color");
        const JsonValue* uvValue = source.Find("uvTransform");
        ReadInt(source, "renderOrder", renderOrder, error);
        ReadRendererBlendMode(source, blendMode, error);
        ReadVector4Value(*colorValue, color, error, "color");
        ReadUVTransform(*uvValue, uv, error);
        ReadBool(source, "lighting", lighting, error);
        if (source.Find("frustumCulling") != nullptr) {
            ReadBool(
                source,
                "frustumCulling",
                frustumCulling,
                error);
        }
        ReadBool(source, "skySphere", skySphere, error);

        const AssetGuid modelGuid = ResolveAssetGuid(
            source, "modelGuid", "modelPath",
            AssetType::Model, assetManager, warnings);
        if (assetManager == nullptr || modelGuid.empty()) {
            AppendWarning(warnings, "Model GUID is empty or unresolved.");
            return true;
        }
        std::string modelError;
        std::shared_ptr<Model> model = assetManager->LoadModel(
            modelGuid, skySphere, &modelError);
        if (model == nullptr) {
            AppendWarning(warnings, modelError);
            return true;
        }
        const LoadedTextureAsset texture = LoadTextureOrDefault(
            source,
            "fallbackTextureGuid",
            "fallbackTexturePath",
            assetManager,
            defaultTextureHandle,
            defaultTextureGuid,
            warnings);
        auto* component = owner.AddComponent<ModelRendererComponent>(
            std::move(model),
            texture.textureHandle,
            modelGuid,
            texture.guid);
        component->SetUVTransform(uv);
        if (const JsonValue* overrides =
            source.Find("materialTextureOverrides")) {
            for (const JsonValue& overrideValue : overrides->array) {
                int savedMaterialIndex = -1;
                std::string materialName;
                AssetGuid textureGuid;
                ReadInt(
                    overrideValue,
                    "materialIndex",
                    savedMaterialIndex,
                    error);
                ReadString(
                    overrideValue,
                    "materialName",
                    materialName,
                    error);
                ReadString(
                    overrideValue,
                    "textureGuid",
                    textureGuid,
                    error);

                // まずMaterial名で探し、名前が見つからない場合だけ保存時Indexを使う。
                // MTL内のnewmtl順が入れ替わっても、同じ名前なら正しいSlotへ復元できる。
                int materialIndex = component->GetModel()->FindMaterialIndex(
                    materialName);
                if (materialIndex < 0 && savedMaterialIndex >= 0 &&
                    static_cast<uint32_t>(savedMaterialIndex) <
                    component->GetModel()->GetMaterialCount()) {
                    materialIndex = savedMaterialIndex;
                }
                if (materialIndex < 0) {
                    AppendWarning(
                        warnings,
                        "Material texture slot could not be found: " +
                        materialName);
                    continue;
                }

                std::string textureError;
                const int textureHandle =
                    assetManager->LoadTexture(textureGuid, &textureError);
                if (textureHandle < 0) {
                    AppendWarning(warnings, textureError);
                    continue;
                }
                component->SetMaterialTextureAsset(
                    static_cast<uint32_t>(materialIndex),
                    textureHandle,
                    textureGuid);
            }
        }
        if (const JsonValue* overrides =
            source.Find("materialNormalTextureOverrides")) {
            for (const JsonValue& overrideValue : overrides->array) {
                int savedMaterialIndex = -1;
                std::string materialName;
                AssetGuid textureGuid;
                ReadInt(
                    overrideValue,
                    "materialIndex",
                    savedMaterialIndex,
                    error);
                ReadString(
                    overrideValue,
                    "materialName",
                    materialName,
                    error);
                ReadString(
                    overrideValue,
                    "textureGuid",
                    textureGuid,
                    error);

                int materialIndex = component->GetModel()->FindMaterialIndex(
                    materialName);
                if (materialIndex < 0 && savedMaterialIndex >= 0 &&
                    static_cast<uint32_t>(savedMaterialIndex) <
                    component->GetModel()->GetMaterialCount()) {
                    materialIndex = savedMaterialIndex;
                }
                if (materialIndex < 0) {
                    AppendWarning(
                        warnings,
                        "Material normal map slot could not be found: " +
                        materialName);
                    continue;
                }

                std::string textureError;
                const int textureHandle =
                    assetManager->LoadLinearTexture(textureGuid, &textureError);
                if (textureHandle < 0) {
                    AppendWarning(warnings, textureError);
                    continue;
                }
                component->SetMaterialNormalTextureAsset(
                    static_cast<uint32_t>(materialIndex),
                    textureHandle,
                    textureGuid);
            }
        }
        if (const JsonValue* overrides =
            source.Find("materialPbrOverrides")) {
            for (const JsonValue& overrideValue : overrides->array) {
                int savedMaterialIndex = -1;
                std::string materialName;
                float metallic = 0.0f;
                float roughness = 0.5f;
                ReadInt(
                    overrideValue,
                    "materialIndex",
                    savedMaterialIndex,
                    error);
                ReadString(
                    overrideValue,
                    "materialName",
                    materialName,
                    error);
                ReadFloat(
                    overrideValue, "metallic", metallic, error);
                ReadFloat(
                    overrideValue, "roughness", roughness, error);

                int materialIndex = component->GetModel()->FindMaterialIndex(
                    materialName);
                if (materialIndex < 0 && savedMaterialIndex >= 0 &&
                    static_cast<uint32_t>(savedMaterialIndex) <
                    component->GetModel()->GetMaterialCount()) {
                    materialIndex = savedMaterialIndex;
                }
                if (materialIndex < 0) {
                    AppendWarning(
                        warnings,
                        "Material PBR slot could not be found: " +
                        materialName);
                    continue;
                }
                const uint32_t resolvedIndex =
                    static_cast<uint32_t>(materialIndex);
                component->SetMaterialPbrOverridden(resolvedIndex, true);
                component->SetMaterialMetallic(resolvedIndex, metallic);
                component->SetMaterialRoughness(resolvedIndex, roughness);
            }
        }
        if (const JsonValue* uvOverrides =
            source.Find("materialUvOverrides")) {
            for (const JsonValue& overrideValue : uvOverrides->array) {
                int savedMaterialIndex = -1;
                std::string materialName;
                UVTransform materialUV{};
                ReadInt(
                    overrideValue,
                    "materialIndex",
                    savedMaterialIndex,
                    error);
                ReadString(
                    overrideValue,
                    "materialName",
                    materialName,
                    error);
                const JsonValue* materialUVValue =
                    overrideValue.Find("uvTransform");
                ReadUVTransform(*materialUVValue, materialUV, error);

                // Textureと同じルールでSlotを解決し、対応するMaterialだけへUVを戻す。
                int materialIndex = component->GetModel()->FindMaterialIndex(
                    materialName);
                if (materialIndex < 0 && savedMaterialIndex >= 0 &&
                    static_cast<uint32_t>(savedMaterialIndex) <
                    component->GetModel()->GetMaterialCount()) {
                    materialIndex = savedMaterialIndex;
                }
                if (materialIndex < 0) {
                    AppendWarning(
                        warnings,
                        "Material UV slot could not be found: " +
                        materialName);
                    continue;
                }

                component->SetMaterialUVTransformOverridden(
                    static_cast<uint32_t>(materialIndex), true);
                component->SetMaterialUVTransform(
                    static_cast<uint32_t>(materialIndex), materialUV);
            }
        }
        if (const JsonValue* shaderMaterials =
            source.Find("shaderMaterials");
            shaderMaterials != nullptr &&
            shaderMaterials->type == JsonValue::Type::Array &&
            graphics != nullptr) {
            for (const JsonValue& savedMaterial : shaderMaterials->array) {
                int savedMaterialIndex = -1;
                std::string materialName;
                std::string shaderName;
                if (!ReadInt(
                        savedMaterial,
                        "materialIndex",
                        savedMaterialIndex,
                        error) ||
                    !ReadString(
                        savedMaterial,
                        "materialName",
                        materialName,
                        error) ||
                    !ReadString(
                        savedMaterial,
                        "shader",
                        shaderName,
                        error)) {
                    AppendWarning(
                        warnings,
                        "Shader Material entry is invalid.");
                    error.clear();
                    continue;
                }
                int materialIndex =
                    component->GetModel()->FindMaterialIndex(materialName);
                if (materialIndex < 0 &&
                    savedMaterialIndex >= 0 &&
                    static_cast<uint32_t>(savedMaterialIndex) <
                        component->GetModel()->GetMaterialCount()) {
                    materialIndex = savedMaterialIndex;
                }
                std::shared_ptr<Material> shaderMaterial =
                    graphics->CreateMaterial(shaderName);
                if (const auto* binding = savedMaterial.Find("binding")) {
                    const auto* guid = binding->Find("assetGuid");
                    if (guid && guid->type == JsonValue::Type::String && !guid->string.empty() &&
                        assetManager) {
                        std::string issue;
                        shaderMaterial = assetManager->LoadMaterial(guid->string, &issue);
                        if (!issue.empty())
                            AppendWarning(warnings, issue);
                        if (shaderMaterial &&
                            !shaderMaterial->RestoreBinding(SharedMaterialJson(*binding), issue)) {
                            AppendWarning(warnings, issue);
                            continue;
                        }
                    }
                }
                if (materialIndex < 0 || shaderMaterial == nullptr) {
                    AppendWarning(
                        warnings,
                        "Shader Material could not be restored: " +
                            shaderName);
                    continue;
                }
                const JsonValue* parameters =
                    savedMaterial.Find("parameters");
                if (parameters != nullptr &&
                    parameters->type == JsonValue::Type::Array) {
                    for (const JsonValue& savedParameter :
                        parameters->array) {
                        std::string parameterName;
                        int parameterType = 0;
                        int integer = 0;
                        const JsonValue* values =
                            savedParameter.Find("values");
                        if (!ReadString(
                                savedParameter,
                                "name",
                                parameterName,
                                error) ||
                            !ReadInt(
                                savedParameter,
                                "type",
                                parameterType,
                                error) ||
                            !ReadInt(
                                savedParameter,
                                "integer",
                                integer,
                                error) ||
                            values == nullptr ||
                            values->type != JsonValue::Type::Array ||
                            values->array.size() != 4) {
                            error.clear();
                            continue;
                        }
                        float value[4]{};
                        bool valuesValid = true;
                        for (size_t index = 0; index < 4; ++index) {
                            if (values->array[index].type !=
                                JsonValue::Type::Number) {
                                valuesValid = false;
                                break;
                            }
                            value[index] = static_cast<float>(
                                values->array[index].number);
                        }
                        if (!valuesValid) {
                            continue;
                        }
                        if (const auto* id = savedParameter.Find("id");
                            id && id->type == JsonValue::Type::String && !id->string.empty()) {
                            bool found = false;
                            for (const auto& definition : shaderMaterial->GetParameterDefinitions())
                                if (definition.id == id->string) {
                                    parameterName = definition.name;
                                    found = true;
                                    break;
                                }
                            if (!found)
                                continue;
                        } else if (!shaderMaterial->GetParameter(parameterName)) {
                            for (const auto& definition : shaderMaterial->GetParameterDefinitions())
                                if (std::find(definition.aliases.begin(), definition.aliases.end(),
                                              parameterName) != definition.aliases.end()) {
                                    parameterName = definition.name;
                                    break;
                                }
                        }
                        switch (static_cast<ShaderParameterType>(
                            parameterType)) {
                        case ShaderParameterType::Float:
                            shaderMaterial->SetFloat(
                                parameterName, value[0]);
                            break;
                        case ShaderParameterType::Float2:
                            shaderMaterial->SetFloat2(
                                parameterName, value[0], value[1]);
                            break;
                        case ShaderParameterType::Float3:
                            shaderMaterial->SetFloat3(
                                parameterName,
                                value[0],
                                value[1],
                                value[2]);
                            break;
                        case ShaderParameterType::Float4:
                            shaderMaterial->SetFloat4(
                                parameterName,
                                value[0],
                                value[1],
                                value[2],
                                value[3]);
                            break;
                        case ShaderParameterType::Int:
                            shaderMaterial->SetInt(
                                parameterName, integer);
                            break;
                        case ShaderParameterType::Bool:
                            shaderMaterial->SetBool(
                                parameterName, integer != 0);
                            break;
                        }
                    }
                }
                if (const auto* textures = savedMaterial.Find("textures");
                    textures && textures->type == JsonValue::Type::Array)
                    for (const auto& savedTexture : textures->array) {
                        const auto* id = savedTexture.Find("id");
                        const auto* guid = savedTexture.Find("guid");
                        const auto* srgb = savedTexture.Find("srgb");
                        if (id && id->type == JsonValue::Type::String && guid &&
                            guid->type == JsonValue::Type::String && srgb &&
                            srgb->type == JsonValue::Type::Boolean)
                            shaderMaterial->SetTexture(id->string, guid->string, srgb->boolean);
                    }
                component->SetShaderMaterial(
                    static_cast<uint32_t>(materialIndex),
                    std::move(shaderMaterial));
            }
        }
        component->SetRenderOrder(renderOrder);
        component->SetBlendMode(blendMode);
        component->SetColor(color);
        component->SetUVTransform(uv);
        component->SetLightingEnabled(lighting);
        component->SetFrustumCullingEnabled(frustumCulling);
        if (const JsonValue* lods = source.Find("lods");
            lods != nullptr && lods->type == JsonValue::Type::Array && assetManager != nullptr) {
            std::vector<ModelRendererComponent::LodLevel> levels;
            for (const JsonValue& value : lods->array) {
                const JsonValue* guid = value.Find("modelGuid");
                const JsonValue* distance = value.Find("distance");
                if (guid == nullptr || guid->type != JsonValue::Type::String ||
                    distance == nullptr || distance->type != JsonValue::Type::Number ||
                    !std::isfinite(distance->number) || distance->number < 0) {
                    AppendWarning(warnings, "A LOD entry is invalid and was skipped.");
                    continue;
                }
                auto lodModel = assetManager->LoadModel(guid->string);
                if (lodModel == nullptr) {
                    AppendWarning(warnings, "LOD model could not be loaded: " + guid->string);
                    continue;
                }
                levels.push_back({guid->string, std::move(lodModel), static_cast<float>(distance->number)});
            }
            component->SetLodLevels(std::move(levels));
        }
        AnimationInitialSettings animationSettings;
        if (source.Find("animationSettings")) {
            std::string text;
            if (!ReadString(source, "animationSettings", text, error) ||
                !AnimationInitialSettings::FromJson(text, animationSettings, error))
                return false;
        } else {
            if (source.Find("animationName"))
                ReadString(source, "animationName", animationSettings.clip, error);
            if (source.Find("animationLoop"))
                ReadBool(source, "animationLoop", animationSettings.loop, error);
            if (source.Find("animationSpeed"))
                ReadFloat(source, "animationSpeed", animationSettings.speed, error);
            if (source.Find("animationPlayOnStart"))
                ReadBool(source, "animationPlayOnStart", animationSettings.autoPlay, error);
            animationSettings.speed = (std::clamp)(animationSettings.speed, 0.f, 100.f);
            if (!animationSettings.clip.empty() &&
                component->GetModel()->FindAnimationIndex(animationSettings.clip) < 0) {
                AppendWarning(warnings, "Initial animation is missing: " + animationSettings.clip);
                animationSettings.clip.clear();
            }
        }
        if (!component->SetAnimationInitialSettings(animationSettings, error))
            return false;
        component->SetEnabled(enabled);
        return true;
    }

    if (type == "SpriteRenderer") {
        int renderOrder = 0;
        BlendMode blendMode = BlendMode::Normal;
        Vector4 color{};
        UVTransform uv{};
        const JsonValue* colorValue = source.Find("color");
        const JsonValue* uvValue = source.Find("uvTransform");
        ReadInt(source, "renderOrder", renderOrder, error);
        ReadRendererBlendMode(source, blendMode, error);
        ReadVector4Value(*colorValue, color, error, "color");
        ReadUVTransform(*uvValue, uv, error);
        const LoadedTextureAsset texture = LoadTextureOrDefault(
            source,
            "textureGuid",
            "texturePath",
            assetManager,
            defaultTextureHandle,
            defaultTextureGuid,
            warnings);
        auto* component = owner.AddComponent<SpriteRendererComponent>(
            graphics != nullptr ? graphics->GetSprite() : nullptr,
            texture.textureHandle,
            texture.guid);
        component->SetRenderOrder(renderOrder);
        component->SetBlendMode(blendMode);
        component->SetColor(color);
        component->SetUVTransform(uv);
        component->SetEnabled(enabled);
        return true;
    }

    if (type == "PrimitiveRenderer") {
        int renderOrder = 0;
        BlendMode blendMode = BlendMode::Normal;
        Vector4 color{};
        UVTransform uv{};
        std::string primitiveType;
        const JsonValue* colorValue = source.Find("color");
        const JsonValue* uvValue = source.Find("uvTransform");
        const JsonValue* verticesValue = source.Find("triangleVertices");
        ReadInt(source, "renderOrder", renderOrder, error);
        ReadRendererBlendMode(source, blendMode, error);
        ReadVector4Value(*colorValue, color, error, "color");
        ReadUVTransform(*uvValue, uv, error);
        ReadString(source, "primitiveType", primitiveType, error);
        const LoadedTextureAsset texture = LoadTextureOrDefault(
            source,
            "textureGuid",
            "texturePath",
            assetManager,
            defaultTextureHandle,
            defaultTextureGuid,
            warnings);
        auto* component = owner.AddComponent<PrimitiveRendererComponent>(
            graphics != nullptr ? graphics->GetPrimitiveDrawer() : nullptr,
            primitiveType == "Triangle"
            ? PrimitiveRendererComponent::PrimitiveType::Triangle
            : PrimitiveRendererComponent::PrimitiveType::Sphere,
            texture.textureHandle,
            texture.guid);
        component->SetRenderOrder(renderOrder);
        component->SetBlendMode(blendMode);
        component->SetColor(color);
        component->SetUVTransform(uv);

        PrimitiveRendererComponent::TriangleVertices vertices{};
        for (size_t index = 0; index < vertices.size(); ++index) {
            const JsonValue& vertex = verticesValue->array[index];
            ReadVector4Value(
                *vertex.Find("position"), vertices[index].position,
                error, "vertex.position");
            ReadVector2Value(
                *vertex.Find("uv"), vertices[index].texcoord,
                error, "vertex.uv");
            ReadVector3Value(
                *vertex.Find("normal"), vertices[index].normal,
                error, "vertex.normal");
        }
        component->SetTriangleVertices(vertices);
        bool lightingEnabled = true;
        if (source.Find("lightingEnabled")) ReadBool(source,"lightingEnabled",lightingEnabled,error);
        component->SetLightingEnabled(lightingEnabled);
        component->SetEnabled(enabled);
        return true;
    }

    if (type == "ParticleEmitter") {
        int renderOrder = RendererComponent::kTransparentRenderOrder;
        int maxParticles = 1000;
        int burstCount = 0;
        BlendMode blendMode = BlendMode::Add;
        bool playOnAwake = true;
        bool useAttachedLight = false;
        bool inheritLightColor = true;
        float emissionRate = 100.0f;
        float lifetimeMin = 1.0f;
        float lifetimeMax = 2.0f;
        float speedMin = 1.0f;
        float speedMax = 3.0f;
        float spread = 0.5f;
        float startSize = 0.5f;
        float endSize = 0.0f;
        Vector3 direction{};
        Vector3 gravity{};
        Color4 startColor{};
        Color4 endColor{};
        ReadInt(source, "renderOrder", renderOrder, error);
        ReadRendererBlendMode(source, blendMode, error);
        ReadInt(source, "maxParticles", maxParticles, error);
        ReadInt(source, "burstCount", burstCount, error);
        ReadBool(source, "playOnAwake", playOnAwake, error);
        if (source.Find("useAttachedLight") != nullptr) {
            ReadBool(
                source,
                "useAttachedLight",
                useAttachedLight,
                error);
        }
        if (source.Find("inheritLightColor") != nullptr) {
            ReadBool(
                source,
                "inheritLightColor",
                inheritLightColor,
                error);
        }
        ReadFloat(source, "emissionRate", emissionRate, error);
        ReadFloat(source, "lifetimeMin", lifetimeMin, error);
        ReadFloat(source, "lifetimeMax", lifetimeMax, error);
        ReadFloat(source, "speedMin", speedMin, error);
        ReadFloat(source, "speedMax", speedMax, error);
        ReadVector3Value(*source.Find("direction"), direction, error, "direction");
        ReadFloat(source, "spread", spread, error);
        ReadVector3Value(*source.Find("gravity"), gravity, error, "gravity");
        ReadFloat(source, "startSize", startSize, error);
        ReadFloat(source, "endSize", endSize, error);
        ReadColor4Value(
            *source.Find("startColor"), startColor, error, "startColor");
        ReadColor4Value(*source.Find("endColor"), endColor, error, "endColor");
        const LoadedTextureAsset texture = LoadTextureOrDefault(
            source,
            "textureGuid",
            "texturePath",
            assetManager,
            defaultTextureHandle,
            defaultTextureGuid,
            warnings);
        auto* component = owner.AddComponent<ParticleEmitterComponent>(
            graphics != nullptr ? graphics->GetParticleDrawer() : nullptr,
            texture.textureHandle,
            texture.guid);
        component->SetRenderOrder(renderOrder);
        component->SetBlendMode(blendMode);
        component->SetMaxParticles(static_cast<uint32_t>(maxParticles));
        component->SetEmissionRate(emissionRate);
        component->SetBurstCount(static_cast<uint32_t>(burstCount));
        component->SetPlayOnAwake(playOnAwake);
        component->SetLifetimeRange(lifetimeMin, lifetimeMax);
        component->SetSpeedRange(speedMin, speedMax);
        component->SetDirection(direction);
        component->SetSpread(spread);
        component->SetGravity(gravity);
        component->SetSizeRange(startSize, endSize);
        component->SetStartColor(startColor);
        component->SetEndColor(endColor);
        component->SetUseAttachedLight(useAttachedLight);
        component->SetInheritLightColor(inheritLightColor);
        component->SetEnabled(enabled);
        return true;
    }

    if(type=="CharacterMotor"||type=="PlayerCameraRig"){
        std::string text;ReadString(source,"settingsJson",text,error);
        if(type=="CharacterMotor"){CharacterMotorSettings settings;if(!CharacterMotorSettings::FromJson(text,settings,error))return false;auto* c=owner.AddComponent<CharacterMotorComponent>();c->settings=settings;if(const auto* flag=source.Find("graphDriven")){if(flag->type!=JsonValue::Type::Boolean){error="Invalid graphDriven flag.";return false;}c->graphDriven=flag->boolean;}c->referenceId=static_cast<uint64_t>(source.Find("referenceId")->number);c->SetEnabled(enabled);}
        else {PlayerCameraSettings settings;if(!PlayerCameraSettings::FromJson(text,settings,error))return false;auto* c=owner.AddComponent<PlayerCameraRig>();c->settings=settings;c->targetId=static_cast<uint64_t>(source.Find("targetId")->number);c->cameraId=static_cast<uint64_t>(source.Find("cameraId")->number);c->visualId=static_cast<uint64_t>(source.Find("visualId")->number);c->SetEnabled(enabled);}return true;
    }
    if (type == "UIElement") {
        auto* ui = owner.AddComponent<UIElementComponent>();
        if (!ReadUILayout(source, *ui, error))
            return false;
        float kind = 0, order = 0;
        ReadFloat(source,"kind",kind,error); ui->kind = static_cast<UIElementComponent::Kind>(static_cast<int>(kind));
        ReadVector3Value(*source.Find("position"),ui->position,error,"position"); ReadVector3Value(*source.Find("size"),ui->size,error,"size");
        ReadVector4Value(*source.Find("color"),ui->color,error,"color"); ReadVector4Value(*source.Find("textColor"),ui->textColor,error,"textColor");
        ReadString(source,"text",ui->text,error); ReadString(source,"clickEvent",ui->clickEvent,error);
        if(!ReadTextAppearance(source,ui->textAppearance,error)) { return false; }
        ReadFloat(source,"fontSize",ui->fontSize,error); ReadFloat(source,"value",ui->value,error); ReadFloat(source,"maximum",ui->maximum,error);
        ReadFloat(source,"order",order,error); ui->order = static_cast<int>(order);
        if (const auto* style = source.Find("uiStyle"); style != nullptr && !ReadUIStyle(SharedMaterialJson(*style), ui->style, error)) { return false; }
        if (source.Find("contentHeight") != nullptr) { ReadFloat(source,"contentHeight",ui->contentHeight,error); ui->contentHeight = std::isfinite(ui->contentHeight) ? (std::max)(0.0f, ui->contentHeight) : 0.0f; }
        ReadBool(source,"visible",ui->visible,error); ReadBool(source,"interactable",ui->interactable,error); ui->SetEnabled(enabled);
        return true;
    }

    if (type == "NativeScript") {
        std::string id, json;
        ReadString(source, "scriptType", id, error); ReadString(source, "propertiesJson", json, error);
        EngineAPI::ScriptProperties properties;
        if (!properties.LoadJson(json, error)) { return false; }
        auto* native = owner.AddComponent<EngineAPI::NativeScriptComponent>(inputManager, id, std::move(properties));
        native->SetEnabled(enabled);
        if (!native->IsAvailable()) { AppendWarning(warnings, "Unregistered C++ script retained: " + id); }
        return true;
    }

    if(type=="AssetGuide"){auto* guide=owner.AddComponent<AssetGuideComponent>();guide->guideGuid=source.Find("guideGuid")->string;for(const auto& [role,key]:source.Find("roles")->object)guide->roles[role]=key.string;guide->SetEnabled(enabled);return true;}
    if (type == "VisualScript") {
        std::string scriptPath;
        ReadString(source, "scriptPath", scriptPath, error);
        std::string scriptGuid;if(source.Find("scriptGuid"))ReadString(source,"scriptGuid",scriptGuid,error);
        if(assetManager&&!scriptGuid.empty()&&assetManager->FindGuidByPath(scriptPath)!=scriptGuid){const auto path=assetManager->GetAssetPath(scriptGuid);if(!path.empty())scriptPath=path;}
        auto* component = owner.AddComponent<VisualScriptComponent>(inputManager,std::move(scriptPath));
        if(const auto* paused=source.Find("runsWhilePaused");paused&&paused->type==JsonValue::Type::Boolean)component->SetRunsWhilePaused(paused->boolean);
        component->SetAssetManager(assetManager);component->SetScriptGuid(scriptGuid);
        if(const auto* custom=source.Find("customizationJson"))component->SetCustomizationJson(custom->string);
        if(const auto* embedded=source.Find("graphJson")){auto state=component->CaptureAuthoringState();if(!state.graph.LoadFromJson(embedded->string,error))return false;if(component->GetScriptPath().empty())state.savedGraphJson=state.graph.ToJson();if(!component->RestoreAuthoringState(state))return false;}
        if (const JsonValue* points = source.Find("breakpoints")) {
            for (const auto& point : points->array) {
                uint64_t id = 0; ReadIdValue(point, id, error, "breakpoints");
                if (component->GetGraph().FindNode(static_cast<int>(id)) != nullptr) { component->SetBreakpoint(static_cast<int>(id), true); }
            }
        }
        if(const auto* functions=source.Find("functionBreakpoints"))for(const auto& [graph,points]:functions->object) {
            const auto* body=component->GetGraph().FindGraph(graph);if(!body)continue;
            for(const auto& point:points.array){uint64_t id=0;ReadIdValue(point,id,error,"functionBreakpoints");if(body->FindNode(static_cast<int>(id)))component->SetBreakpoint(static_cast<int>(id),true,graph);}
        }
        if (const JsonValue* refs = source.Find("objectReferences")) {
            for (const auto& ref : refs->array) {
                std::string name;
                GameObject::Id id = 0;
                ReadString(ref, "name", name, error);
                ReadIdValue(*ref.Find("id"), id, error, "id");
                component->GetObjectReferences()[name] = id;
            }
        }
        if(source.Find("parametersJson")){std::string json;VisualScriptParameterState state;ReadString(source,"parametersJson",json,error);VisualScriptParameters::Deserialize(json,state,error);component->RestoreParameterState(state,error);}
        component->SetEnabled(enabled);
        if (!component->GetLastError().empty()) {
            AppendWarning(warnings, component->GetLastError());
        }
        return true;
    }

    if (type == "Rigidbody") {
        std::string bodyTypeName;
        float mass = 1.0f;
        float drag = 0.0f;
        float restitution = 0.0f;
        float friction = 0.5f;
        bool useGravity = true;
        Vector3 velocity{};
        Vector3 acceleration{};
        ReadString(source, "bodyType", bodyTypeName, error);
        ReadFloat(source, "mass", mass, error);
        ReadVector3Value(
            *source.Find("velocity"), velocity, error, "velocity");
        ReadVector3Value(
            *source.Find("acceleration"),
            acceleration,
            error,
            "acceleration");
        ReadBool(source, "useGravity", useGravity, error);
        ReadFloat(source, "drag", drag, error);
        ReadFloat(source, "restitution", restitution, error);
        ReadFloat(source, "friction", friction, error);
        RigidbodyComponent::BodyType bodyType =
            RigidbodyComponent::BodyType::Dynamic;
        if (bodyTypeName == "Static") {
            bodyType = RigidbodyComponent::BodyType::Static;
        } else if (bodyTypeName == "Kinematic") {
            bodyType = RigidbodyComponent::BodyType::Kinematic;
        }
        auto* component = owner.AddComponent<RigidbodyComponent>();
        component->SetBodyType(bodyType);
        component->SetMass(mass);
        component->SetVelocity(velocity);
        component->SetAcceleration(acceleration);
        component->SetUseGravity(useGravity);
        component->SetDrag(drag);
        component->SetRestitution(restitution);
        component->SetFriction(friction);
        component->SetEnabled(enabled);
        return true;
    }

    if (type == "Collider") {
        int renderOrder = RendererComponent::kOverlayRenderOrder - 1;
        BlendMode blendMode = BlendMode::Normal;
        std::string colliderTypeName;
        Vector3 center{};
        Vector3 halfExtents{ 0.5f, 0.5f, 0.5f };
        float radius = 0.5f;
        bool trigger = false;
        bool debugDraw = true;
        ReadInt(source, "renderOrder", renderOrder, error);
        ReadRendererBlendMode(source, blendMode, error);
        ReadString(source, "colliderType", colliderTypeName, error);
        ReadVector3Value(*source.Find("center"), center, error, "center");
        ReadFloat(source, "radius", radius, error);
        ReadVector3Value(
            *source.Find("halfExtents"),
            halfExtents,
            error,
            "halfExtents");
        ReadBool(source, "trigger", trigger, error);
        ReadBool(source, "debugDraw", debugDraw, error);
        ColliderComponent::ColliderType colliderType =
            ColliderComponent::ColliderType::Sphere;
        if (colliderTypeName == "AABB") {
            colliderType = ColliderComponent::ColliderType::Aabb;
        } else if (colliderTypeName == "OBB") {
            colliderType = ColliderComponent::ColliderType::Obb;
        } else if (colliderTypeName == "Mesh") {
            colliderType = ColliderComponent::ColliderType::Mesh;
        } else if (colliderTypeName == "Capsule") {
            colliderType = ColliderComponent::ColliderType::Capsule;
        }
        auto* component = owner.AddComponent<ColliderComponent>(
            graphics != nullptr ? graphics->GetPrimitiveDrawer() : nullptr,
            defaultTextureHandle,
            colliderType);
        component->SetRenderOrder(renderOrder);
        component->SetBlendMode(blendMode);
        if (colliderType == ColliderComponent::ColliderType::Mesh) {
            std::vector<ColliderComponent::Triangle> triangles;
            if (!ReadColliderMesh(source, triangles, error) ||
                !component->SetMeshTriangles(std::move(triangles), error))
                return false;
        }
        component->SetCenterOffset(center);
        component->SetRadius(radius);
        if (source.Find("height")) {
            float height = 1.8f;
            ReadFloat(source, "height", height, error);
            component->SetHeight(height);
        }
        component->SetHalfExtents(halfExtents);
        if (source.Find("colliderName") != nullptr) {
            std::string colliderName;
            ReadString(source, "colliderName", colliderName, error);
            component->SetColliderName(colliderName);
        }
        component->SetTrigger(trigger);
        component->SetDebugDrawEnabled(debugDraw);
        component->SetEnabled(enabled);
        return true;
    }

    if (type == "PrefabInstance") {
        std::string prefabGuid;
        bool autoUpdate = true;
        ReadString(source, "prefabGuid", prefabGuid, error);
        ReadBool(source, "autoUpdate", autoUpdate, error);
        auto* component = owner.AddComponent<PrefabInstanceComponent>(
            std::move(prefabGuid), autoUpdate);
        std::string baseline,overrides="[]",revision;
        if(source.Find("baselineJson"))ReadString(source,"baselineJson",baseline,error);
        if(source.Find("overridesJson"))ReadString(source,"overridesJson",overrides,error);
        if(source.Find("sourceRevision"))ReadString(source,"sourceRevision",revision,error);
        component->SetTracking(baseline,overrides,revision);
        component->SetEnabled(enabled);
        return true;
    }

    if (type == "Light") {
        std::string lightType;
        bool lightEnabled = true;
        Color4 color{};
        float intensity = 1.0f;
        float radius = 10.0f;
        float decay = 2.0f;
        float innerAngle = 0.34906585f;
        float outerAngle = 0.52359878f;
        ReadString(source, "lightType", lightType, error);
        ReadBool(source, "lightEnabled", lightEnabled, error);
        ReadColor4Value(*source.Find("color"), color, error, "color");
        ReadFloat(source, "intensity", intensity, error);
        ReadFloat(source, "radius", radius, error);
        ReadFloat(source, "decay", decay, error);
        if (source.Find("innerAngle") != nullptr) {
            ReadFloat(source, "innerAngle", innerAngle, error);
        }
        if (source.Find("outerAngle") != nullptr) {
            ReadFloat(source, "outerAngle", outerAngle, error);
        }
        LightComponent::LightType parsedLightType =
            LightComponent::LightType::Point;
        if (lightType == "Directional") {
            parsedLightType = LightComponent::LightType::Directional;
        } else if (lightType == "Spot") {
            parsedLightType = LightComponent::LightType::Spot;
        }
        auto* component = owner.AddComponent<LightComponent>(
            graphics != nullptr ? graphics->GetLightingManager() : nullptr,
            parsedLightType);
        component->SetColor(color);
        component->SetIntensity(intensity);
        component->SetRadius(radius);
        component->SetDecay(decay);
        component->SetOuterAngle(outerAngle);
        component->SetInnerAngle(innerAngle);
        component->SetLightEnabled(lightEnabled);
        component->ApplyLight();
        component->SetEnabled(enabled);
        return true;
    }

    if (type == "Camera") {
        bool inputEnabled = true;
        ReadBool(source, "inputEnabled", inputEnabled, error);
        auto* component = owner.AddComponent<CameraComponent>(
            graphics != nullptr ? graphics->GetDebugCamera() : nullptr,
            inputManager,
            graphics != nullptr ? graphics->GetLightingManager() : nullptr);
        component->SetInputEnabled(inputEnabled);
        if (const auto* settings = source.Find("renderFeaturesJson"))
            component->SetRenderFeatureOverrides(settings->string);
        component->SetEnabled(enabled);

        cameraState.valid = true;
        cameraState.ownerId = owner.GetId();
        ReadVector3Value(
            *source.Find("target"), cameraState.target, error, "target");
        ReadFloat(source, "yaw", cameraState.yaw, error);
        ReadFloat(source, "pitch", cameraState.pitch, error);
        ReadFloat(source, "distance", cameraState.distance, error);
        ReadBool(source, "orthographic", cameraState.orthographic, error);
        ReadFloat(source, "fovY", cameraState.fovY, error);
        ReadFloat(source, "nearClip", cameraState.nearClip, error);
        ReadFloat(source, "farClip", cameraState.farClip, error);
        component->SetCameraState(
            cameraState.target,
            cameraState.yaw,
            cameraState.pitch,
            cameraState.distance,
            cameraState.orthographic,
            cameraState.fovY,
            cameraState.nearClip,
            cameraState.farClip);
        return true;
    }

    AppendWarning(warnings, "Unknown Component was skipped: " + type);
    return true;
}

} // namespace

bool SceneSerializer::ValidateJson(const std::string& json, std::string& error) {
    if (json.size() > 16u * 1024u * 1024u) { error = "Scene JSON exceeds 16 MiB."; return false; }
    VisualScriptJson::JsonValue strict; if (!VisualScriptJson::JsonParser(json).Parse(strict, error)) { return false; }
    JsonValue root; JsonParser parser(json); return parser.Parse(root, error) && ValidateDocument(root, error);
}

void SceneSerializer::Initialize(
    AssetManager* assetManager,
    Graphics* graphics,
    InputManager* inputManager,
    int defaultTextureHandle,
    std::string defaultTextureGuid) {
    assetManager_ = assetManager;
    graphics_ = graphics;
    inputManager_ = inputManager;
    defaultTextureHandle_ = defaultTextureHandle;
    defaultTextureGuid_ = std::move(defaultTextureGuid);
}

bool SceneSerializer::SerializeToString(
    const Scene& scene,
    std::string& json,
    std::string& resultMessage) const {
    return SerializeToStringInternal(scene, nullptr, json, resultMessage);
}

bool SceneSerializer::SerializeHierarchyToString(
    const Scene& scene,
    const GameObject& hierarchyRoot,
    std::string& json,
    std::string& resultMessage, bool bakePrefabParameters) const {
    if (hierarchyRoot.GetScene() != &scene ||
        hierarchyRoot.IsPendingDestroy()) {
        resultMessage = "Prefab root does not belong to the Scene.";
        return false;
    }
    return SerializeToStringInternal(
        scene, &hierarchyRoot, json, resultMessage,bakePrefabParameters);
}

bool SceneSerializer::SerializeToStringInternal(
    const Scene& scene,
    const GameObject* hierarchyRoot,
    std::string& json,
    std::string& resultMessage, bool bakePrefabParameters) const {
    std::ostringstream output;
    output << std::setprecision(9);

    const LightingManager* lightingManager =
        graphics_ != nullptr ? graphics_->GetLightingManager() : nullptr;

    output << "{\n  \"format\": \"CG2Scene\",\n";
    output << "  \"version\": " << kSceneFormatVersion << ",\n";
    output << "  \"name\": ";
    WriteString(output, scene.GetName());
    output << ",\n  \"hierarchyDrawOrder\": "
           << (scene.UsesHierarchyDrawOrder() ? "true" : "false");
    const auto& canvas = scene.GetUICanvasSettings();
    output << ",\n  \"uiCanvas\": {\"version\":1,\"width\":" << canvas.width
           << ",\"height\":" << canvas.height << ",\"scaleMode\":" << canvas.scaleMode << "}";
    output << ",\n  \"lighting\": {\n";
    output << "    \"mode\": ";
    WriteString(
        output,
        LightingModeToString(
            lightingManager != nullptr
                ? lightingManager->GetLightingMode()
                : LightingMode::Current));
    output << ",\n";
    output << "    \"specularStrength\": "
        << (lightingManager != nullptr
            ? lightingManager->GetSpecularStrength() : 1.0f) << ",\n";
    output << "    \"specularShininess\": "
        << (lightingManager != nullptr
            ? lightingManager->GetSpecularShininess() : 32.0f) << ",\n";
    output << "    \"environmentEnabled\": "
        << (lightingManager != nullptr &&
            lightingManager->IsEnvironmentEnabled() ? "true" : "false")
        << ",\n";
    output << "    \"environmentIntensity\": "
        << (lightingManager != nullptr
            ? lightingManager->GetEnvironmentIntensity() : 0.25f) << ",\n";
    output << "    \"environmentRotation\": "
        << (lightingManager != nullptr
            ? lightingManager->GetEnvironmentRotation() : 0.0f) << ",\n";
    output << "    \"environmentTextureGuid\": ";
    WriteString(
        output,
        lightingManager != nullptr
            ? lightingManager->GetEnvironmentTextureGuid()
            : std::string{});
    output << ",\n";
    output << "    \"toneMapping\": ";
    WriteString(
        output,
        graphics_ != nullptr
            ? ToneMappingModeToString(graphics_->GetToneMappingMode())
            : "ACES");
    output << ",\n";
    output << "    \"exposure\": "
        << (graphics_ != nullptr ? graphics_->GetExposure() : 0.0f)
        << ",\n";
    output << "    \"antiAliasing\": ";
    WriteString(
        output,
        graphics_ != nullptr
            ? AntiAliasingModeToString(graphics_->GetAntiAliasingMode())
            : "FXAA");
    output << ",\n";
    output << "    \"ssaoEnabled\": "
        << (graphics_ != nullptr && graphics_->IsSsaoEnabled()
            ? "true" : "false") << ",\n";
    output << "    \"ssaoStrength\": "
        << (graphics_ != nullptr ? graphics_->GetSsaoStrength() : 0.7f)
        << ",\n";
    output << "    \"bloomEnabled\": "
        << (graphics_ != nullptr && graphics_->IsBloomEnabled()
            ? "true" : "false") << ",\n";
    output << "    \"bloomIntensity\": "
        << (graphics_ != nullptr ? graphics_->GetBloomIntensity() : 0.18f)
        << ",\n";
    output << "    \"bloomThreshold\": "
        << (graphics_ != nullptr ? graphics_->GetBloomThreshold() : 1.0f)
        << "\n";
    output << "  },\n  \"gameObjects\": [\n";

    // Destroy予約済みのGameObjectは次のUpdateで消えるため、履歴や保存対象に含めない。
    std::vector<const GameObject*> gameObjects;
    for (const std::unique_ptr<GameObject>& gameObject :
        scene.GetGameObjects()) {
        bool belongsToHierarchy = hierarchyRoot == nullptr;
        for (const GameObject* current = gameObject.get();
            !belongsToHierarchy && current != nullptr;
            current = current->GetParent()) {
            belongsToHierarchy = current == hierarchyRoot;
        }
        if (!gameObject->IsPendingDestroy() && belongsToHierarchy) {
            gameObjects.push_back(gameObject.get());
        }
    }
    for (size_t objectIndex = 0;
        objectIndex < gameObjects.size(); ++objectIndex) {
        const GameObject& gameObject = *gameObjects[objectIndex];
        const TransformData& transform =
            gameObject.GetTransform().GetLocalTransform();
        output << "    {\n      \"id\": " << gameObject.GetId() << ",\n";
        output << "      \"authoringId\": ";
        WriteString(output, gameObject.GetAuthoringId());
        output << ",\n";
        if(!gameObject.GetPrefabObjectId().empty()){output << "      \"prefabObjectId\": ";WriteString(output,gameObject.GetPrefabObjectId());output << ",\n";}
        output << "      \"siblingOrder\": " << gameObject.GetSiblingIndex() << ",\n";
        output << "      \"name\": ";
        WriteString(output, gameObject.GetName());
        output << ",\n      \"tag\": ";
        WriteString(output, gameObject.GetTag());
        output << ",\n      \"layer\": " << gameObject.GetLayer();
        if (gameObject.GetSaveState()) { output << ",\n      \"saveState\": true"; }
        output << ",\n      \"active\": "
            << (gameObject.IsActive() ? "true" : "false") << ",\n";
        output << "      \"parentId\": ";
        if (gameObject.GetParent() != nullptr &&
            &gameObject != hierarchyRoot) {
            output << gameObject.GetParent()->GetId();
        } else {
            output << "null";
        }
        output << ",\n      \"transform\": {\n";
        output << "        \"scale\": ";
        WriteVector3(output, transform.scale);
        output << ",\n        \"rotation\": ";
        WriteVector3(output, transform.rotate);
        output << ",\n        \"position\": ";
        WriteVector3(output, transform.translate);
        output << "\n      },\n      \"components\": [\n";

        std::vector<const Component*> components;
        for (const std::unique_ptr<Component>& component :
            gameObject.GetComponents()) {
            if (IsSerializableComponent(*component)) {
                components.push_back(component.get());
            }
        }
        for (size_t componentIndex = 0;
            componentIndex < components.size(); ++componentIndex) {
            WriteComponent(
                output, *components[componentIndex], 8, hierarchyRoot!=nullptr&&bakePrefabParameters);
            output << (componentIndex + 1 < components.size() ? "," : "")
                << '\n';
        }
        output << "      ]\n    }"
            << (objectIndex + 1 < gameObjects.size() ? "," : "") << '\n';
    }
    output << "  ]\n}\n";

    if (!output.good()) {
        resultMessage = "An error occurred while serializing the Scene.";
        return false;
    }
    json = output.str();
    resultMessage = "Scene captured in memory.";
    return true;
}

bool SceneSerializer::Save(
    const Scene& scene,
    const std::string& filePath,
    std::string& resultMessage) const {
    if (filePath.empty()) {
        resultMessage = "Scene file path is empty.";
        return false;
    }

    std::string json;
    if (!SerializeToString(scene, json, resultMessage)) {
        return false;
    }

    if (!VisualScriptAuthoring::WriteText(filePath, TeamWorkspace::SharedDocument(json),
                                          resultMessage))
        return false;

    resultMessage = "Scene saved: " + filePath;
    return true;
}

bool SceneSerializer::DeserializeFromString(
    Scene& scene,
    const std::string& json,
    std::string& resultMessage,
    bool applySceneSettings) const {
    if (json.empty()) {
        resultMessage = "Scene restore failed: snapshot is empty.";
        return false;
    }

    JsonValue root;
    std::string error;
    std::string prepared=json;
    if(!PlayerControlsGraph::MigrateSceneJson(prepared,error)){resultMessage="Scene load failed: "+error;return false;}
    JsonParser parser(prepared);
    if (!parser.Parse(root, error) || !ValidateDocument(root, error)) {
        resultMessage = "Scene load failed: " + error;
        return false;
    }

    if(simulationSandbox_)for(auto& object:root.object.at("gameObjects").array){auto& components=object.object.at("components").array;std::erase_if(components,[](const auto& c){const auto* type=c.Find("type");return type&&(type->string=="Light"||type->string=="NativeScript");});}
    std::string sceneName;
    ReadString(root, "name", sceneName, error);
    const JsonValue& sourceObjects = *root.Find("gameObjects");
    Scene loadedScene(sceneName);
    bool hierarchyDrawOrder = true;
    if (!ReadHierarchyDrawOrder(root, hierarchyDrawOrder, error)) {
        resultMessage = error;
        return false;
    }
    loadedScene.SetHierarchyDrawOrder(hierarchyDrawOrder);
    if (!ReadUICanvas(root, loadedScene.GetUICanvasSettings(), error)) {
        resultMessage = error;
        return false;
    }
    std::unordered_map<GameObject::Id, GameObject*> objectsById;
    std::string warnings;

    // 1. 全GameObjectをID付きで先に作り、親IDを解決できる状態にする。
    for (const JsonValue& sourceObject : sourceObjects.array) {
        GameObject::Id id = 0;
        ReadIdValue(*sourceObject.Find("id"), id, error, "id");
        std::string name;
        bool active = true;
        ReadString(sourceObject, "name", name, error);
        ReadBool(sourceObject, "active", active, error);
        GameObject* gameObject = loadedScene.CreateGameObjectWithId(id, name);
        if (gameObject == nullptr) {
            resultMessage = "Scene load failed: invalid GameObject ID.";
            return false;
        }
        gameObject->SetAuthoringId(sourceObject.Find("authoringId")
                                       ? sourceObject.Find("authoringId")->string
                                       : "legacy-object-" + std::to_string(id));
        gameObject->SetActive(active);
        if(sourceObject.Find("prefabObjectId")){std::string sourceId;ReadString(sourceObject,"prefabObjectId",sourceId,error);gameObject->SetPrefabObjectId(sourceId);}
        std::string tag = "Untagged";
        float layer = 0;
        if (sourceObject.Find("tag") != nullptr) { ReadString(sourceObject, "tag", tag, error); }
        if (sourceObject.Find("layer") != nullptr) { ReadFloat(sourceObject, "layer", layer, error); }
        gameObject->SetTag(tag);
        gameObject->SetLayer(static_cast<uint32_t>(layer));
        if (const auto* saved = sourceObject.Find("saveState"); saved && saved->type == JsonValue::Type::Boolean) {
            gameObject->SetSaveState(saved->boolean);
        }
        objectsById[id] = gameObject;
    }

    CameraRestoreState cameraState;
    // 2. Componentと設定値を復元する。構造検証済みなのでGPU生成だけを行う。
    for (size_t objectIndex = 0;
        objectIndex < sourceObjects.array.size(); ++objectIndex) {
        const JsonValue& sourceObject = sourceObjects.array[objectIndex];
        GameObject::Id id = 0;
        ReadIdValue(*sourceObject.Find("id"), id, error, "id");
        GameObject& gameObject = *objectsById[id];
        const JsonValue& components = *sourceObject.Find("components");
        std::map<std::string,int> legacyComponents;
        for (const JsonValue& component : components.array) {
            const auto componentCount=gameObject.GetComponents().size();
            if (!AddComponentFromJson(
                component,
                gameObject,
                assetManager_,
                graphics_,
                inputManager_,
                defaultTextureHandle_,
                defaultTextureGuid_,
                cameraState,
                warnings,
                error)) {
                resultMessage = "Scene load failed: " + error;
                return false;
            }
            if(gameObject.GetComponents().size()>componentCount) {
                std::string identity,type;ReadString(component,"type",type,error);
                if(component.Find("prefabComponentId"))ReadString(component,"prefabComponentId",identity,error);
                const auto ordinal=legacyComponents[type]++;if(identity.empty())identity=VisualScriptParameters::LegacyId("prefab-component-v1",type+"#"+std::to_string(ordinal));
                gameObject.GetComponents()[componentCount]->SetPrefabComponentId(identity);
            }
        }
    }

    // CameraComponent::AwakeがTransformを更新するため、Component生成後に保存値を戻す。
    for (const JsonValue& sourceObject : sourceObjects.array) {
        GameObject::Id id = 0;
        TransformData transform{};
        ReadIdValue(*sourceObject.Find("id"), id, error, "id");
        ReadTransform(*sourceObject.Find("transform"), transform, error);
        objectsById[id]->GetTransform().GetLocalTransform() = transform;
    }

    // 3. 全IDが揃ってから親子関係を復元する。
    for (const JsonValue& sourceObject : sourceObjects.array) {
        const JsonValue& parentValue = *sourceObject.Find("parentId");
        if (parentValue.type == JsonValue::Type::Null) {
            continue;
        }
        GameObject::Id id = 0;
        GameObject::Id parentId = 0;
        ReadIdValue(*sourceObject.Find("id"), id, error, "id");
        ReadIdValue(parentValue, parentId, error, "parentId");
        if (!objectsById[id]->SetParent(objectsById[parentId])) {
            resultMessage = "Scene load failed: hierarchy could not be restored.";
            return false;
        }
    }

    std::map<GameObject::Id, std::vector<std::pair<size_t, GameObject*>>> siblings;
    for (const auto& sourceObject : sourceObjects.array) {
        GameObject::Id id = 0;
        ReadIdValue(*sourceObject.Find("id"), id, error, "id");
        auto* object = objectsById[id];
        size_t order = object->GetSiblingIndex();
        if (const auto* saved = sourceObject.Find("siblingOrder"))
            order = static_cast<size_t>(saved->number);
        siblings[object->GetParent() ? object->GetParent()->GetId() : 0].push_back({order, object});
    }
    for (auto& [parent, items] : siblings) {
        (void)parent;
        std::stable_sort(items.begin(), items.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        for (size_t i = 0; i < items.size(); ++i)
            items[i].second->SetSiblingIndex(i);
    }

    // 古いSceneのModelなどを破棄する前に、直前フレームまでのGPU使用を完了させる。
    if (graphics_ != nullptr) {
        graphics_->FlushGpu();
    }
    scene.ReplaceWith(std::move(loadedScene));
    scene.SetAssetManager(assetManager_);

    if (applySceneSettings) {
        std::string settingsWarning; ApplySettingsFromJson(json, settingsWarning);
        if (!settingsWarning.empty()) { AppendWarning(warnings, settingsWarning); }
    }

    // 古いSceneのライトが登録解除された後なので、読み込んだライトの枠を確定する。
    for (const std::unique_ptr<GameObject>& gameObject : scene.GetGameObjects()) {
        for (const std::unique_ptr<Component>& component :
            gameObject->GetComponents()) {
            if (auto* light = dynamic_cast<LightComponent*>(component.get())) {
                light->ApplyLight();
            }
        }
    }

    resultMessage = "Scene restored from memory.";
    if (!warnings.empty()) {
        resultMessage += "\n" + warnings;
    }
    return true;
}

bool SceneSerializer::Load(
    Scene& scene,
    const std::string& filePath,
    std::string& resultMessage) const {
    if (filePath.empty()) {
        resultMessage = "Scene file path is empty.";
        return false;
    }

    std::ifstream input(MakePathFromUtf8(filePath), std::ios::binary);
    if (!input.is_open()) {
        resultMessage = "Could not open the Scene file: " + filePath;
        return false;
    }
    std::ostringstream text;
    text << input.rdbuf();
    if (!input.good() && !input.eof()) {
        resultMessage = "An error occurred while reading the Scene file.";
        return false;
    }

    if (!DeserializeFromString(scene, text.str(), resultMessage)) {
        return false;
    }

    // メモリ復元メッセージをファイル読み込み向けへ置き換え、警告部分は残す。
    const size_t warningPosition = resultMessage.find('\n');
    const std::string warnings = warningPosition != std::string::npos
        ? resultMessage.substr(warningPosition)
        : std::string{};
    resultMessage = "Scene loaded: " + filePath + warnings;
    return true;
}

bool SceneSerializer::ApplySettingsFromJson(const std::string& json, std::string& resultMessage) const {
    JsonValue root; std::string error, warnings; JsonParser parser(json);
    if (!parser.Parse(root, error) || !ValidateDocument(root, error)) { resultMessage = error; return false; }
    const JsonValue& lighting = *root.Find("lighting");
    LightingMode lightingMode = LightingMode::Current;
    float specularStrength = 1.0f;
    float specularShininess = 32.0f;
    if (const JsonValue* modeValue = lighting.Find("mode")) {
        ParseLightingMode(modeValue->string, lightingMode);
    }
    ReadFloat(lighting, "specularStrength", specularStrength, error);
    ReadFloat(lighting, "specularShininess", specularShininess, error);
    if (graphics_ != nullptr && graphics_->GetLightingManager() != nullptr) {
        LightingManager* lightingManager =
            graphics_->GetLightingManager();
        lightingManager->SetLightingMode(lightingMode);
        lightingManager->SetSpecularStrength(specularStrength);
        lightingManager->SetSpecularShininess(specularShininess);

        // 環境光の項目がない旧Sceneでは、起動時に設定したIBLをそのまま使う。
        bool environmentEnabled = lightingManager->IsEnvironmentEnabled();
        float environmentIntensity =
            lightingManager->GetEnvironmentIntensity();
        float environmentRotation =
            lightingManager->GetEnvironmentRotation();
        AssetGuid environmentTextureGuid =
            lightingManager->GetEnvironmentTextureGuid();
        if (lighting.Find("environmentEnabled") != nullptr) {
            ReadBool(
                lighting,
                "environmentEnabled",
                environmentEnabled,
                error);
        }
        if (lighting.Find("environmentIntensity") != nullptr) {
            ReadFloat(
                lighting,
                "environmentIntensity",
                environmentIntensity,
                error);
        }
        if (lighting.Find("environmentRotation") != nullptr) {
            ReadFloat(
                lighting,
                "environmentRotation",
                environmentRotation,
                error);
        }
        if (lighting.Find("environmentTextureGuid") != nullptr) {
            ReadString(
                lighting,
                "environmentTextureGuid",
                environmentTextureGuid,
                error);
            std::string textureError;
            const int environmentTextureHandle =
                environmentTextureGuid.empty() || assetManager_ == nullptr
                ? -1
                : assetManager_->LoadTexture(
                    environmentTextureGuid, &textureError);
            lightingManager->SetEnvironmentTextureAsset(
                environmentTextureHandle,
                environmentTextureGuid);
            if (environmentTextureHandle < 0 && !textureError.empty()) {
                AppendWarning(warnings, textureError);
            }
        }
        lightingManager->SetEnvironmentIntensity(environmentIntensity);
        lightingManager->SetEnvironmentRotation(environmentRotation);
        lightingManager->SetEnvironmentEnabled(environmentEnabled);
    }
    if (graphics_ != nullptr) {
        ToneMappingMode toneMappingMode =
            graphics_->GetToneMappingMode();
        float exposure = graphics_->GetExposure();
        if (const JsonValue* toneMapping =
            lighting.Find("toneMapping")) {
            ParseToneMappingMode(
                toneMapping->string, toneMappingMode);
        }
        if (lighting.Find("exposure") != nullptr) {
            ReadFloat(lighting, "exposure", exposure, error);
        }
        graphics_->SetToneMappingMode(toneMappingMode);
        graphics_->SetExposure(exposure);
        AntiAliasingMode antiAliasingMode =
            graphics_->GetAntiAliasingMode();
        if (const JsonValue* antiAliasing =
            lighting.Find("antiAliasing")) {
            ParseAntiAliasingMode(
                antiAliasing->string, antiAliasingMode);
        }
        bool ssaoEnabled = graphics_->IsSsaoEnabled();
        bool bloomEnabled = graphics_->IsBloomEnabled();
        float ssaoStrength = graphics_->GetSsaoStrength();
        float bloomIntensity = graphics_->GetBloomIntensity();
        float bloomThreshold = graphics_->GetBloomThreshold();
        if (lighting.Find("ssaoEnabled") != nullptr) {
            ReadBool(lighting, "ssaoEnabled", ssaoEnabled, error);
        }
        if (lighting.Find("ssaoStrength") != nullptr) {
            ReadFloat(lighting, "ssaoStrength", ssaoStrength, error);
        }
        if (lighting.Find("bloomEnabled") != nullptr) {
            ReadBool(lighting, "bloomEnabled", bloomEnabled, error);
        }
        if (lighting.Find("bloomIntensity") != nullptr) {
            ReadFloat(lighting, "bloomIntensity", bloomIntensity, error);
        }
        if (lighting.Find("bloomThreshold") != nullptr) {
            ReadFloat(lighting, "bloomThreshold", bloomThreshold, error);
        }
        graphics_->SetAntiAliasingMode(antiAliasingMode);
        graphics_->SetSsaoEnabled(ssaoEnabled);
        graphics_->SetSsaoStrength(ssaoStrength);
        graphics_->SetBloomEnabled(bloomEnabled);
        graphics_->SetBloomIntensity(bloomIntensity);
        graphics_->SetBloomThreshold(bloomThreshold);
    }
    resultMessage = warnings; return true;
}
