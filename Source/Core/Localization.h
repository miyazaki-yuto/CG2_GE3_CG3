#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>

// Text tables in Resources/Localization/<language>.csv, one file per language.
// A UI text starting with @ is a key: "@menu.start" shows that row of the current language.
// "@@" shows a literal @, and a key that exists in no language stays visible as written.
class Localization {
public:
    using Table = std::map<std::string, std::string>;

    // Each row is key,text. Extra columns are ignored, so translators can keep notes there.
    static bool ParseCsv(const std::string& text, Table& table, std::string& error);

    // A missing folder is fine and just means the game is not translated.
    bool LoadDirectory(const std::filesystem::path& directory, std::string& error);
    bool SetLanguage(const std::string& language, std::string& error);
    const std::string& Language() const { return language_; }
    std::vector<std::string> Languages() const;
    bool Empty() const { return tables_.empty(); }

    // The result is valid until the tables change or text is destroyed.
    const std::string& Translate(const std::string& text) const;

    // Problems a team should fix before release, such as keys only one language has.
    static std::vector<std::string> Validate(const std::filesystem::path& directory);

private:
    std::map<std::string, Table> tables_;
    std::string language_;
    std::string defaultLanguage_;
};
