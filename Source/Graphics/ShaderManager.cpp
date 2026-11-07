#include "ShaderManager.h"
#include "VisualScriptJson.h"

#include "DX12Utility.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <format>
#include <iterator>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

#pragma comment(lib, "dxcompiler.lib")

namespace {

std::wstring ResolveShaderPath(const std::wstring& filePath) {
    std::filesystem::path path(filePath);
    if (path.is_relative()) {
        std::error_code error;
        const auto currentPath = std::filesystem::current_path(error);
        if (!error) {
            path = currentPath / path;
        }
    }
    std::error_code error;
    const auto canonicalPath = std::filesystem::weakly_canonical(path, error);
    return (!error ? canonicalPath : path.lexically_normal()).wstring();
}

std::filesystem::path ResolvePath(
    const std::filesystem::path& baseDirectory,
    const std::string& utf8Path) {
    const auto* first = reinterpret_cast<const char8_t*>(utf8Path.data());
    std::filesystem::path path(
        std::u8string(first, first + utf8Path.size()));
    if (path.is_relative()) {
        path = baseDirectory / path;
    }
    std::error_code error;
    const auto canonicalPath = std::filesystem::weakly_canonical(path, error);
    return !error ? canonicalPath : path.lexically_normal();
}

std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return {
        reinterpret_cast<const char*>(text.data()),
        text.size()
    };
}

bool ReadTextFile(
    const std::filesystem::path& path,
    std::string& text) {
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        return false;
    }
    std::ostringstream stream;
    stream << input.rdbuf();
    text = stream.str();
    return input.good() || input.eof();
}

std::string UnescapeJsonString(const std::string& text) {
    std::string result;
    result.reserve(text.size());
    bool escaped = false;
    for (char character : text) {
        if (escaped) {
            if (character == 'n') {
                result.push_back('\n');
            } else if (character == 't') {
                result.push_back('\t');
            } else {
                result.push_back(character);
            }
            escaped = false;
        } else if (character == '\\') {
            escaped = true;
        } else {
            result.push_back(character);
        }
    }
    return result;
}

bool ReadStringField(
    const std::string& object,
    const std::string& field,
    std::string& result,
    bool required = true) {
    const std::regex pattern(
        "\"" + field + "\"\\s*:\\s*\"((?:\\\\.|[^\"])*)\"",
        std::regex::ECMAScript);
    std::smatch match;
    if (!std::regex_search(object, match, pattern)) {
        return !required;
    }
    result = UnescapeJsonString(match[1].str());
    return true;
}

bool ReadUIntField(
    const std::string& object,
    const std::string& field,
    uint32_t& result,
    bool required = true) {
    const std::regex pattern(
        "\"" + field + "\"\\s*:\\s*([0-9]+)");
    std::smatch match;
    if (!std::regex_search(object, match, pattern)) {
        return !required;
    }
    try {
        result = static_cast<uint32_t>(std::stoul(match[1].str()));
        return true;
    } catch (...) {
        return false;
    }
}

bool ReadBoolField(
    const std::string& object,
    const std::string& field,
    bool& result,
    bool required = false) {
    const std::regex pattern(
        "\"" + field + "\"\\s*:\\s*(true|false)");
    std::smatch match;
    if (!std::regex_search(object, match, pattern)) {
        return !required;
    }
    result = match[1].str() == "true";
    return true;
}

std::vector<float> ReadDefaultNumbers(const std::string& object) {
    const std::regex arrayPattern(
        "\"default\"\\s*:\\s*\\[([^\\]]*)\\]");
    const std::regex scalarPattern(
        "\"default\"\\s*:\\s*(-?[0-9]+(?:\\.[0-9]+)?"
        "(?:[eE][+-]?[0-9]+)?)");
    const std::regex numberPattern(
        "-?[0-9]+(?:\\.[0-9]+)?(?:[eE][+-]?[0-9]+)?");
    std::smatch match;
    std::string values;
    if (std::regex_search(object, match, arrayPattern)) {
        values = match[1].str();
    } else if (std::regex_search(object, match, scalarPattern)) {
        values = match[1].str();
    } else {
        return {};
    }

    std::vector<float> result;
    for (std::sregex_iterator it(
            values.begin(), values.end(), numberPattern), end;
        it != end;
        ++it) {
        try {
            result.push_back(std::stof((*it)[0].str()));
        } catch (...) {
            return {};
        }
    }
    return result;
}

std::vector<std::string> ExtractObjectArray(
    const std::string& json,
    const std::string& field) {
    const size_t fieldPosition = json.find("\"" + field + "\"");
    if (fieldPosition == std::string::npos) {
        return {};
    }
    const size_t arrayStart = json.find('[', fieldPosition);
    if (arrayStart == std::string::npos) {
        return {};
    }

    std::vector<std::string> result;
    int depth = 0;
    size_t objectStart = std::string::npos;
    bool inString = false;
    bool escaped = false;
    for (size_t index = arrayStart + 1; index < json.size(); ++index) {
        const char character = json[index];
        if (inString) {
            if (escaped) {
                escaped = false;
            } else if (character == '\\') {
                escaped = true;
            } else if (character == '"') {
                inString = false;
            }
            continue;
        }
        if (character == '"') {
            inString = true;
        } else if (character == '{') {
            if (depth++ == 0) {
                objectStart = index;
            }
        } else if (character == '}') {
            if (--depth == 0 && objectStart != std::string::npos) {
                result.push_back(
                    json.substr(objectStart, index - objectStart + 1));
                objectStart = std::string::npos;
            }
        } else if (character == ']' && depth == 0) {
            break;
        }
    }
    return result;
}

