#include "dm/util.h"

#include <cmath>
#include <cstdio>

#include "dm/i18n.h"

namespace dm::util {

const char *weather_text(int code) {
  switch (code) {
    case 0: return tr(Str::weather_clear);
    case 1: return tr(Str::weather_mostly_clear);
    case 2: return tr(Str::weather_partly_cloudy);
    case 3: return tr(Str::weather_overcast);
    case 45: case 48: return tr(Str::weather_fog);
    case 51: case 53: case 55: return tr(Str::weather_drizzle);
    case 56: case 57: return tr(Str::weather_freezing_drizzle);
    case 61: return tr(Str::weather_light_rain);
    case 63: return tr(Str::weather_rain);
    case 65: return tr(Str::weather_heavy_rain);
    case 66: case 67: return tr(Str::weather_freezing_rain);
    case 71: return tr(Str::weather_light_snow);
    case 73: return tr(Str::weather_snow);
    case 75: return tr(Str::weather_heavy_snow);
    case 77: return tr(Str::weather_snow_grains);
    case 80: case 81: return tr(Str::weather_showers);
    case 82: return tr(Str::weather_heavy_showers);
    case 85: case 86: return tr(Str::weather_snow_showers);
    case 95: return tr(Str::weather_thunderstorm);
    case 96: case 99: return tr(Str::weather_thunderstorm_hail);
    default: return "—";
  }
}

const char *weather_icon(int code, bool is_day) {
  switch (code) {
    case 0: return is_day ? "weather-sunny" : "weather-night";
    case 1: case 2: return is_day ? "weather-partly-cloudy" : "weather-night-partly-cloudy";
    case 3: return "weather-cloudy";
    case 45: case 48: return "weather-fog";
    case 51: case 53: case 55: case 61: case 63: case 80: case 81: return "weather-rainy";
    case 65: case 82: return "weather-pouring";
    case 56: case 57: case 66: case 67: return "weather-snowy-rainy";
    case 71: case 73: case 77: case 85: return "weather-snowy";
    case 75: case 86: return "weather-snowy-heavy";
    case 95: return "weather-lightning";
    case 96: case 99: return "weather-lightning-rainy";
    default: return "weather-cloudy";
  }
}

lv_color_t weather_color(int code, bool is_day) {
  if (code <= 1) return lv_color_hex(is_day ? 0xFFD166 : 0xC7D2FE);
  if (code == 2) return lv_color_hex(is_day ? 0xFFE3A3 : 0xC7D2FE);
  if (code >= 95) return lv_color_hex(0xFDE047);
  if (code >= 71 && code <= 86 && code != 80 && code != 81 && code != 82) return lv_color_hex(0xE0F2FE);
  if (code >= 51) return lv_color_hex(0x7DD3FC);
  return lv_color_hex(0xD6DCEB);
}

lv_color_t kelvin_to_rgb(float kelvin) {
  const float t = kelvin / 100.0f;
  float r, g, b;
  if (t <= 66.0f) {
    r = 255.0f;
    g = 99.4708025861f * logf(t) - 161.1195681661f;
    b = (t <= 19.0f) ? 0.0f : 138.5177312231f * logf(t - 10.0f) - 305.0447927307f;
  } else {
    r = 329.698727446f * powf(t - 60.0f, -0.1332047592f);
    g = 288.1221695283f * powf(t - 60.0f, -0.0755148492f);
    b = 255.0f;
  }
  auto clamp = [](float v) { return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); };
  return lv_color_make(clamp(r), clamp(g), clamp(b));
}

lv_color_t hs_to_rgb(float hue, float saturation) {
  return lv_color_hsv_to_rgb(static_cast<uint16_t>(fmodf(hue + 360.0f, 360.0f)), static_cast<uint8_t>(saturation), 100);
}

const char *day_name(int wday, bool short_form) {
  // The 7 day keys follow each other in screen.json, Sunday first
  wday = ((wday % 7) + 7) % 7;
  const Str first = short_form ? Str::date_day_short_0 : Str::date_day_0;
  return tr(static_cast<Str>(static_cast<uint16_t>(first) + wday));
}

const char *month_name(int month) {
  // The 12 month keys follow each other in screen.json, January first
  month = ((month % 12) + 12) % 12;
  return tr(static_cast<Str>(static_cast<uint16_t>(Str::date_month_0) + month));
}

std::string format_long_date(const struct tm &t) {
  char buf[48];
  if (i18n::language() == i18n::Lang::En)
    snprintf(buf, sizeof buf, "%s, %s %d", day_name(t.tm_wday, false), month_name(t.tm_mon), t.tm_mday);
  else snprintf(buf, sizeof buf, "%s %d %s", day_name(t.tm_wday, false), t.tm_mday, month_name(t.tm_mon));
  return buf;
}

