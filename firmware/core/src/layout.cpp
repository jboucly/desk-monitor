#include "dm/layout.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "dm/i18n.h"
#include "dm/rules.h"

namespace dm {

namespace {

const char *const KNOWN_TYPES[] = {"clock",           "weather",      "ha_toggle",    "ha_light",
                                   "ha_sensor",       "ha_gauge",     "shortcut",     "pc_metrics",
                                   "pc_gauge",        "media",        "claude_sessions", "claude_usage",
                                   "claude_limits",   "ha_climate",   "ha_cover",     "ha_slider",
                                   "ha_select",       "ha_list",      "ha_history",   "ha_alarm",
                                   "printer",         "ci_pipelines"};

const char *const ACTION_KINDS[] = {"ha", "keys", "launch", "url"};

// Templates are stored in the layout and sent to HA at every connection
constexpr size_t MAX_TEMPLATE = 1000;
constexpr size_t MAX_TEMPLATES = 16;

// Items of an ha_list: each is a subscription and a row to draw
constexpr int MAX_LIST_ITEMS = 12;

/**
 * @description Parses "#RRGGBB" into 0xRRGGBB. Returns false on a malformed color.
 */
bool parse_color(const char *text, uint32_t &out) {
  if (!text || text[0] != '#' || strlen(text) != 7) return false;
  char *end = nullptr;
  unsigned long value = strtoul(text + 1, &end, 16);
  if (*end != '\0') return false;
  out = static_cast<uint32_t>(value);
  return true;
}

/**
 * @description Reads an integer member, rejecting missing or non-integer values.
 */
bool read_int(const cJSON *obj, const char *key, int &out) {
  const cJSON *item = json::get(obj, key);
  if (!cJSON_IsNumber(item) || item->valuedouble != static_cast<int>(item->valuedouble)) return false;
  out = item->valueint;
  return true;
}

/**
 * @description Checks an action. Tile gestures also accept "toggle", "more_info" and "none".
 * Returns an error message, or empty when valid.
 */
std::string check_action(const cJSON *action, bool tile) {
  const char *kind = json::str(action, "kind");
  bool known = false;
  for (const char *k : ACTION_KINDS) known |= strcmp(kind, k) == 0;
  if (tile) for (const char *k : {"toggle", "more_info", "none"}) known |= strcmp(kind, k) == 0;
  if (!known) return trf(Str::layout_err_action_unknown, kind);
  if (!strcmp(kind, "ha") && (!*json::str(action, "domain") || !*json::str(action, "service")))
    return tr(Str::layout_err_ha_action);
  if (!strcmp(kind, "keys") && !*json::str(action, "keys")) return tr(Str::layout_err_keys_empty);
  if (!strcmp(kind, "launch") && !*json::str(action, "target")) return tr(Str::layout_err_launch_missing);
  if (!strcmp(kind, "url") && !*json::str(action, "url")) return tr(Str::layout_err_url_missing);
  const cJSON *confirm = json::get(action, "confirm");
  if (confirm && !cJSON_IsBool(confirm) && !cJSON_IsString(confirm)) return tr(Str::layout_err_confirm);
  return {};
}

/**
 * @description The objects of a widget that name an entity or a template: its props, plus each of the
 * `items` of an ha_list. Rules, actions and templates are read from each of them.
 */
std::vector<const cJSON *> entity_holders(const cJSON *props) {
  std::vector<const cJSON *> out = {props};
  const cJSON *item = nullptr;
  cJSON_ArrayForEach(item, json::get(props, "items")) out.push_back(item);
  return out;
}

/**
 * @description Checks the template, rules and gesture actions of one entity holder.
 */
std::string check_holder(const cJSON *holder) {
  if (strlen(json::str(holder, "template")) > MAX_TEMPLATE)
    return trf(Str::layout_err_template_long, static_cast<int>(MAX_TEMPLATE));
  if (const cJSON *rules = json::get(holder, "rules")) {
    Rules parsed;
    std::string error;
    if (!parsed.parse(rules, error)) return error;
  }
  for (const char *gesture : {"tap_action", "hold_action"}) {
    const cJSON *action = json::get(holder, gesture);
    if (!action) continue;
    if (std::string problem = check_action(action, true); !problem.empty())
      return trf(Str::common_labeled, tr(!strcmp(gesture, "tap_action") ? Str::layout_tap : Str::layout_hold), problem.c_str());
  }
  return {};
}

/**
 * @description Checks the props each widget type needs. Returns an error message, or empty when valid.
 */
std::string check_props(const WidgetSpec &w) {
  const char *entity = json::str(w.props, "entity");
  // A sensor may show a template instead of an entity
  const bool sensor_template = w.type == "ha_sensor" && *json::str(w.props, "template") && !*entity;
  const bool needs_entity = w.type == "ha_toggle" || w.type == "ha_light" || w.type == "ha_sensor" || w.type == "ha_gauge" ||
                            w.type == "ha_climate" || w.type == "ha_cover" || w.type == "ha_slider" ||
                            w.type == "ha_select" || w.type == "ha_history" || w.type == "ha_alarm";
  if (needs_entity && !sensor_template && !strchr(entity, '.')) return tr(Str::layout_err_entity_missing);
  if (w.type == "ha_list") {
    const cJSON *items = json::get(w.props, "items");
    const int count = cJSON_GetArraySize(items);
    if (!cJSON_IsArray(items) || count < 1) return tr(Str::layout_err_list_empty);
    if (count > MAX_LIST_ITEMS) return trf(Str::layout_err_list_long, static_cast<int>(MAX_LIST_ITEMS));
    int index = 0;
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, items) {
      index++;
      if (!strchr(json::str(item, "entity"), '.') && !*json::str(item, "template"))
        return trf(Str::layout_err_item_missing, index);
    }
  }
  if (w.type == "ha_history") {
    const double hours = json::num(w.props, "hours", 24);
    if (hours < 1 || hours > 168) return tr(Str::layout_err_history_hours);
  }
  if (const cJSON *visible = json::get(w.props, "visible_if")) {
    RuleCondition when;
    std::string problem;
    if (!Rules::parse_condition(visible, when, problem)) return trf(Str::common_labeled, "visible_if", problem.c_str());
    if (when.entity.empty() && !strchr(entity, '.')) return trf(Str::common_labeled, "visible_if", tr(Str::layout_err_entity_missing_short));
  }
  if (w.type == "shortcut") {
    if (std::string problem = check_action(json::get(w.props, "action"), false); !problem.empty())
      return trf(Str::common_labeled, tr(Str::layout_shortcut), problem.c_str());
  }
  int index = 0;
  for (const cJSON *holder : entity_holders(w.props)) {
    if (std::string problem = check_holder(holder); !problem.empty())
      return index == 0 ? problem : trf(Str::layout_err_item, index, problem.c_str());
    index++;
  }
  return {};
}

}  // namespace

