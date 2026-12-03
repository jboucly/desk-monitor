#include "dm/settings.h"

#include <cctype>
#include <cmath>

#include "dm/json.h"
#include "dm/printer.h"

namespace dm {

namespace {

constexpr const char *FILE_NAME = "settings.json";

/**
 * @description Copies a string member into `out` when present. Returns true when the value changed.
 */
bool merge_str(const cJSON *obj, const char *key, std::string &out) {
  const cJSON *item = json::get(obj, key);
  if (!cJSON_IsString(item) || out == item->valuestring) return false;
  out = item->valuestring;
  return true;
}

/**
 * @description Same as merge_str, but an empty string means "keep the stored secret".
 */
bool merge_secret(const cJSON *obj, const char *key, std::string &out) {
  const cJSON *item = json::get(obj, key);
  if (!cJSON_IsString(item) || !*item->valuestring) return false;
  return merge_str(obj, key, out);
}

bool merge_bool(const cJSON *obj, const char *key, bool &out) {
  const cJSON *item = json::get(obj, key);
  if (!cJSON_IsBool(item) || out == cJSON_IsTrue(item)) return false;
  out = cJSON_IsTrue(item);
  return true;
}

template <typename T>
bool merge_num(const cJSON *obj, const char *key, T &out) {
  const cJSON *item = json::get(obj, key);
  if (!cJSON_IsNumber(item) || out == static_cast<T>(item->valuedouble)) return false;
  out = static_cast<T>(item->valuedouble);
  return true;
}

/**
 * @description Builds the settings tree. Secrets are included only when `with_secrets` is set.
 */
cJSON *to_json(const SettingsData &d, bool with_secrets) {
  cJSON *root = cJSON_CreateObject();
  cJSON *wifi = cJSON_AddObjectToObject(root, "wifi");
  cJSON_AddStringToObject(wifi, "ssid", d.wifi_ssid.c_str());
  cJSON *ha = cJSON_AddObjectToObject(root, "ha");
  cJSON_AddStringToObject(ha, "url", d.ha_url.c_str());
  cJSON *weather = cJSON_AddObjectToObject(root, "weather");
  cJSON_AddNumberToObject(weather, "lat", d.weather_lat);
  cJSON_AddNumberToObject(weather, "lon", d.weather_lon);
  cJSON_AddStringToObject(weather, "name", d.weather_name.c_str());
  cJSON *time = cJSON_AddObjectToObject(root, "time");
  cJSON_AddStringToObject(time, "timezone", d.timezone.c_str());
  cJSON *display = cJSON_AddObjectToObject(root, "display");
  cJSON_AddNumberToObject(display, "brightness", d.brightness);
  cJSON_AddNumberToObject(display, "sleep_minutes", d.sleep_minutes);
  cJSON_AddStringToObject(display, "language", d.language.c_str());
  cJSON *security = cJSON_AddObjectToObject(root, "security");
  cJSON *pc = cJSON_AddObjectToObject(root, "pc");
  cJSON_AddStringToObject(pc, "name", d.pc_name.c_str());
  cJSON *printer = cJSON_AddObjectToObject(root, "printer");
  cJSON_AddStringToObject(printer, "model", d.printer_model.c_str());
  cJSON_AddStringToObject(printer, "host", d.printer_host.c_str());
  cJSON_AddNumberToObject(printer, "port", d.printer_port);
  cJSON *ci = cJSON_AddObjectToObject(root, "ci");
  cJSON *github = cJSON_AddObjectToObject(ci, "github");
  cJSON_AddBoolToObject(github, "enabled", d.ci_github);
  cJSON_AddStringToObject(github, "repos", d.ci_github_repos.c_str());
  cJSON *gitlab = cJSON_AddObjectToObject(ci, "gitlab");
  cJSON_AddBoolToObject(gitlab, "enabled", d.ci_gitlab);
  cJSON_AddStringToObject(gitlab, "url", d.ci_gitlab_url.c_str());
  cJSON_AddStringToObject(gitlab, "projects", d.ci_gitlab_projects.c_str());
  cJSON_AddStringToObject(ci, "events", d.ci_events.c_str());
  cJSON_AddStringToObject(ci, "branch", d.ci_branch.c_str());
  cJSON_AddBoolToObject(ci, "notify_success", d.ci_notify_success);
  if (with_secrets) {
    cJSON_AddStringToObject(github, "token", d.ci_github_token.c_str());
    cJSON_AddStringToObject(gitlab, "token", d.ci_gitlab_token.c_str());
    cJSON_AddStringToObject(pc, "token", d.pc_token.c_str());
    cJSON_AddStringToObject(wifi, "password", d.wifi_password.c_str());
    cJSON_AddStringToObject(ha, "token", d.ha_token.c_str());
    cJSON_AddStringToObject(security, "pin", d.pin.c_str());
  } else {
    cJSON_AddBoolToObject(wifi, "has_password", !d.wifi_password.empty());
    cJSON_AddBoolToObject(ha, "has_token", !d.ha_token.empty());
    cJSON_AddBoolToObject(security, "has_pin", !d.pin.empty());
    cJSON_AddBoolToObject(pc, "paired", !d.pc_token.empty());
    cJSON_AddBoolToObject(github, "has_token", !d.ci_github_token.empty());
    cJSON_AddBoolToObject(gitlab, "has_token", !d.ci_gitlab_token.empty());
  }
  return root;
}

/**
 * @description Merges a settings tree into `d`, returning the mask of changed groups.
 * @param from_file True when loading settings.json: empty secrets are kept as empty instead of ignored.
 */
unsigned merge(const cJSON *root, SettingsData &d, bool from_file) {
  unsigned changes = 0;
  const cJSON *wifi = json::get(root, "wifi");
  if (merge_str(wifi, "ssid", d.wifi_ssid)) changes |= Settings::WIFI;
  if ((from_file ? merge_str : merge_secret)(wifi, "password", d.wifi_password)) changes |= Settings::WIFI;
  const cJSON *ha = json::get(root, "ha");
  if (merge_str(ha, "url", d.ha_url)) changes |= Settings::HA;
  if ((from_file ? merge_str : merge_secret)(ha, "token", d.ha_token)) changes |= Settings::HA;
  const cJSON *weather = json::get(root, "weather");
  if (merge_num(weather, "lat", d.weather_lat)) changes |= Settings::WEATHER;
  if (merge_num(weather, "lon", d.weather_lon)) changes |= Settings::WEATHER;
  if (merge_str(weather, "name", d.weather_name)) changes |= Settings::WEATHER;
  if (merge_str(json::get(root, "time"), "timezone", d.timezone)) changes |= Settings::TIME;
  const cJSON *display = json::get(root, "display");
  if (merge_num(display, "brightness", d.brightness)) changes |= Settings::DISPLAY;
  if (merge_num(display, "sleep_minutes", d.sleep_minutes)) changes |= Settings::DISPLAY;
  if (merge_str(display, "language", d.language)) changes |= Settings::LANGUAGE;
  // The PIN can be cleared from the API with "clear_pin": true, never with an empty string
  const cJSON *security = json::get(root, "security");
  if (from_file) {
    merge_str(security, "pin", d.pin);
  } else if (json::boolean(security, "clear_pin")) {
    d.pin.clear();
  } else {
    merge_secret(security, "pin", d.pin);
  }
  const cJSON *printer = json::get(root, "printer");
  if (merge_str(printer, "model", d.printer_model)) changes |= Settings::PRINTER;
  if (merge_str(printer, "host", d.printer_host)) changes |= Settings::PRINTER;
  if (merge_num(printer, "port", d.printer_port)) changes |= Settings::PRINTER;
  const cJSON *ci = json::get(root, "ci");
  const cJSON *github = json::get(ci, "github");
  const cJSON *gitlab = json::get(ci, "gitlab");
  const auto secret = from_file ? merge_str : merge_secret;
  bool ci_changed = merge_bool(github, "enabled", d.ci_github);
  ci_changed |= secret(github, "token", d.ci_github_token);
  ci_changed |= merge_str(github, "repos", d.ci_github_repos);
  ci_changed |= merge_bool(gitlab, "enabled", d.ci_gitlab);
  ci_changed |= merge_str(gitlab, "url", d.ci_gitlab_url);
  ci_changed |= secret(gitlab, "token", d.ci_gitlab_token);
  ci_changed |= merge_str(gitlab, "projects", d.ci_gitlab_projects);
  ci_changed |= merge_str(ci, "events", d.ci_events);
  ci_changed |= merge_str(ci, "branch", d.ci_branch);
  ci_changed |= merge_bool(ci, "notify_success", d.ci_notify_success);
  // A token can be removed with "clear_token": true, never with an empty string
  if (!from_file && json::boolean(github, "clear_token") && !d.ci_github_token.empty()) {
    d.ci_github_token.clear();
    ci_changed = true;
  }
  if (!from_file && json::boolean(gitlab, "clear_token") && !d.ci_gitlab_token.empty()) {
    d.ci_gitlab_token.clear();
    ci_changed = true;
  }
  if (ci_changed) changes |= Settings::CI;
  // The PC is set by pairing (set_pc), never by the API; the API can only forget it
  const cJSON *pc = json::get(root, "pc");
  if (from_file) {
    merge_str(pc, "name", d.pc_name);
    merge_str(pc, "token", d.pc_token);
  } else if (json::boolean(pc, "forget") && !d.pc_token.empty()) {
    d.pc_name.clear();
    d.pc_token.clear();
    changes |= Settings::PC;
  }
  return changes;
}

}  // namespace

void Settings::load() {
  std::lock_guard<std::mutex> lock(mutex_);
  auto text = storage_.read(FILE_NAME);
  if (!text) return;
  if (auto root = json::parse(*text)) merge(root.get(), data_, true);
  // A file from a newer firmware may name a language this one does not have
  i18n::Lang lang = i18n::default_language();
  if (!i18n::parse(data_.language, lang)) data_.language = i18n::code(lang);
  i18n::set_language(lang);
}

SettingsData Settings::get() {
  std::lock_guard<std::mutex> lock(mutex_);
  return data_;
}

std::string Settings::to_public_json() {
  std::lock_guard<std::mutex> lock(mutex_);
  return json::print(json::own(to_json(data_, false)).get());
}

bool Settings::update(const std::string &body, std::string &error) {
  auto root = json::parse(body);
  if (!cJSON_IsObject(root.get())) {
    error = tr(Str::settings_err_json);
    return false;
  }
  unsigned changes;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    SettingsData next = data_;
    changes = merge(root.get(), next, false);
    if (next.brightness < 5 || next.brightness > 100) {
      error = tr(Str::settings_err_brightness);
      return false;
    }
    if (std::fabs(next.weather_lat) > 90 || std::fabs(next.weather_lon) > 180) {
      error = tr(Str::settings_err_coordinates);
      return false;
    }
    if (!next.printer_model.empty() && !find_printer_model(next.printer_model)) {
      error = tr(Str::settings_err_printer_model);
      return false;
    }
    if (next.printer_port < 0 || next.printer_port > 65535) {
      error = tr(Str::settings_err_printer_port);
      return false;
    }
    if (!next.ci_gitlab_url.empty() && next.ci_gitlab_url.rfind("https://", 0) != 0 &&
        next.ci_gitlab_url.rfind("http://", 0) != 0) {
      error = tr(Str::settings_err_gitlab_url);
      return false;
    }
    i18n::Lang lang;
    if (!i18n::parse(next.language, lang)) {
      error = tr(Str::settings_err_language);
      return false;
    }
    // Spaces typed around the address would break the URL
    while (!next.printer_host.empty() && isspace(static_cast<unsigned char>(next.printer_host.back()))) next.printer_host.pop_back();
    while (!next.printer_host.empty() && isspace(static_cast<unsigned char>(next.printer_host.front()))) next.printer_host.erase(0, 1);
    data_ = next;
    save_locked();
    // Strings built from now on use the new language; on_change rebuilds what is shown
    if (changes & LANGUAGE) i18n::set_language(lang);
  }
  if (changes && on_change) on_change(changes);
  return true;
}

void Settings::set_pc(const std::string &name, const std::string &token) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    data_.pc_name = name;
    data_.pc_token = token;
    save_locked();
  }
  if (on_change) on_change(PC);
}

void Settings::save_locked() { storage_.write(FILE_NAME, json::print(json::own(to_json(data_, true)).get())); }

}  // namespace dm