bool ParseParameterType(
    const std::string& text,
    ShaderParameterType& type,
    uint32_t& size) {
    if (text == "float") {
        type = ShaderParameterType::Float;
        size = 4;
    } else if (text == "float2") {
        type = ShaderParameterType::Float2;
        size = 8;
    } else if (text == "float3") {
        type = ShaderParameterType::Float3;
        size = 12;
    } else if (text == "float4" || text == "color") {
        type = ShaderParameterType::Float4;
        size = 16;
    } else if (text == "int") {
        type = ShaderParameterType::Int;
        size = 4;
    } else if (text == "bool") {
        type = ShaderParameterType::Bool;
        size = 4;
    } else {
        return false;
    }
    return true;
}

struct ParsedDefinition : MaterialShaderDefinition {
    std::filesystem::path jsonPath;
    ParsedDefinition() {
        blendMode = BlendMode::Normal;
        metadata.graph = false;
    }
};

bool ParseDefinition(
    const std::filesystem::path& jsonPath,
    ParsedDefinition& definition,
    std::string& error) {
    std::string json;
    if (!ReadTextFile(jsonPath, json)) {
        error = "Could not open shader definition: " + PathToUtf8(jsonPath);
        return false;
    }
    std::string vertexPath;
    std::string pixelPath;
    if (!ReadStringField(json, "name", definition.name) ||
        !ReadStringField(json, "vertexShader", vertexPath) ||
        !ReadStringField(json, "pixelShader", pixelPath)) {
        error = "Shader JSON requires name, vertexShader, and pixelShader.";
        return false;
    }
    definition.jsonPath = jsonPath;
    definition.vertexShaderPath =
        ResolvePath(jsonPath.parent_path(), vertexPath);
    definition.pixelShaderPath =
        ResolvePath(jsonPath.parent_path(), pixelPath);

    std::string value;
    if (ReadStringField(json, "vertexEntry", value, false) && !value.empty()) {
        definition.vertexEntry.assign(value.begin(), value.end());
    }
    value.clear();
    if (ReadStringField(json, "pixelEntry", value, false) && !value.empty()) {
        definition.pixelEntry.assign(value.begin(), value.end());
    }
    value.clear();
    if (ReadStringField(json, "vertexProfile", value, false) && !value.empty()) {
        definition.vertexProfile.assign(value.begin(), value.end());
    }
    value.clear();
    if (ReadStringField(json, "pixelProfile", value, false) && !value.empty()) {
        definition.pixelProfile.assign(value.begin(), value.end());
    }
    value.clear();
    if (!ReadStringField(json, "blend", value, false)) {
        error = "Field 'blend' must be a string.";
        return false;
    }
    if (!value.empty() && !TryParseBlendMode(value, definition.blendMode)) {
        error = "Unsupported blend mode: " + value;
        return false;
    }
    ReadStringField(json, "cull", definition.cull, false);
    ReadBoolField(json, "depthWrite", definition.depthWrite);
    ReadBoolField(json, "depthTest", definition.depthTest);

    std::set<std::string> names;
    std::array<bool, ShaderManager::kMaterialParameterBufferSize> occupied{};
    for (const std::string& object :
        ExtractObjectArray(json, "parameters")) {
        ShaderParameterDefinition parameter{};
        std::string typeText;
        uint32_t parameterSize = 0;
        if (!ReadStringField(object, "name", parameter.name) ||
            !ReadStringField(object, "type", typeText) ||
            !ReadUIntField(object, "offset", parameter.offset) ||
            !ParseParameterType(typeText, parameter.type, parameterSize)) {
            error = "Invalid shader parameter in: " + PathToUtf8(jsonPath);
            return false;
        }
        if (!names.insert(parameter.name).second ||
            parameter.offset % 4 != 0 ||
            parameter.offset + parameterSize >
                ShaderManager::kMaterialParameterBufferSize) {
            error = "Duplicate, unaligned, or out-of-range shader parameter: " +
                parameter.name;
            return false;
        }
        for (uint32_t byteIndex = parameter.offset;
            byteIndex < parameter.offset + parameterSize;
            ++byteIndex) {
            if (occupied[byteIndex]) {
                error = "Overlapping shader parameter: " + parameter.name;
                return false;
            }
            occupied[byteIndex] = true;
        }
        ReadStringField(object, "id", parameter.id, false);
        parameter.color = typeText == "color";
        ReadStringField(object, "displayName", parameter.displayName, false);
        VisualScriptJson::JsonValue parameterJson;
        std::string aliasError;
        if (!VisualScriptJson::JsonParser(object).Parse(parameterJson, aliasError)) {
            error = aliasError;
            return false;
        }
        if (const auto* aliases = parameterJson.Find("aliases")) {
            if (aliases->type != VisualScriptJson::JsonValue::Type::Array ||
                aliases->array.size() > 16) {
                error = "Invalid parameter aliases";
                return false;
            }
            for (const auto& alias : aliases->array) {
                if (alias.type != VisualScriptJson::JsonValue::Type::String ||
                    alias.string.size() > 255) {
                    error = "Invalid parameter alias";
                    return false;
                }
                parameter.aliases.push_back(alias.string);
            }
        }

        parameter.defaultValue.type = parameter.type;
        const std::vector<float> defaults = ReadDefaultNumbers(object);
        for (size_t index = 0;
            index < defaults.size() && index < 4;
            ++index) {
            parameter.defaultValue.floats[index] = defaults[index];
        }
        if (parameter.type == ShaderParameterType::Int ||
            parameter.type == ShaderParameterType::Bool) {
            parameter.defaultValue.integer = defaults.empty()
                ? 0 : static_cast<int32_t>(defaults[0]);
            bool boolDefault = false;
            if (parameter.type == ShaderParameterType::Bool &&
                ReadBoolField(object, "default", boolDefault)) {
                parameter.defaultValue.integer = boolDefault ? 1 : 0;
            }
        }
        if (!ShaderParameterUI::Read(parameterJson.Find("ui"), parameter.ui, error))
            return false;
        definition.parameters.push_back(std::move(parameter));
    }
    VisualScriptJson::JsonValue root;
    std::string parseError;
    if (!VisualScriptJson::JsonParser(json).Parse(root, parseError)) {
        error = parseError;
        return false;
    }
    if (const auto* preview = root.Find("preview");
        preview && preview->type == VisualScriptJson::JsonValue::Type::Boolean)
        definition.metadata.preview = preview->boolean;
    if (const auto* graph = root.Find("graph");
        graph && graph->type == VisualScriptJson::JsonValue::Type::Boolean)
        definition.metadata.graph = graph->boolean;
    if (const auto* clip = root.Find("alphaClip");
        clip && clip->type == VisualScriptJson::JsonValue::Type::Boolean)
        definition.metadata.alphaClip = clip->boolean;
    if (const auto* deform = root.Find("vertexDeformed");
        deform && deform->type == VisualScriptJson::JsonValue::Type::Boolean)
        definition.metadata.vertexDeformed = deform->boolean;
    if (const auto* sceneRead = root.Find("sceneRead");
        sceneRead && sceneRead->type == VisualScriptJson::JsonValue::Type::Boolean)
        definition.metadata.sceneRead = sceneRead->boolean;
    if (const auto* order = root.Find("renderOrder");
        order && order->type == VisualScriptJson::JsonValue::Type::Number)
        definition.metadata.renderOrder = order->number >= 100 ? 100 : 0;
    if (const auto* shadow = root.Find("shadowPixelShader");
        shadow && shadow->type == VisualScriptJson::JsonValue::Type::String)
        definition.shadowPixelPath = ResolvePath(jsonPath.parent_path(), shadow->string);
    if (const auto* textures = root.Find("textures")) {
        using J = VisualScriptJson::JsonValue;
        if (textures->type != J::Type::Array || textures->array.size() > 8) {
            error = "Invalid graph texture definitions.";
            return false;
        }
        std::set<unsigned> slots;
        std::set<std::string> ids;
        for (const auto& t : textures->array) {
            const auto* id = t.Find("id");
            const auto* name = t.Find("name");
            const auto* guid = t.Find("guid");
            const auto* srgb = t.Find("srgb");
            const auto* slot = t.Find("slot");
            if (!id || id->type != J::Type::String || id->string.empty() || !name ||
                name->type != J::Type::String || !guid || guid->type != J::Type::String || !srgb ||
                srgb->type != J::Type::Boolean || !slot || slot->type != J::Type::Number ||
                slot->number < 0 || slot->number >= 8 || std::floor(slot->number) != slot->number ||
                !slots.insert(static_cast<unsigned>(slot->number)).second ||
                !ids.insert(id->string).second) {
                error = "Invalid graph texture reference.";
                return false;
            }
            ShaderTextureDefinition texture{id->string, name->string, guid->string, srgb->boolean,
                                            static_cast<uint32_t>(slot->number)};
            if (!ShaderParameterUI::Read(t.Find("ui"), texture.ui, error))
                return false;
            definition.metadata.textures.push_back(std::move(texture));
        }
    }
    return true;
}

