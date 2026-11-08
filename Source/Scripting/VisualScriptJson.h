#pragma once
// Small strict JSON reader/writer shared by the authoring protocol and graph files.
#include <map>
#include <vector>
#include <string>
#include <sstream>
#include <iomanip>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <charconv>
#include <stdexcept>
#include <cstdint>
#include <utility>
namespace VisualScriptJson {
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
    std::map<std::string, JsonValue> object;
    bool operator==(const JsonValue&) const = default;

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
        if (text_.size() > 16u * 1024u * 1024u) { error = "JSON exceeds 16 MiB."; return false; }
        if (text_.starts_with("\xef\xbb\xbf")) { position_ = 3; }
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
        } else if (codePoint <= 0xffff) {
            result.push_back(static_cast<char>(0xe0 | (codePoint >> 12)));
            result.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3f)));
            result.push_back(static_cast<char>(0x80 | (codePoint & 0x3f)));
        } else {
            result.push_back(static_cast<char>(0xf0 | (codePoint >> 18)));
            result.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3f)));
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
                if (codePoint >= 0xd800 && codePoint <= 0xdbff) {
                    if (!Consume('\\') || !Consume('u')) { SetError("Missing low surrogate."); return false; }
                    uint32_t low = 0;
                    if (!ParseHex4(low) || low < 0xdc00 || low > 0xdfff) { SetError("Invalid low surrogate."); return false; }
                    codePoint = 0x10000 + ((codePoint - 0xd800) << 10) + low - 0xdc00;
                } else if (codePoint >= 0xdc00 && codePoint <= 0xdfff) { SetError("Unexpected low surrogate."); return false; }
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
        double value = 0;
        const auto parsed = std::from_chars(numberText.data(),numberText.data()+numberText.size(),value,std::chars_format::general);
        if (parsed.ec != std::errc{} || parsed.ptr != numberText.data()+numberText.size() || !std::isfinite(value)) {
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
            if (!result.object.emplace(std::move(key),std::move(value)).second) { SetError("Duplicate JSON key."); return false; }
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
inline JsonValue Object() { JsonValue v; v.type=JsonValue::Type::Object; return v; }
inline JsonValue Array() { JsonValue v; v.type=JsonValue::Type::Array; return v; }
inline JsonValue String(const std::string& s) { JsonValue v; v.type=JsonValue::Type::String; v.string=s; return v; }
inline JsonValue Number(double n) { JsonValue v; v.type=JsonValue::Type::Number; v.number=n; return v; }
inline JsonValue Boolean(bool b) { JsonValue v; v.type=JsonValue::Type::Boolean; v.boolean=b; return v; }
inline void Quote(std::ostream& out,const std::string& text) {
    static constexpr char hex[]="0123456789abcdef"; out.put(34);
    for(unsigned char c:text) {
        if(c==34||c==92) { out.put(92); out.put(static_cast<char>(c)); }
        else if(c<0x20) { out.put(92); out<<"u00"<<hex[c>>4]<<hex[c&15]; }
        else { out.put(static_cast<char>(c)); }
    }
    out.put(34);
}
inline void Write(std::ostream& out,const JsonValue& v,int indent=0,bool pretty=false) {
    const auto newline=[&](int depth) {if(pretty){out<<'\n'<<std::string(static_cast<size_t>(depth),' ');}};
    switch(v.type) {
    case JsonValue::Type::Null:out<<"null";break;
    case JsonValue::Type::Boolean:out<<(v.boolean?"true":"false");break;
    case JsonValue::Type::Number:if(!std::isfinite(v.number))throw std::runtime_error("Non-finite JSON number.");out<<std::setprecision(17)<<v.number;break;
    case JsonValue::Type::String:Quote(out,v.string);break;
    case JsonValue::Type::Array: {
        out<<'[';bool first=true;for(const auto& item:v.array){if(!first)out<<',';newline(indent+2);Write(out,item,indent+2,pretty);first=false;}if(!first)newline(indent);out<<']';break;
    }
    case JsonValue::Type::Object: {
        out<<'{';bool first=true;for(const auto& [key,item]:v.object){if(!first)out<<',';newline(indent+2);Quote(out,key);out<<(pretty?": ":":");Write(out,item,indent+2,pretty);first=false;}if(!first)newline(indent);out<<'}';break;
    }
    }
}
inline std::string Dump(const JsonValue& v,bool pretty=false) {std::ostringstream out;out.imbue(std::locale::classic());Write(out,v,0,pretty);return out.str();}
} // namespace VisualScriptJson
