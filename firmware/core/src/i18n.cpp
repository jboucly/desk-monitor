#include "dm/i18n.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#ifndef DM_DEFAULT_LANGUAGE
#define DM_DEFAULT_LANGUAGE "fr"
#endif

namespace dm {

namespace {

// Generated tables: one array per language, indexed by Str (const, so they stay in flash)
#include "generated/strings.inc"

const char *const *const TABLES[] = {STRINGS_FR, STRINGS_EN};
const char *const CODES[] = {"fr", "en"};

std::atomic<uint8_t> current{static_cast<uint8_t>(i18n::default_language())};

}  // namespace

namespace i18n {

Lang default_language() {
  Lang lang = Lang::Fr;
  parse(DM_DEFAULT_LANGUAGE, lang);
  return lang;
}

bool parse(const std::string &code, Lang &out) {
  for (size_t i = 0; i < sizeof CODES / sizeof CODES[0]; i++) {
    if (code == CODES[i]) {
      out = static_cast<Lang>(i);
      return true;
    }
  }
  return false;
}

const char *code(Lang lang) { return CODES[static_cast<uint8_t>(lang)]; }

void set_language(Lang lang) { current.store(static_cast<uint8_t>(lang)); }

Lang language() { return static_cast<Lang>(current.load()); }

}  // namespace i18n

const char *tr(Str id) { return TABLES[current.load()][static_cast<uint16_t>(id)]; }

std::string trf(Str id, ...) {
  const char *format = tr(id);
  va_list args;
  va_start(args, id);
  va_list copy;
  va_copy(copy, args);
  char small[128];
  const int len = vsnprintf(small, sizeof small, format, args);
  va_end(args);
  std::string out;
  if (len < 0) {
    out = format;
  } else if (static_cast<size_t>(len) < sizeof small) {
    out.assign(small, len);
  } else {
    // Longer than the stack buffer: format again into the string itself
    out.resize(len);
    vsnprintf(&out[0], len + 1, format, copy);
  }
  va_end(copy);
  return out;
}

}  // namespace dm