void CollectDependenciesRecursive(
    const std::filesystem::path& shaderPath,
    std::set<std::filesystem::path>& visited) {
    std::error_code error;
    const auto canonical =
        std::filesystem::weakly_canonical(shaderPath, error);
    const auto resolved = !error ? canonical : shaderPath.lexically_normal();
    if (!visited.insert(resolved).second) {
        return;
    }
    std::string source;
    if (!ReadTextFile(resolved, source)) {
        return;
    }
    const std::regex includePattern(
        "#\\s*include\\s*\"([^\"]+)\"");
    for (std::sregex_iterator it(
            source.begin(), source.end(), includePattern), end;
        it != end;
        ++it) {
        CollectDependenciesRecursive(
            ResolvePath(resolved.parent_path(), (*it)[1].str()),
            visited);
    }
}

bool cacheRecording = false;

// Shader bytes read from the cache. Written by hand because creating a blob through DXC
// would need the compiler DLL this path exists to avoid.
class CachedShaderBlob final : public IDxcBlob {
  public:
    explicit CachedShaderBlob(std::vector<uint8_t> code) : code_(std::move(code)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (out == nullptr)
            return E_POINTER;
        if (id == __uuidof(IUnknown) || id == __uuidof(IDxcBlob)) {
            *out = static_cast<IDxcBlob*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = --references_;
        if (remaining == 0)
            delete this;
        return remaining;
    }
    LPVOID STDMETHODCALLTYPE GetBufferPointer() override { return code_.data(); }
    SIZE_T STDMETHODCALLTYPE GetBufferSize() override { return code_.size(); }

  private:
    std::vector<uint8_t> code_;
    std::atomic<ULONG> references_{1};
};

D3D12_CULL_MODE ParseCullMode(const std::string& value) {
    if (value == "None") {
        return D3D12_CULL_MODE_NONE;
    }
    if (value == "Front") {
        return D3D12_CULL_MODE_FRONT;
    }
    return D3D12_CULL_MODE_BACK;
}

} // namespace

