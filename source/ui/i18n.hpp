#pragma once

#include <string>
#include <vector>

namespace ui {

struct Language {
    std::string code;  // "en", "es", "ja", ...
    std::string name;  // in the language itself
};

// Finds the translations in dir/lang. Each is a JSON object mapping English text to the
// translation, plus "_name" with the language's own name.
void initLanguages(const std::string& dir);

// English first, then the translations found by initLanguages.
const std::vector<Language>& languages();

// Switches to a language code, or "system" for the console language. Unknown codes fall back to English.
void setLanguage(const std::string& code);
const std::string& currentLanguage();

// Translation of an English UI string, or the string itself when there is none.
// Returned pointers stay valid for the life of the app.
const char* tr(const char* english);

} // namespace ui
