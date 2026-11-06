#pragma once
#include <string>
#include <vector>
#include <cstddef>
struct ImGuiInputTextCallbackData;
class ShaderCodeEditor {
  public:
    enum class Kind {
        Plain,
        Keyword,
        Type,
        Number,
        String,
        Comment,
        Function,
        Preprocessor,
        Parameter
    };
    struct Token {
        size_t begin = 0, end = 0;
        Kind kind = Kind::Plain;
    };
    struct Result {
        bool changed = false, activated = false, deactivated = false;
        int line = 1, column = 1;
    };
    static std::vector<Token> Tokenize(const std::string& text,
                                       const std::vector<std::string>& symbols = {});
    static std::vector<std::string> Completions(const std::string& prefix,
                                                const std::vector<std::string>& symbols,
                                                const std::string& body = {});
    Result Draw(const char* label, std::string& text, const std::vector<std::string>& symbols,
                const std::string& document, float height = 260);
    void DrawReadOnly(const char* label, const std::string& text, float height = 260);
    void RequestLine(int line) {
        requestedLine_ = line;
        errorLine_ = line;
    }

  private:
    static int Callback(ImGuiInputTextCallbackData* data);
    std::string document_, cached_, pendingWord_, prefix_;
    std::vector<Token> tokens_;
    std::vector<std::string> symbols_, matches_;
    int cursor_ = 0, wordBegin_ = 0, wordEnd_ = 0, requestedLine_ = 0, errorLine_ = 0;
    bool requestCompletion_ = false, showCompletion_ = false, refocus_ = false;
};
