// Device settings (Wi-Fi, Home Assistant, weather, display, language, 3D printer, CI pipelines), stored in settings.json.
#pragma once

#include <functional>
#include <mutex>
#include <string>

#include "dm/i18n.h"
#include "dm/services.h"

namespace dm {

/**
 * @description Plain copy of every setting.
 */
struct SettingsData {
  std::string wifi_ssid;
  std::string wifi_password;
  std::string ha_url;  // e.g. "ws://homeassistant.local:8123/api/websocket"
  std::string ha_token;
  double weather_lat = 48.857;
  double weather_lon = 2.352;
  std::string weather_name = "Paris";
  std::string timezone = "CET-1CEST,M3.5.0,M10.5.0/3";
  int brightness = 100;   // backlight, percent
  int sleep_minutes = 5;  // backlight off after inactivity, 0 = never
  std::string language = i18n::code(i18n::default_language());  // screen language ("fr", "en")
  std::string pin;        // protects write API calls when not empty
  std::string pc_name;    // paired PC companion (one at a time)
  std::string pc_token;   // secret the paired PC presents in its "hello"
  std::string printer_model;  // 3D printer catalog id (protocol/printers.json), empty = none
  std::string printer_host;   // IP address or name of the printer
  int printer_port = 0;       // 0 = the default port of the model's driver
  // CI pipelines (protocol/README.md, "CI pipelines"); lists are comma-separated
  bool ci_github = false;
  std::string ci_github_token;
  std::string ci_github_repos;  // "owner/name, …", empty = the repos of the user's recent events
  bool ci_gitlab = false;
  std::string ci_gitlab_url = "https://gitlab.com";
  std::string ci_gitlab_token;
  std::string ci_gitlab_projects;  // "group/project, …", empty = the projects of the user's recent events
  std::string ci_events;           // "push, pull_request, schedule, manual, other", empty = all
  std::string ci_branch;           // only this branch, empty = all
  bool ci_notify_success = false;  // toast on success too, not only on failure
};

/**
 * @description Thread-safe settings store. Secrets never leave through to_public_json().
 */
class Settings {
 public:
  // Which group of settings changed in an update (bit mask)
  enum Change : unsigned { WIFI = 1, HA = 2, WEATHER = 4, DISPLAY = 8, TIME = 16, PC = 32, PRINTER = 64, CI = 128, LANGUAGE = 256 };

  explicit Settings(Storage &storage) : storage_(storage) {}

  /**
   * @description Loads settings.json, keeping the defaults for missing fields, and applies the language.
   */
  void load();

  /**
   * @description Returns a copy of the current settings.
   */
  SettingsData get();

  /**
   * @description JSON for the web editor. Passwords and tokens are replaced by "has_*" flags.
   */
  std::string to_public_json();

  /**
   * @description Merges a partial update from the web editor and saves it.
   * Empty secret fields keep the stored value. A new language is applied (i18n::set_language) before on_change.
   * @param body JSON object with the same shape as to_public_json().
   * @param error Receives a message in the screen language on failure.
   * @returns True when the update was applied.
   */
  bool update(const std::string &body, std::string &error);

  /**
   * @description Called after a successful update with the mask of changed groups.
   */
  std::function<void(unsigned changes)> on_change;

  /**
   * @description Stores the PC companion that just paired, replacing the previous one.
   */
  void set_pc(const std::string &name, const std::string &token);

 private:
  void save_locked();

  Storage &storage_;
  std::mutex mutex_;
  SettingsData data_;
};

}  // namespace dm
