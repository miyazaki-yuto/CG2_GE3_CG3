#include "Localization.h"

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

namespace {
constexpr size_t kMaximumFileSize = 16u * 1024u * 1024u;

std::string Utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

bool ReadFile(const std::filesystem::path& file, std::string& text, std::string& error) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    if (ec || size > kMaximumFileSize) {
        error = Utf8(file.filename()) + ": 読めないか、大きすぎます。";
        return false;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        error = Utf8(file.filename()) + ": 開けません。";
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    text = buffer.str();
    return true;
}

std::vector<std::filesystem::path> CsvFiles(const std::filesystem::path& directory) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(directory, ec), end; it != end && !ec; it.increment(ec)) {
        if (it->is_regular_file(ec) && it->path().extension() == ".csv") {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::string Trim(std::string text) {
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.pop_back();
    }
    size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t')) {
        ++start;
    }
    return text.substr(start);
}
} // namespace

bool Localization::ParseCsv(const std::string& source, Table& table, std::string& error) {
    table.clear();
    // Excel writes UTF-8 CSV with a BOM.
    size_t position = source.rfind("\xEF\xBB\xBF", 0) == 0 ? 3 : 0;
    int line = 1;
    bool firstRow = true;
    while (position < source.size()) {
        const int rowLine = line;
        std::vector<std::string> cells(1);
        std::vector<bool> quotedCell(1, false);
        bool quoted = false, rowEnded = false;
        while (position < source.size() && !rowEnded) {
            const char c = source[position++];
            if (quoted) {
                if (c == '"') {
                    if (position < source.size() && source[position] == '"') {
                        cells.back().push_back('"');
                        ++position;
                    } else {
                        quoted = false;
                    }
                } else {
                    if (c == '\n') {
                        ++line;
                    }
                    // Excel stores a line break inside a cell as CRLF on Windows.
                    if (c != '\r') {
                        cells.back().push_back(c);
                    }
                }
            } else if (c == '"' && Trim(cells.back()).empty()) {
                cells.back().clear();
                quoted = true;
                quotedCell.back() = true;
            } else if (c == ',') {
                cells.emplace_back();
                quotedCell.push_back(false);
            } else if (c == '\n') {
                ++line;
                rowEnded = true;
            } else if (c != '\r') {
                cells.back().push_back(c);
            }
        }
        if (quoted) {
            error = std::to_string(rowLine) + "行目: 閉じていない \" があります。";
            table.clear();
            return false;
        }
        for (size_t i = 0; i < cells.size(); ++i) {
            if (!quotedCell[i]) {
                cells[i] = Trim(cells[i]);
            }
        }
        const std::string key = cells[0];
        const bool header = firstRow && key == "key";
        firstRow = false;
        if (header || (key.empty() && cells.size() == 1) || key.rfind("#", 0) == 0) {
            continue;
        }
        if (key.empty()) {
            error = std::to_string(rowLine) + "行目: キーが空です。";
            table.clear();
            return false;
        }
        if (cells.size() < 2) {
            error = std::to_string(rowLine) + "行目: 「キー,文章」の形にしてください: " + key;
            table.clear();
            return false;
        }
        if (!table.emplace(key, cells[1]).second) {
            error = std::to_string(rowLine) + "行目: キーが重複しています: " + key;
            table.clear();
            return false;
        }
    }
    error.clear();
    return true;
}

bool Localization::LoadDirectory(const std::filesystem::path& directory, std::string& error) {
    std::map<std::string, Table> loaded;
    std::string problems;
    for (const auto& file : CsvFiles(directory)) {
        std::string text, problem;
        Table table;
        if (!ReadFile(file, text, problem) || !ParseCsv(text, table, problem)) {
            problems += Utf8(file.filename()) + ": " + problem + "\n";
            continue;
        }
        loaded.emplace(Utf8(file.stem()), std::move(table));
    }
    tables_ = std::move(loaded);
    defaultLanguage_ = tables_.contains("ja") ? "ja" : tables_.empty() ? std::string{} : tables_.begin()->first;
    if (!tables_.contains(language_)) {
        language_ = defaultLanguage_;
    }
    error = problems;
    return problems.empty();
}

bool Localization::SetLanguage(const std::string& language, std::string& error) {
    if (!tables_.contains(language)) {
        error = "言語ファイルがありません: Resources/Localization/" + language + ".csv";
        return false;
    }
    language_ = language;
    error.clear();
    return true;
}

std::vector<std::string> Localization::Languages() const {
    std::vector<std::string> names;
    for (const auto& [name, table] : tables_) {
        names.push_back(name);
    }
    return names;
}

const std::string& Localization::Translate(const std::string& text) const {
    if (text.empty() || text[0] != '@') {
        return text;
    }
    if (text.size() >= 2 && text[1] == '@') {
        // Callers copy or compare the result before translating anything else.
        static thread_local std::string literal;
        literal.assign(text, 1, std::string::npos);
        return literal;
    }
    const std::string key = text.substr(1);
    for (const std::string* language : {&language_, &defaultLanguage_}) {
        const auto table = tables_.find(*language);
        if (table == tables_.end()) {
            continue;
        }
        const auto row = table->second.find(key);
        if (row != table->second.end()) {
            return row->second;
        }
    }
    return text;
}

std::vector<std::string> Localization::Validate(const std::filesystem::path& directory) {
    std::vector<std::string> problems;
    std::map<std::string, Table> tables;
    std::set<std::string> allKeys;
    for (const auto& file : CsvFiles(directory)) {
        std::string text, problem;
        Table table;
        if (!ReadFile(file, text, problem) || !ParseCsv(text, table, problem)) {
            problems.push_back(Utf8(file.filename()) + ": " + problem);
            continue;
        }
        for (const auto& [key, value] : table) {
            allKeys.insert(key);
        }
        tables.emplace(Utf8(file.filename()), std::move(table));
    }
    for (const auto& [file, table] : tables) {
        for (const auto& key : allKeys) {
            if (!table.contains(key)) {
                problems.push_back(file + ": 他の言語にあるキーがありません: " + key);
            }
        }
    }
    return problems;
}