void ShaderManager::SetCacheRecording(bool enabled) {
    cacheRecording = enabled;
}

std::filesystem::path ShaderManager::CachePath(const ShaderKey& key) {
    // Relative to the working folder: a shipped game's data folder differs per player.
    std::error_code ec;
    auto relative = std::filesystem::relative(key.filePath, std::filesystem::current_path(ec), ec);
    std::wstring text = (ec || relative.empty() ? std::filesystem::path(key.filePath) : relative).generic_wstring();
    std::transform(text.begin(), text.end(), text.begin(), ::towlower);
    text += L"|" + key.profile + L"|" + key.entryPoint;
    uint64_t hash = 14695981039346656037ull;
    for (const wchar_t c : text) {
        hash ^= static_cast<uint16_t>(c);
        hash *= 1099511628211ull;
    }
    return std::filesystem::path("Shaders/Cache") / (std::format("{:016x}", hash) + ".dxil");
}

void ShaderManager::Initialize(std::ostream& logStream) {
    std::scoped_lock lock(mutex_);
    if (dxcUtils_ != nullptr) {
        return;
    }
#ifndef USE_IMGUI
    // dxcompiler.dll is delay-loaded in Release, so a game shipped with only a shader cache
    // reaches this point. Calling into it without the DLL would crash, so check first.
    if (!cacheRecording && LoadLibraryW(L"dxcompiler.dll") == nullptr) {
        DX12Utility::Log(logStream, "Shader compiler not present; using the shader cache only.");
        return;
    }
#endif
    HRESULT result =
        DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&dxcUtils_));
    if (SUCCEEDED(result)) {
        result = DxcCreateInstance(
            CLSID_DxcCompiler, IID_PPV_ARGS(&dxcCompiler_));
    }
    if (SUCCEEDED(result)) {
        result = dxcUtils_->CreateDefaultIncludeHandler(&includeHandler_);
    }
    if (FAILED(result)) {
        DX12Utility::Log(
            logStream,
            std::format(
                "ShaderManager initialization failed. HRESULT=0x{:08X}",
                static_cast<unsigned long>(result)));
        throw std::runtime_error("Failed to initialize ShaderManager.");
    }
    DX12Utility::Log(logStream, "ShaderManager initialized.");
}

Microsoft::WRL::ComPtr<IDxcBlob> ShaderManager::LoadShader(
    const std::wstring& filePath,
    const std::wstring& profile,
    std::ostream& logStream,
    const std::wstring& entryPoint) {
    return LoadShaderInternal(
        filePath, profile, logStream, entryPoint, false);
}

Microsoft::WRL::ComPtr<IDxcBlob> ShaderManager::ReloadShader(
    const std::wstring& filePath,
    const std::wstring& profile,
    std::ostream& logStream,
    const std::wstring& entryPoint) {
    return LoadShaderInternal(
        filePath, profile, logStream, entryPoint, true);
}

