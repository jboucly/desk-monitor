// Screen languages: the current language and the translated strings of protocol/i18n/screen.json.
#pragma once

#include <cstdint>
#include <string>

#include "dm/strings.h"

namespace dm::i18n {

/**
 * @description Languages of the screen, in the column order of the generated tables.
 */
enum class Lang : uint8_t { Fr = 0, En = 1 };

/**
 * @description Language used when the settings do not name one: DM_DEFAULT_LANGUAGE at build time.
 */
Lang default_language();

/**
 * @description Parses a language code ("fr", "en").
 * @param code Code as stored in settings.json.
 * @param out Receives the language when the code is known.
 * @returns False for an unknown code.
 */
bool parse(const std::string &code, Lang &out);

/**
 * @description Code of a language ("fr", "en").
 */
const char *code(Lang lang);

/**
 * @description Sets the language of every string returned from now on. Safe from any thread:
 * already built labels keep their text until the UI is rebuilt (App::relocalize).
 */
void set_language(Lang lang);

/**
 * @description Current language.
 */
Lang language();

}  // namespace dm::i18n

namespace dm {

/**
 * @description Translated string in the current language. The pointer stays valid forever (flash).
 * @param id Generated id of a key of protocol/i18n/screen.json.
 */
const char *tr(Str id);

/**
 * @description Translated printf format in the current language, filled with the arguments.
 * gen_i18n.mjs checks that every language uses the same conversions in the same order.
 * @param id Generated id of a key whose text is a printf format.
 */
std::string trf(Str id, ...);

}  // namespace dm
