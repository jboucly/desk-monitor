// Domain helpers: weather codes, light colors, dates, numbers and durations in the screen language.
#pragma once

#include <ctime>
#include <cstdint>
#include <string>
#include <vector>

#include "lvgl.h"

namespace dm::util {

/**
 * @description Label of a WMO weather code (Open-Meteo "weather_code").
 */
const char *weather_text(int code);

/**
 * @description MDI icon name of a WMO weather code, with a night variant for clear and partly cloudy skies.
 */
const char *weather_icon(int code, bool is_day);

/**
 * @description Accent color of a weather code, used to tint the weather icon.
 */
lv_color_t weather_color(int code, bool is_day);

/**
 * @description Approximate RGB color of a white light at a temperature in Kelvin (Tanner Helland's algorithm).
 */
lv_color_t kelvin_to_rgb(float kelvin);

/**
 * @description Converts hue (0-360) and saturation (0-100) at full value to RGB.
 */
lv_color_t hs_to_rgb(float hue, float saturation);

/**
 * @description Day name ("lundi", "Monday"…), or its short form ("lun.", "Mon").
 */
const char *day_name(int wday, bool short_form);

/**
 * @description Month name ("janvier", "January"…).
 */
const char *month_name(int month);

/**
 * @description Long date: "mercredi 3 décembre", "Wednesday, December 3".
 */
std::string format_long_date(const struct tm &t);

/**
 * @description Short numeric date: "03/12" (day first) in French, "12/03" (month first) in English.
 */
std::string format_day_month(const struct tm &t);

/**
 * @description Formats a number with a fixed count of decimals, with the decimal separator of the
 * language (comma in French). NaN gives "—".
 */
std::string format_number(double value, int decimals);

/**
 * @description Percentage with the typography of the language: "12 %" in French, "12%" in English.
 */
std::string format_percent(double value, int decimals);

/**
 * @description Seconds since the epoch of an ISO 8601 time ("2026-10-01T08:12:33+02:00", "…Z"),
 * the UTC offset applied. Returns -1 when the text is not such a time.
 */
double parse_iso8601(const char *text);

/**
 * @description Long duration, two units at most: "12 j 4 h", "3 h 25 min", "8 min" (French).
 * Negative or NaN gives "—".
 */
std::string format_elapsed(double seconds);

/**
 * @description Time since an event: "à l'instant" under a minute, else "il y a 3 h 25 min" (French).
 * @param seconds Age of the event. Negative or NaN gives "".
 * @param coarse One unit only ("il y a 3 h"), for small labels.
 */
std::string format_ago(double seconds, bool coarse = false);

/**
 * @description Time until an event: "dans 3 h 25 min" (French).
 */
std::string format_in(double seconds);

/**
 * @description Formats a duration in seconds as "m:ss" or "h:mm:ss". NaN or negative gives "–:––".
 */
std::string format_duration(double seconds);

/**
 * @description Decodes standard base64 (padding optional, whitespace ignored).
 * @returns False on an invalid character.
 */
bool base64_decode(const char *text, std::vector<uint8_t> &out);

/**
 * @description Encodes bytes as standard base64 with padding.
 */
std::string base64_encode(const uint8_t *data, size_t len);

}  // namespace dm::util