std::string format_day_month(const struct tm &t) {
  char buf[24];
  if (i18n::language() == i18n::Lang::En) snprintf(buf, sizeof buf, "%02d/%02d", t.tm_mon + 1, t.tm_mday);
  else snprintf(buf, sizeof buf, "%02d/%02d", t.tm_mday, t.tm_mon + 1);
  return buf;
}

std::string format_number(double value, int decimals) {
  if (std::isnan(value)) return "—";
  char buf[32];
  snprintf(buf, sizeof buf, "%.*f", decimals, value);
  // French decimal comma
  if (i18n::language() == i18n::Lang::Fr)
    for (char *p = buf; *p; p++)
      if (*p == '.') *p = ',';
  return buf;
}

std::string format_percent(double value, int decimals) {
  if (std::isnan(value)) return "—";
  // French typography puts a space before "%"
  return format_number(value, decimals) + (i18n::language() == i18n::Lang::Fr ? " %" : "%");
}

std::string format_duration(double seconds) {
  if (std::isnan(seconds) || seconds < 0) return "–:––";
  const long total = static_cast<long>(seconds);
  char buf[16];
  if (total >= 3600) snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", total / 3600, total / 60 % 60, total % 60);
  else snprintf(buf, sizeof buf, "%ld:%02ld", total / 60, total % 60);
  return buf;
}

bool base64_decode(const char *text, std::vector<uint8_t> &out) {
  out.clear();
  uint32_t buffer = 0;
  int bits = 0;
  for (const char *p = text; p && *p; p++) {
    const char c = *p;
    int value;
    if (c >= 'A' && c <= 'Z') value = c - 'A';
    else if (c >= 'a' && c <= 'z') value = c - 'a' + 26;
    else if (c >= '0' && c <= '9') value = c - '0' + 52;
    else if (c == '+') value = 62;
    else if (c == '/') value = 63;
    else if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
    else return false;
    buffer = (buffer << 6) | static_cast<uint32_t>(value);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<uint8_t>((buffer >> bits) & 0xFF));
    }
  }
  return true;
}

std::string base64_encode(const uint8_t *data, size_t len) {
  static const char *TABLE = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((len + 2) / 3 * 4);
  for (size_t i = 0; i < len; i += 3) {
    uint32_t n = static_cast<uint32_t>(data[i]) << 16;
    if (i + 1 < len) n |= static_cast<uint32_t>(data[i + 1]) << 8;
    if (i + 2 < len) n |= data[i + 2];
    out += TABLE[(n >> 18) & 63];
    out += TABLE[(n >> 12) & 63];
    out += i + 1 < len ? TABLE[(n >> 6) & 63] : '=';
    out += i + 2 < len ? TABLE[n & 63] : '=';
  }
  return out;
}

double parse_iso8601(const char *text) {
  int year, month, day, hour, minute, used = 0;
  double second;
  if (!text || sscanf(text, "%d-%d-%dT%d:%d:%lf%n", &year, &month, &day, &hour, &minute, &second, &used) != 6) return -1;
  // Days since the epoch (civil calendar), avoiding timegm() which newlib lacks
  const int y = year - (month <= 2);
  const int era = (y >= 0 ? y : y - 399) / 400;
  const int yoe = y - era * 400;
  const int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  double epoch = (era * 146097.0 + doe - 719468) * 86400 + hour * 3600 + minute * 60 + second;
  // "+02:00" / "-05:00" after the seconds: local time ahead of UTC by that much
  const char *tz = text + used;
  int oh = 0, om = 0;
  if ((*tz == '+' || *tz == '-') && sscanf(tz + 1, "%d:%d", &oh, &om) >= 1) {
    const double offset = oh * 3600.0 + om * 60.0;
    epoch += *tz == '+' ? -offset : offset;
  }
  return epoch;
}

std::string format_elapsed(double seconds) {
  if (std::isnan(seconds) || seconds < 0) return "—";
  const long total = static_cast<long>(seconds);
  const long days = total / 86400, hours = total % 86400 / 3600, minutes = total % 3600 / 60;
  if (days > 0) return trf(Str::time_elapsed_days, days, hours);
  if (hours > 0) return trf(Str::time_elapsed_hours, hours, minutes);
  return trf(Str::time_elapsed_minutes, minutes);
}

std::string format_ago(double seconds, bool coarse) {
  if (std::isnan(seconds) || seconds < 0) return "";
  if (seconds < 60) return tr(Str::time_just_now);
  if (!coarse) return trf(Str::time_ago, format_elapsed(seconds).c_str());
  const long total = static_cast<long>(seconds);
  if (total < 3600) return trf(Str::time_ago_minutes, total / 60);
  if (total < 86400) return trf(Str::time_ago_hours, total / 3600);
  return trf(Str::time_ago_days, total / 86400);
}

std::string format_in(double seconds) { return trf(Str::time_in, format_elapsed(seconds).c_str()); }

}  // namespace dm::util
