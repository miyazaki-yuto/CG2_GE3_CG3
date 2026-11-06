#include "ControllerSettings.h"
#include "VisualScriptJson.h"
#include <cmath>
#include <stdexcept>
namespace {
using namespace VisualScriptJson;
template <class T> JsonValue Encode(const T& value) {
    auto json = Object();
    json.object["version"] = Number(1);
    for (const auto& f : T::Floats())
        json.object[f.id] = Number(value.*f.member);
    for (const auto& f : T::Bools())
        json.object[f.id] = Boolean(value.*f.member);
    return json;
}
template <class T> bool Valid(const T& value, std::string& error) {
    for (const auto& f : T::Floats()) {
        const auto n = value.*f.member;
        if (!std::isfinite(n) || n < f.minimum || n > f.maximum) {
            error = std::string(f.label) + "が範囲外です。";
            return false;
        }
    }
    return true;
}
int Integer(const JsonValue& json, const char* key, int fallback, int min, int max) {
    const auto* p = json.Find(key);
    if (!p)
        return fallback;
    if (p->type != JsonValue::Type::Number || p->number < min || p->number > max ||
        std::floor(p->number) != p->number)
        throw std::runtime_error(std::string("設定値が不正です: ") + key);
    return static_cast<int>(p->number);
}
template <class T> void Decode(const JsonValue& json, T& result) {
    if (json.type != JsonValue::Type::Object)
        throw std::runtime_error("設定はJSONオブジェクトで指定してください。");
    Integer(json, "version", 1, 1, 1);
    for (const auto& f : T::Floats())
        if (const auto* p = json.Find(f.id)) {
            if (p->type != JsonValue::Type::Number)
                throw std::runtime_error(std::string(f.id) + "は数値です。");
            result.*f.member = static_cast<float>(p->number);
        }
    for (const auto& f : T::Bools())
        if (const auto* p = json.Find(f.id)) {
            if (p->type != JsonValue::Type::Boolean)
                throw std::runtime_error(std::string(f.id) + "はboolです。");
            result.*f.member = p->boolean;
        }
}
} // namespace
#define MOTOR_FLOAT(id, initial, low, high, step, label, cat, tip)                                 \
    ControllerFloatField<CharacterMotorSettings>{                                                  \
        #id, label, cat, tip, &CharacterMotorSettings::id, low, high, step},
#define MOTOR_BOOL(id, initial, label, cat, tip)                                                   \
    ControllerBoolField<CharacterMotorSettings>{#id, label, cat, tip, &CharacterMotorSettings::id},
std::span<const ControllerFloatField<CharacterMotorSettings>> CharacterMotorSettings::Floats() {
    static const ControllerFloatField<CharacterMotorSettings> fields[] = {
        MOTOR_FLOATS(MOTOR_FLOAT)};
    return fields;
}
std::span<const ControllerBoolField<CharacterMotorSettings>> CharacterMotorSettings::Bools() {
    static const ControllerBoolField<CharacterMotorSettings> fields[] = {MOTOR_BOOLS(MOTOR_BOOL)};
    return fields;
}
#define CAMERA_FLOAT(id, initial, low, high, step, label, cat, tip)                                \
    ControllerFloatField<PlayerCameraSettings>{#id, label, cat, tip, &PlayerCameraSettings::id,    \
                                               low, high,  step},
#define CAMERA_BOOL(id, initial, label, cat, tip)                                                  \
    ControllerBoolField<PlayerCameraSettings>{#id, label, cat, tip, &PlayerCameraSettings::id},
std::span<const ControllerFloatField<PlayerCameraSettings>> PlayerCameraSettings::Floats() {
    static const ControllerFloatField<PlayerCameraSettings> fields[] = {
        CAMERA_FLOATS(CAMERA_FLOAT)};
    return fields;
}
std::span<const ControllerBoolField<PlayerCameraSettings>> PlayerCameraSettings::Bools() {
    static const ControllerBoolField<PlayerCameraSettings> fields[] = {CAMERA_BOOLS(CAMERA_BOOL)};
    return fields;
}
bool CharacterMotorSettings::Validate(std::string& error) const {
    if (!Valid(*this, error))
        return false;
    if (plane < 0 || plane > 1 || reference < 0 || reference > 2 || extraJumps < 0 ||
        extraJumps > 8) {
        error = "移動平面・移動基準・空中ジャンプ回数が不正です。";
        return false;
    }
    error.clear();
    return true;
}
bool PlayerCameraSettings::Validate(std::string& error) const {
    if (!Valid(*this, error))
        return false;
    if (mode < 0 || mode > 3 || minPitch > maxPitch || minX > maxX || minY > maxY || minZ > maxZ) {
        error = "カメラの種類または範囲の大小関係が不正です。";
        return false;
    }
    error.clear();
    return true;
}
std::string CharacterMotorSettings::ToJson() const {
    auto j = Encode(*this);
    j.object["plane"] = Number(plane);
    j.object["reference"] = Number(reference);
    j.object["extraJumps"] = Number(extraJumps);
    return Dump(j);
}
std::string PlayerCameraSettings::ToJson() const {
    auto j = Encode(*this);
    j.object["mode"] = Number(mode);
    return Dump(j);
}
bool CharacterMotorSettings::FromJson(const std::string& text, CharacterMotorSettings& out,
                                      std::string& error) {
    try {
        JsonValue j;
        if (!JsonParser(text).Parse(j, error))
            return false;
        CharacterMotorSettings result;
        Decode(j, result);
        result.plane = Integer(j, "plane", 1, 0, 1);
        result.reference = Integer(j, "reference", 0, 0, 2);
        result.extraJumps = Integer(j, "extraJumps", 0, 0, 8);
        if (!result.Validate(error))
            return false;
        out = result;
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
bool PlayerCameraSettings::FromJson(const std::string& text, PlayerCameraSettings& out,
                                    std::string& error) {
    try {
        JsonValue j;
        if (!JsonParser(text).Parse(j, error))
            return false;
        PlayerCameraSettings result;
        Decode(j, result);
        result.mode = Integer(j, "mode", 2, 0, 3);
        if (!result.Validate(error))
            return false;
        out = result;
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