bool is_known_widget_type(const std::string &type) {
  for (const char *t : KNOWN_TYPES)
    if (type == t) return true;
  return false;
}

std::unique_ptr<Layout> Layout::parse(const std::string &text, std::string &error) {
  auto layout = std::make_unique<Layout>();
  layout->root_ = json::parse(text);
  const cJSON *root = layout->root_.get();
  if (!cJSON_IsObject(root)) {
    error = tr(Str::settings_err_json);
    return nullptr;
  }
  if (json::num(root, "version") != 1) {
    error = tr(Str::layout_err_version);
    return nullptr;
  }

  // Theme (every field is optional)
  if (const cJSON *theme = json::get(root, "theme")) {
    if (const cJSON *accent = json::get(theme, "accent"); accent && !parse_color(accent->valuestring, layout->theme.accent)) {
      error = tr(Str::layout_err_accent);
      return nullptr;
    }
    if (const cJSON *accent2 = json::get(theme, "accent2"); accent2 && !parse_color(accent2->valuestring, layout->theme.accent2)) {
      error = tr(Str::layout_err_accent2);
      return nullptr;
    }
    layout->theme.wallpaper = json::str(theme, "wallpaper", "aurora");
    layout->theme.style = json::str(theme, "style", "flat");
    if (layout->theme.style != "glass" && layout->theme.style != "frozen" && layout->theme.style != "flat") {
      error = tr(Str::layout_err_style);
      return nullptr;
    }
  }

  const cJSON *pages = json::get(root, "pages");
  const int page_count = cJSON_GetArraySize(pages);
  if (!cJSON_IsArray(pages) || page_count < 1 || page_count > 12) {
    error = tr(Str::layout_err_pages);
    return nullptr;
  }

  std::set<std::string> page_ids;
  const cJSON *page_json = nullptr;
  cJSON_ArrayForEach(page_json, pages) {
    PageSpec page;
    page.id = json::str(page_json, "id");
    page.title = json::str(page_json, "title");
    page.icon = json::str(page_json, "icon");
    if (page.id.empty() || !page_ids.insert(page.id).second) {
      error = trf(Str::layout_err_page_id, page.id.c_str());
      return nullptr;
    }

    // Occupancy map used to reject overlapping widgets
    bool used[GRID_ROWS][GRID_COLS] = {};
    const cJSON *widget_json = nullptr;
    cJSON_ArrayForEach(widget_json, json::get(page_json, "widgets")) {
      WidgetSpec w;
      w.id = json::str(widget_json, "id");
      w.type = json::str(widget_json, "type");
      w.props = json::get(widget_json, "props");
      const std::string where = trf(Str::layout_where, page.title.c_str(), w.type.c_str());
      if (!is_known_widget_type(w.type)) {
        error = trf(Str::layout_err_widget_type, w.type.c_str());
        return nullptr;
      }
      if (!read_int(widget_json, "x", w.x) || !read_int(widget_json, "y", w.y) || !read_int(widget_json, "w", w.w) ||
          !read_int(widget_json, "h", w.h) || w.x < 0 || w.y < 0 || w.w < 1 || w.h < 1 || w.x + w.w > GRID_COLS ||
          w.y + w.h > GRID_ROWS) {
        error = trf(Str::common_labeled, where.c_str(), tr(Str::layout_err_out_of_grid));
        return nullptr;
      }
      for (int row = w.y; row < w.y + w.h; row++) {
        for (int col = w.x; col < w.x + w.w; col++) {
          if (used[row][col]) {
            error = trf(Str::common_labeled, where.c_str(), tr(Str::layout_err_overlap));
            return nullptr;
          }
          used[row][col] = true;
        }
      }
      if (std::string problem = check_props(w); !problem.empty()) {
        error = trf(Str::common_labeled, where.c_str(), problem.c_str());
        return nullptr;
      }
      page.widgets.push_back(std::move(w));
    }
    layout->pages.push_back(std::move(page));
  }

  // Each template is a live subscription on the HA side
  if (layout->ha_templates().size() > MAX_TEMPLATES) {
    error = trf(Str::layout_err_templates, static_cast<int>(MAX_TEMPLATES));
    return nullptr;
  }

  layout->source_ = json::print(root);
  return layout;
}