Microsoft::WRL::ComPtr<IDxcBlob> ShaderManager::LoadShaderInternal(
    const std::wstring& filePath,
    const std::wstring& profile,
    std::ostream& logStream,
    const std::wstring& entryPoint,
    bool forceReload) {
    std::scoped_lock lock(mutex_);
    if (filePath.empty() || profile.empty() ||
        (entryPoint.empty() && !profile.starts_with(L"lib_"))) {
        return {};
    }
    ShaderKey key{ ResolveShaderPath(filePath), profile, entryPoint };
    const auto cached = shaderCache_.find(key);
    if (!forceReload && cached != shaderCache_.end()) {
        return cached->second;
    }
#ifndef USE_IMGUI
    // Only a shipped game trusts the cache. During development it could hide an edited shader.
    if (!cacheRecording) {
        std::ifstream file(CachePath(key), std::ios::binary);
        if (file) {
            std::vector<uint8_t> code{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            if (!code.empty()) {
                Microsoft::WRL::ComPtr<IDxcBlob> shader;
                shader.Attach(new CachedShaderBlob(std::move(code)));
                shaderCache_[key] = shader;
                return shader;
            }
        }
    }
#endif
    if (dxcUtils_ == nullptr) {
        DX12Utility::Log(logStream, DX12Utility::ConvertString(std::format(
            L"Shader is not in the cache and no compiler is present: {}", key.filePath)));
        return cached != shaderCache_.end() ? cached->second : Microsoft::WRL::ComPtr<IDxcBlob>{};
    }
    auto shader = CompileShader(key, logStream);
    if (shader != nullptr) {
        if (cacheRecording) {
            const auto path = CachePath(key);
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            file.write(static_cast<const char*>(shader->GetBufferPointer()),
                       static_cast<std::streamsize>(shader->GetBufferSize()));
        }
        shaderCache_[key] = shader;
        return shader;
    }
    if (forceReload) {
        return {};
    }
    return cached != shaderCache_.end()
        ? cached->second
        : Microsoft::WRL::ComPtr<IDxcBlob>{};
}

Microsoft::WRL::ComPtr<IDxcBlob> ShaderManager::CompileShader(
    const ShaderKey& key,
    std::ostream& logStream) {
    DX12Utility::Log(
        logStream,
        DX12Utility::ConvertString(std::format(
            L"Begin shader compile, path:{}, profile:{}, entry:{}",
            key.filePath, key.profile, key.entryPoint)));
    Microsoft::WRL::ComPtr<IDxcBlobEncoding> source;
    HRESULT result =
        dxcUtils_->LoadFile(key.filePath.c_str(), nullptr, &source);
    if (FAILED(result) || source == nullptr) {
        DX12Utility::Log(logStream, "Failed to load HLSL file.");
        return {};
    }
    DxcBuffer buffer{
        source->GetBufferPointer(),
        source->GetBufferSize(),
        DXC_CP_UTF8
    };
    const std::wstring includeDirectory =
        std::filesystem::path(key.filePath).parent_path().wstring();
    std::vector<std::wstring> argumentStorage{key.filePath,     L"-T",  key.profile, L"-I",
                                              includeDirectory, L"-HV", L"2021",     L"-Zpr"};
    if (!key.profile.starts_with(L"lib_")) {
        argumentStorage.push_back(L"-E");
        argumentStorage.push_back(key.entryPoint);
    }
#ifdef _DEBUG
    argumentStorage.insert(
        argumentStorage.end(), { L"-Zi", L"-Qembed_debug", L"-Od" });
#else
    argumentStorage.push_back(L"-O3");
#endif
    std::vector<LPCWSTR> arguments;
    for (const auto& argument : argumentStorage) {
        arguments.push_back(argument.c_str());
    }
    Microsoft::WRL::ComPtr<IDxcResult> compileResult;
    result = dxcCompiler_->Compile(
        &buffer,
        arguments.data(),
        static_cast<uint32_t>(arguments.size()),
        includeHandler_.Get(),
        IID_PPV_ARGS(&compileResult));
    if (FAILED(result) || compileResult == nullptr) {
        return {};
    }
    Microsoft::WRL::ComPtr<IDxcBlobUtf8> diagnostics;
    compileResult->GetOutput(
        DXC_OUT_ERRORS, IID_PPV_ARGS(&diagnostics), nullptr);
    if (diagnostics != nullptr && diagnostics->GetStringLength() > 0) {
        DX12Utility::Log(logStream, diagnostics->GetStringPointer());
    }
    HRESULT status = E_FAIL;
    if (FAILED(compileResult->GetStatus(&status)) || FAILED(status)) {
        DX12Utility::Log(logStream, "Shader compile failed.");
        return {};
    }
    Microsoft::WRL::ComPtr<IDxcBlob> shader;
    if (FAILED(compileResult->GetOutput(
            DXC_OUT_OBJECT, IID_PPV_ARGS(&shader), nullptr))) {
        return {};
    }
    DX12Utility::Log(logStream, "Shader compile succeeded.");
    return shader;
}

void ShaderManager::SetMaterialPipelineTemplate(
    ID3D12Device* device,
    ID3D12RootSignature* rootSignature,
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC& pipelineTemplate) {
    std::scoped_lock lock(mutex_);
    device_ = device;
    materialRootSignature_ = rootSignature;
    materialPipelineTemplate_ = pipelineTemplate;
    materialPipelineTemplate_.pRootSignature = materialRootSignature_.Get();
    materialPipelineTemplate_.VS = {};
    materialPipelineTemplate_.PS = {};
    materialInputElements_.assign(
        pipelineTemplate.InputLayout.pInputElementDescs,
        pipelineTemplate.InputLayout.pInputElementDescs +
            pipelineTemplate.InputLayout.NumElements);
    materialPipelineTemplate_.InputLayout = {
        materialInputElements_.data(),
        static_cast<UINT>(materialInputElements_.size())
    };
}

bool ShaderManager::LoadShaderDefinition(
    const std::filesystem::path& jsonPath,
    std::ostream& logStream,
    bool forceReload) {
    ParsedDefinition definition;
    std::string error;
    if (!ParseDefinition(jsonPath, definition, error)) {
        lastError_ = error;
        DX12Utility::Log(logStream, error);
        return false;
    }
    return BuildMaterialPipeline(definition, definition.jsonPath, logStream, forceReload, true);
}

bool ShaderManager::RegisterMaterialShader(const MaterialShaderDefinition& definition,
                                           std::ostream& logStream, bool replaceExisting) {
    return BuildMaterialPipeline(definition, {}, logStream, replaceExisting, replaceExisting);
}

bool ShaderManager::BuildMaterialPipeline(MaterialShaderDefinition definition,
                                          const std::filesystem::path& jsonPath,
                                          std::ostream& logStream, bool forceReload,
                                          bool replaceExisting) {
    std::string error;
    if (!ValidateMaterialShader(definition, error)) {
        lastError_ = definition.name + ": " + error;
        DX12Utility::Log(logStream, lastError_);
        return false;
    }
    const auto source = jsonPath.empty()
                            ? std::filesystem::path{}
                            : std::filesystem::path(ResolveShaderPath(jsonPath.wstring()));
    {
        std::scoped_lock lock(mutex_);
        auto found = materialShaders_.find(definition.name);
        if (found != materialShaders_.end() &&
            (!replaceExisting || found->second.jsonPath != source)) {
            lastError_ =
                "Material shader name is already registered by another source: " + definition.name;
            DX12Utility::Log(logStream, lastError_);
            return false;
        }
    }
    definition.vertexShaderPath = ResolveShaderPath(definition.vertexShaderPath.wstring());
    definition.pixelShaderPath = ResolveShaderPath(definition.pixelShaderPath.wstring());
    if (!definition.shadowPixelPath.empty())
        definition.shadowPixelPath = ResolveShaderPath(definition.shadowPixelPath.wstring());
    if (jsonPath.empty()) {
        for (auto& parameter : definition.parameters)
            if (parameter.id.empty())
                parameter.id = parameter.name;
        if ((definition.metadata.vertexDeformed || definition.metadata.alphaClip) &&
            definition.shadowPixelPath.empty()) {
            lastError_ = "Deformed/alpha-clipped code materials require a shadow pixel shader: " +
                         definition.name;
            DX12Utility::Log(logStream, lastError_);
            return false;
        }
    }
    if (device_ == nullptr || materialRootSignature_ == nullptr) {
        lastError_ = "Material pipeline template is not configured.";
        return false;
    }

    std::ostringstream compileLog;
    auto vertexShader =
        forceReload ? ReloadShader(definition.vertexShaderPath.wstring(), definition.vertexProfile,
                                   compileLog, definition.vertexEntry)
                    : LoadShader(definition.vertexShaderPath.wstring(), definition.vertexProfile,
                                 compileLog, definition.vertexEntry);
    auto pixelShader =
        forceReload ? ReloadShader(definition.pixelShaderPath.wstring(), definition.pixelProfile,
                                   compileLog, definition.pixelEntry)
                    : LoadShader(definition.pixelShaderPath.wstring(), definition.pixelProfile,
                                 compileLog, definition.pixelEntry);
    logStream << compileLog.str();
    if (vertexShader == nullptr || pixelShader == nullptr) {
        lastError_ =
            "Shader definition compile failed: " + definition.name + "\n" + compileLog.str();
        return false;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc =
        materialPipelineTemplate_;
    pipelineDesc.pRootSignature = materialRootSignature_.Get();
    pipelineDesc.InputLayout = {
        materialInputElements_.data(),
        static_cast<UINT>(materialInputElements_.size())
    };
    pipelineDesc.VS = {
        vertexShader->GetBufferPointer(), vertexShader->GetBufferSize()
    };
    pipelineDesc.PS = {
        pixelShader->GetBufferPointer(), pixelShader->GetBufferSize()
    };
    pipelineDesc.RasterizerState.CullMode =
        ParseCullMode(definition.cull);
    pipelineDesc.DepthStencilState.DepthEnable =
        definition.depthTest ? TRUE : FALSE;
    pipelineDesc.DepthStencilState.DepthWriteMask =
        definition.depthWrite
        ? D3D12_DEPTH_WRITE_MASK_ALL
        : D3D12_DEPTH_WRITE_MASK_ZERO;
    pipelineDesc.BlendState =
        DX12Utility::CreateBlendDesc(definition.blendMode);

    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState;
    const HRESULT result = device_->CreateGraphicsPipelineState(
        &pipelineDesc, IID_PPV_ARGS(&pipelineState));
    if (FAILED(result)) {
        lastError_ = std::format(
            "Failed to create material PSO '{}'. HRESULT=0x{:08X}",
            definition.name,
            static_cast<unsigned long>(result));
        DX12Utility::Log(logStream, lastError_);
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D12PipelineState> shadowPipeline;
    if (!definition.shadowPixelPath.empty()) {
        std::ostringstream shadowLog;
        auto ps = ReloadShader(definition.shadowPixelPath.wstring(), L"ps_6_0", shadowLog);
        logStream << shadowLog.str();
        if (!ps) {
            lastError_ = "Shadow shader failed: " + definition.name + "\n" + shadowLog.str();
            return false;
        }
        auto desc = pipelineDesc;
        desc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        desc.NumRenderTargets = 0;
        for (auto& format : desc.RTVFormats)
            format = DXGI_FORMAT_UNKNOWN;
        desc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        desc.DepthStencilState.DepthEnable = TRUE;
        desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        desc.RasterizerState.DepthBias = 500;
        desc.RasterizerState.SlopeScaledDepthBias = 1;
        if (FAILED(device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&shadowPipeline)))) {
            lastError_ = "Graph shadow PSO failed: " + definition.name;
            return false;
        }
    }
    std::set<std::filesystem::path> dependencyPaths;
    if (!source.empty())
        dependencyPaths.insert(source);
    if (!definition.shadowPixelPath.empty())
        CollectDependenciesRecursive(definition.shadowPixelPath, dependencyPaths);
    CollectDependenciesRecursive(
        definition.vertexShaderPath, dependencyPaths);
    CollectDependenciesRecursive(
        definition.pixelShaderPath, dependencyPaths);
    std::vector<DependencyStamp> dependencies;
    for (const auto& path : dependencyPaths) {
        std::error_code timeError;
        dependencies.push_back({
            path, std::filesystem::last_write_time(path, timeError)
        });
    }

    std::scoped_lock lock(mutex_);
    auto existing = materialShaders_.find(definition.name);
    uint64_t generation = 1;
    if (existing != materialShaders_.end()) {
        generation = existing->second.generation + 1;
        if (existing->second.shadowPipeline)
            retiredPipelineStates_.push_back({existing->second.shadowPipeline, 0});
        if (existing->second.pipelineState != nullptr) {
            retiredPipelineStates_.push_back({existing->second.pipelineState, 0});
        }
    }
    MaterialShaderRecord record{};
    record.name = definition.name;
    record.shadowPipeline = shadowPipeline;
    record.metadata = definition.metadata;
    record.jsonPath = source;
    if (source.empty())
        record.codeDefinition = definition;
    record.vertexShaderPath = definition.vertexShaderPath;
    record.pixelShaderPath = definition.pixelShaderPath;
    record.vertexProfile = definition.vertexProfile;
    record.pixelProfile = definition.pixelProfile;
    record.vertexEntry = definition.vertexEntry;
    record.pixelEntry = definition.pixelEntry;
    record.parameters = std::move(definition.parameters);
    record.dependencies = std::move(dependencies);
    record.pipelineState = std::move(pipelineState);
    record.generation = generation;
    materialShaders_[record.name] = std::move(record);
    lastError_.clear();
    DX12Utility::Log(
        logStream,
        "Material shader loaded: " + definition.name);
    return true;
}

size_t ShaderManager::LoadShaderDefinitions(const std::filesystem::path& directory,
                                            std::ostream& logStream, bool watchNewFiles) {
    std::error_code error;
    if (!std::filesystem::exists(directory, error)) {
        DX12Utility::Log(
            logStream,
            "Shader definition directory does not exist: " +
                PathToUtf8(directory));
        return 0;
    }
    const auto canonicalDirectory =
        std::filesystem::weakly_canonical(directory, error);
    const auto resolvedDirectory =
        !error ? canonicalDirectory : directory.lexically_normal();
    {
        std::scoped_lock lock(mutex_);
        if (watchNewFiles && std::ranges::find(definitionDirectories_, resolvedDirectory) ==
                                 definitionDirectories_.end()) {
            definitionDirectories_.push_back(resolvedDirectory);
        }
    }
    size_t loadedCount = 0;
    for (const auto& entry :
        std::filesystem::recursive_directory_iterator(
            resolvedDirectory, error)) {
        if (error || !entry.is_regular_file()) {
            continue;
        }
        const std::string fileName =
            PathToUtf8(entry.path().filename());
        if (fileName.ends_with(".shader.json") &&
            LoadShaderDefinition(entry.path(), logStream)) {
            ++loadedCount;
        }
    }
    return loadedCount;
}

void ShaderManager::UpdateHotReload(std::ostream& logStream) {
    const auto now = std::chrono::steady_clock::now();
    if (lastHotReloadCheck_.time_since_epoch().count() != 0 &&
        now - lastHotReloadCheck_ < std::chrono::milliseconds(500)) {
        return;
    }
    lastHotReloadCheck_ = now;

    std::vector<std::filesystem::path> changedDefinitions;
    std::vector<MaterialShaderDefinition> changedCode;
    std::vector<std::filesystem::path> directories;
    std::set<std::filesystem::path> knownDefinitions;
    {
        std::scoped_lock lock(mutex_);
        directories = definitionDirectories_;
        for (const auto& [name, record] : materialShaders_) {
            if (!record.jsonPath.empty()) {
                std::error_code canonicalError;
                const auto canonicalPath =
                    std::filesystem::weakly_canonical(record.jsonPath, canonicalError);
                knownDefinitions.insert(!canonicalError ? canonicalPath
                                                        : record.jsonPath.lexically_normal());
            }
            bool changed = false;
            for (const DependencyStamp& dependency : record.dependencies) {
                std::error_code error;
                const auto writeTime = std::filesystem::last_write_time(
                    dependency.path, error);
                if (error || writeTime != dependency.writeTime) {
                    changed = true;
                    break;
                }
            }
            if (changed) {
                if (record.jsonPath.empty())
                    changedCode.push_back(record.codeDefinition);
                else
                    changedDefinitions.push_back(record.jsonPath);
            }
        }
    }
    std::vector<std::filesystem::path> newDefinitions;
    for (const auto& directory : directories) {
        std::error_code scanError;
        for (const auto& entry :
            std::filesystem::recursive_directory_iterator(
                directory, scanError)) {
            if (scanError || !entry.is_regular_file()) {
                continue;
            }
            const std::string fileName =
                PathToUtf8(entry.path().filename());
            if (!fileName.ends_with(".shader.json")) {
                continue;
            }
            std::error_code canonicalError;
            const auto canonicalPath = std::filesystem::weakly_canonical(
                entry.path(), canonicalError);
            const auto resolvedPath = !canonicalError
                ? canonicalPath : entry.path().lexically_normal();
            if (!knownDefinitions.contains(resolvedPath)) {
                newDefinitions.push_back(resolvedPath);
            }
        }
    }
    for (const auto& path : newDefinitions) {
        DX12Utility::Log(
            logStream,
            "Discovered new shader definition: " + PathToUtf8(path));
        LoadShaderDefinition(path, logStream);
    }
    for (const auto& definition : changedCode) {
        if (!RegisterMaterialShader(definition, logStream, true))
            DX12Utility::Log(logStream,
                             "Code shader hot reload failed; previous PSO remains active.");
    }
    for (const auto& path : changedDefinitions) {
        DX12Utility::Log(
            logStream,
            "Hot reloading shader definition: " + PathToUtf8(path));
        if (!LoadShaderDefinition(path, logStream, true)) {
            DX12Utility::Log(
                logStream,
                "Hot reload failed; previous PSO remains active.");
        }
    }
}

ID3D12PipelineState* ShaderManager::GetMaterialPipelineState(
    const std::string& shaderName) const {
    std::scoped_lock lock(mutex_);
    const auto shader = materialShaders_.find(shaderName);
    return shader != materialShaders_.end()
        ? shader->second.pipelineState.Get() : nullptr;
}

std::vector<ShaderParameterDefinition>
ShaderManager::GetParameterDefinitions(
    const std::string& shaderName) const {
    std::scoped_lock lock(mutex_);
    const auto shader = materialShaders_.find(shaderName);
    return shader != materialShaders_.end()
        ? shader->second.parameters
        : std::vector<ShaderParameterDefinition>{};
}

std::vector<std::string> ShaderManager::GetShaderNames() const {
    std::scoped_lock lock(mutex_);
    std::vector<std::string> names;
    names.reserve(materialShaders_.size());
    for (const auto& [name, record] : materialShaders_) {
        if (!record.metadata.preview)
            names.push_back(name);
    }
    std::ranges::sort(names);
    return names;
}

uint64_t ShaderManager::GetShaderGeneration(
    const std::string& shaderName) const {
    std::scoped_lock lock(mutex_);
    const auto shader = materialShaders_.find(shaderName);
    return shader != materialShaders_.end()
        ? shader->second.generation : 0;
}

void ShaderManager::ClearCache() {
    std::scoped_lock lock(mutex_);
    shaderCache_.clear();
}

size_t ShaderManager::GetCachedShaderCount() const {
    std::scoped_lock lock(mutex_);
    return shaderCache_.size();
}

bool ShaderManager::IsInitialized() const {
    std::scoped_lock lock(mutex_);
    return dxcUtils_ != nullptr &&
        dxcCompiler_ != nullptr &&
        includeHandler_ != nullptr;
}

size_t ShaderManager::ShaderKeyHash::operator()(
    const ShaderKey& key) const {
    const std::hash<std::wstring> hasher;
    size_t result = hasher(key.filePath);
    result ^= hasher(key.profile) +
        0x9e3779b9u + (result << 6) + (result >> 2);
    result ^= hasher(key.entryPoint) +
        0x9e3779b9u + (result << 6) + (result >> 2);
    return result;
}

void ShaderManager::ReleaseRetiredStates(uint64_t submitted, uint64_t completed) {
    std::scoped_lock lock(mutex_);
    for (auto& state : retiredPipelineStates_)
        if (!state.fence)
            state.fence = submitted;
    std::erase_if(retiredPipelineStates_,
                  [&](const auto& state) { return state.fence <= completed; });
}

ShaderMaterialMetadata ShaderManager::GetMaterialMetadata(const std::string& name) const {
    std::scoped_lock lock(mutex_);
    auto i = materialShaders_.find(name);
    return i == materialShaders_.end() ? ShaderMaterialMetadata{} : i->second.metadata;
}
ID3D12PipelineState* ShaderManager::GetShadowPipelineState(const std::string& name) const {
    std::scoped_lock lock(mutex_);
    auto i = materialShaders_.find(name);
    return i == materialShaders_.end() ? nullptr : i->second.shadowPipeline.Get();
}

void ShaderManager::WatchDirectory(const std::filesystem::path& directory) {
    std::error_code error;
    const auto path = std::filesystem::weakly_canonical(directory, error);
    if (error)
        return;
    std::scoped_lock lock(mutex_);
    if (std::find(definitionDirectories_.begin(), definitionDirectories_.end(), path) ==
        definitionDirectories_.end())
        definitionDirectories_.push_back(path);
}

std::filesystem::path ShaderManager::MaterialDefinitionPath(const std::string& name) const {
    std::scoped_lock lock(mutex_);
    auto p = materialShaders_.find(name);
    return p == materialShaders_.end() ? std::filesystem::path{} : p->second.jsonPath;
}