std::set<std::string> Layout::ha_templates() const {
  std::set<std::string> out;
  for (const auto &page : pages)
    for (const auto &w : page.widgets)
      for (const cJSON *holder : entity_holders(w.props))
        if (const char *tpl = json::str(holder, "template"); *tpl) out.insert(tpl);
  return out;
}

std::set<std::string> Layout::ha_entities() const {
  std::set<std::string> out;
  for (const auto &page : pages) {
    for (const auto &w : page.widgets) {
      if (const char *entity = json::str(json::get(w.props, "visible_if"), "entity"); strchr(entity, '.')) out.insert(entity);
      for (const cJSON *holder : entity_holders(w.props)) {
        if (const char *entity = json::str(holder, "entity"); *entity) out.insert(entity);
        // Rules may test other entities: they need their states too (validated by parse())
        Rules rules;
        std::string ignored;
        if (rules.parse(json::get(holder, "rules"), ignored)) out.merge(rules.entities());
        // Entities named by actions: an "ha" call or a toggle / popup of another entity
        for (const char *prop : {"action", "tap_action", "hold_action"}) {
          if (const char *entity = json::str(json::get(holder, prop), "entity_id"); strchr(entity, '.')) out.insert(entity);
        }
      }
    }
  }
  return out;
}

}  // namespace dm
