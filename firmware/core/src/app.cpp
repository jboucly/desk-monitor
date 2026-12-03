#include "dm/app.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "dm/i18n.h"
#include "dm/theme.h"
#include "widgets/common.h"

namespace dm {

namespace {

constexpr const char *LAYOUT_FILE = "layout.json";

// Grid templates of a page (4 equal columns and rows); LVGL keeps pointers to them
const int32_t GRID_COL_DSC[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
const int32_t GRID_ROW_DSC[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};

// Page dock: button size, space between buttons and padding around them
constexpr int DOCK_BUTTON_W = 52;
constexpr int DOCK_BUTTON_H = 40;
constexpr int DOCK_GAP = 4;
constexpr int DOCK_PAD = 4;

/**
 * @description Card shown for a widget type this firmware does not know (layout from a newer editor).
 */
class Placeholder : public Widget {
 public:
  Placeholder(lv_obj_t *parent, const WidgetSpec &) {
    root = theme::make_card(parent);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    theme::make_icon(root, &dm_icons_24, "alert-circle-outline", theme::text3());
    theme::make_label(root, &dm_font_14, theme::text3(), tr(Str::common_unsupported));
  }
};

/**
 * @description Wi-Fi icon for a signal strength.
 */
const char *wifi_icon(double rssi) {
  if (rssi >= -55) return "wifi-strength-4";
  if (rssi >= -65) return "wifi-strength-3";
  if (rssi >= -75) return "wifi-strength-2";
  return "wifi-strength-1";
}

}  // namespace

App::App(Bus &bus, Services &services, Storage &storage, std::string default_layout)
    : bus_(bus),
      services_(services),
      storage_(storage),
      default_layout_(std::move(default_layout)),
      widget_ctx_{bus, services, *this} {}

void App::start() {
  // Stored layout first, the built-in default when it is missing or invalid
  std::string error;
  if (auto stored = storage_.read(LAYOUT_FILE)) layout_ = Layout::parse(*stored, error);
  if (!layout_) {
    if (!error.empty()) LV_LOG_WARN("layout.json rejected: %s", error.c_str());
    layout_ = Layout::parse(default_layout_, error);
  }
  if (!layout_) {
    LV_LOG_ERROR("default layout rejected: %s", error.c_str());
    layout_ = Layout::parse(R"({"version":1,"pages":[{"id":"home","title":"Accueil","widgets":[]}]})", error);
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    current_json_ = layout_->source();
    current_entities_ = layout_->ha_entities();
  }

  theme::apply(layout_->theme);
  build_shell();
  build_pages();
  if (on_entities_changed) on_entities_changed(current_entities_);
  current_templates_ = layout_->ha_templates();
  if (on_templates_changed) on_templates_changed(current_templates_);

  // Bus dispatch and layout swaps run in the LVGL thread through this timer
  lv_timer_create(
      [](lv_timer_t *t) {
        auto *app = static_cast<App *>(lv_timer_get_user_data(t));
        app->apply_pending_layout();
        app->bus_.dispatch();
      },
      30, this);
  lv_timer_create([](lv_timer_t *t) { static_cast<App *>(lv_timer_get_user_data(t))->tick(); }, 1000, this);
  tick();
}

bool App::set_layout(const std::string &text, std::string &error) {
  auto layout = Layout::parse(text, error);
  if (!layout) return false;
  if (!storage_.write(LAYOUT_FILE, layout->source())) {
    error = tr(Str::layout_err_save);
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  current_json_ = layout->source();
  pending_ = std::move(layout);
  return true;
}

void App::relocalize() {
  std::string error;
  std::string json = layout_json();
  auto layout = Layout::parse(json, error);
  if (!layout) return;
  std::lock_guard<std::mutex> lock(mutex_);
  // A layout set meanwhile is newer: it rebuilds in the new language anyway
  if (!pending_) pending_ = std::move(layout);
}

std::string App::layout_json() {
  std::lock_guard<std::mutex> lock(mutex_);
  return current_json_;
}

std::set<std::string> App::ha_entities() {
  std::lock_guard<std::mutex> lock(mutex_);
  return current_entities_;
}

void App::apply_pending_layout() {
  std::unique_ptr<Layout> next;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    next.swap(pending_);
  }
  if (!next) return;

  // Keep the current page across rebuilds when it still exists
  lv_obj_t *active = tileview_ ? lv_tileview_get_tile_active(tileview_) : nullptr;
  const uint32_t page = active ? lv_obj_get_index(active) : 0;
  layout_ = std::move(next);
  theme::apply(layout_->theme);
  apply_background();
  lv_obj_report_style_change(nullptr);
  build_pages();
  show_page(static_cast<int>(page) < page_count() ? static_cast<int>(page) : 0, false);

  std::set<std::string> entities = layout_->ha_entities();
  bool changed;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    changed = entities != current_entities_;
    current_entities_ = entities;
  }
  if (changed && on_entities_changed) on_entities_changed(entities);
  std::set<std::string> templates = layout_->ha_templates();
  if (templates != current_templates_) {
    current_templates_ = std::move(templates);
    if (on_templates_changed) on_templates_changed(current_templates_);
  }
}

void App::apply_background() {
  lv_obj_t *screen = lv_screen_active();
  lv_obj_set_style_bg_color(screen, theme::background2(), 0);
  lv_obj_set_style_bg_grad_color(screen, theme::background(), 0);
  // The flat style has no wallpaper: the screen's own gradient shows instead
  if (theme::style() == theme::Style::Flat) {
    lv_obj_add_flag(wallpaper_, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(wallpaper_, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_src(wallpaper_, theme::wallpaper());
  }
  lv_obj_invalidate(screen);
}

void App::build_shell() {
  lv_obj_t *screen = lv_screen_active();
  lv_obj_remove_style_all(screen);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_grad_dir(screen, LV_GRAD_DIR_VER, 0);
  lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

  wallpaper_ = lv_image_create(screen);
  lv_obj_set_pos(wallpaper_, 0, 0);
  apply_background();

  // Header: page title on the left, status icons and time on the right
  lv_obj_t *header = lv_obj_create(screen);
  lv_obj_remove_style_all(header);
  lv_obj_set_size(header, theme::SCREEN_W, theme::HEADER_H);
  lv_obj_set_style_pad_hor(header, 18, 0);
  lv_obj_remove_flag(header, LV_OBJ_FLAG_SCROLLABLE);
  title_ = theme::make_label(header, &dm_font_20, theme::text());
  lv_obj_align(title_, LV_ALIGN_LEFT_MID, 0, 2);

  lv_obj_t *status = lv_obj_create(header);
  lv_obj_remove_style_all(status);
  lv_obj_set_size(status, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(status, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(status, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(status, 10, 0);
  lv_obj_align(status, LV_ALIGN_RIGHT_MID, 0, 2);
  status_pc_ = theme::make_icon(status, &dm_icons_18, "laptop", theme::text3());
  status_ha_ = theme::make_icon(status, &dm_icons_18, "home-assistant", theme::text3());
  status_wifi_ = theme::make_icon(status, &dm_icons_18, "wifi-off", theme::text3());
  clock_ = theme::make_label(status, &dm_font_16, theme::text(), "--:--");
  lv_obj_set_style_pad_left(clock_, 4, 0);

  // Pages: one horizontal tile per page
  tileview_ = lv_tileview_create(screen);
  lv_obj_remove_style_all(tileview_);
  lv_obj_set_pos(tileview_, 0, theme::HEADER_H);
  lv_obj_set_size(tileview_, theme::SCREEN_W, theme::SCREEN_H - theme::HEADER_H - theme::FOOTER_H);
  lv_obj_set_scrollbar_mode(tileview_, LV_SCROLLBAR_MODE_OFF);
  lv_obj_add_event_cb(
      tileview_,
      [](lv_event_t *e) {
        auto *app = static_cast<App *>(lv_event_get_user_data(e));
        app->update_page_indicator();
      },
      LV_EVENT_VALUE_CHANGED, this);
  // The pages loop: a swipe past the last page goes to the first one, and back. LVGL gestures cannot
  // be used (the tileview claims every horizontal drag, even at its ends), so the pointer itself is
  // watched: a press on a page and a release far to the side, on the same page, wraps around.
  // Keep the tileview's elastic overscroll: at both ends it is what turns a swipe into a scroll, so that
  // the card under the finger is not clicked.
  for (lv_indev_t *indev = lv_indev_get_next(nullptr); indev; indev = lv_indev_get_next(indev)) {
    if (lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) continue;
    lv_indev_add_event_cb(indev, [](lv_event_t *e) { static_cast<App *>(lv_event_get_user_data(e))->on_pointer(e); },
                          LV_EVENT_ALL, this);
  }

  // Page dock: a floating pill at the bottom, one button per page (filled in by build_pages)
  dock_ = theme::make_card(screen);
  lv_obj_remove_flag(dock_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(dock_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_radius(dock_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_pad_all(dock_, DOCK_PAD, 0);
  lv_obj_set_style_pad_column(dock_, DOCK_GAP, 0);
  lv_obj_set_flex_flow(dock_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(dock_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_align(dock_, LV_ALIGN_BOTTOM_MID, 0, -6);
}

void App::bind_visibility(lv_obj_t *root, const WidgetSpec &spec) {
  const cJSON *json = json::get(spec.props, "visible_if");
  RuleCondition when;
  std::string ignored;
  if (!json || !Rules::parse_condition(json, when, ignored)) return;
  // Without its own entity, the condition tests the widget's entity
  if (when.entity.empty()) when.entity = json::str(spec.props, "entity");
  if (when.entity.empty()) return;
  auto update = [this, root, when] {
    const bool visible = Rules::test(when, nullptr, [this](const std::string &id) { return bus_.get("ha/" + id); });
    widgets::set_hidden(root, !visible);
  };
  // Hidden until the state arrives: the cell stays empty
  update();
  bus_.subscribe("ha/" + when.entity, [update](const cJSON *) { update(); });
}

void App::build_pages() {
  // Popups and listeners point into the widgets: drop them first. An approval sheet closed by the
  // rebuild is not dismissed: it opens again when the listener below is registered.
  if (claude_sheet_) {
    sheet_on_close_ = nullptr;
    claude_sheet_ = false;
  }
  close_sheet();
  bus_.clear_subscriptions();
  widgets_.clear();
  lv_obj_clean(tileview_);
  lv_obj_clean(dock_);

  const int count = static_cast<int>(layout_->pages.size());
  for (int i = 0; i < count; i++) {
    const PageSpec &page = layout_->pages[i];
    // Both directions on every page, even at the ends: a swipe past the first or last page must
    // scroll (elastic overscroll, then the page loop) and not click the card under the finger
    const lv_dir_t dir = count > 1 ? LV_DIR_HOR : LV_DIR_NONE;
    lv_obj_t *tile = lv_tileview_add_tile(tileview_, i, 0, dir);
    lv_obj_set_style_pad_all(tile, theme::GRID_PAD, 0);
    lv_obj_set_style_pad_row(tile, theme::GRID_GAP, 0);
    lv_obj_set_style_pad_column(tile, theme::GRID_GAP, 0);
    lv_obj_set_layout(tile, LV_LAYOUT_GRID);
    lv_obj_set_grid_dsc_array(tile, GRID_COL_DSC, GRID_ROW_DSC);
    lv_obj_set_scrollbar_mode(tile, LV_SCROLLBAR_MODE_OFF);

    for (const WidgetSpec &spec : page.widgets) {
      std::unique_ptr<Widget> widget;
      if (WidgetFactory factory = find_widget_factory(spec.type)) widget = factory(tile, spec, widget_ctx_);
      if (!widget) widget = std::make_unique<Placeholder>(tile, spec);
      lv_obj_set_grid_cell(widget->root, LV_GRID_ALIGN_STRETCH, spec.x, spec.w, LV_GRID_ALIGN_STRETCH, spec.y, spec.h);
      bind_visibility(widget->root, spec);
      widgets_.push_back(std::move(widget));
    }

    add_dock_button(page, count);
  }
  if (count < 2) lv_obj_add_flag(dock_, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_remove_flag(dock_, LV_OBJ_FLAG_HIDDEN);

  // The tileview has no active tile until one is set explicitly
  if (count > 0) lv_tileview_set_tile_by_index(tileview_, 0, 0, LV_ANIM_OFF);
  theme::finish_cards(tileview_);
  theme::finish_cards(dock_);
  build_header_status();
  update_page_indicator();
}

void App::build_header_status() {
  bus_.subscribe("sys/wifi", [this](const cJSON *v) {
    const cJSON *rssi = json::get(v, "rssi");
    const bool online = cJSON_IsNumber(rssi);
    lv_label_set_text(status_wifi_, theme::icon(online ? wifi_icon(rssi->valuedouble) : "wifi-off"));
    lv_obj_set_style_text_color(status_wifi_, online ? theme::text2() : theme::crit(), 0);
    update_setup_banner(v);
  });
  bus_.subscribe("sys/ha", [this](const cJSON *v) {
    const std::string state = json::str(v, "state");
    lv_obj_set_style_text_color(status_ha_,
                                state == "ok"           ? theme::text2()
                                : state == "auth_error" ? theme::crit()
                                                        : theme::text3(),
                                0);
    if (state == "off") lv_obj_add_flag(status_ha_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(status_ha_, LV_OBJ_FLAG_HIDDEN);
  });
  bus_.subscribe("sys/pc", [this](const cJSON *v) {
    const bool connected = !strcmp(json::str(v, "state"), "connected");
    lv_obj_set_style_text_color(status_pc_, connected ? theme::accent() : theme::text3(), 0);
  });
  // Pairing code of a new PC companion; an empty object closes the sheet
  bus_.subscribe("sys/pc_pair", [this](const cJSON *v) {
    const char *code = json::str(v, "code");
    if (*code) show_pairing_code(code, json::str(v, "name"));
    else if (pairing_sheet_) close_sheet();
  });
  bus_.subscribe("sys/toast", [this](const cJSON *v) { toast(json::str(v, "text")); });
  // A CI pipeline of the user ended: wake the screen to show it
  bus_.subscribe("ci_alert", [this](const cJSON *v) {
    if (services_.wake) services_.wake();
    toast(json::str(v, "text"));
  });
  // Claude Code approvals: wake the screen and ask, whatever the page
  bus_.subscribe("pc/claude_asks", [this](const cJSON *v) { update_claude_asks(v); });
}

void App::show_claude_asks() {
  claude_dismissed_.clear();
  update_claude_asks(bus_.get("pc/claude_asks"));
}

void App::show_claude_detail(const std::string &view, const std::string &id) {
  widgets::open_claude_detail(widget_ctx_, view, id);
}

void App::show_printer_detail() { widgets::open_printer_detail(widget_ctx_); }

void App::show_ci_detail(int index) { widgets::open_ci_detail(widget_ctx_, index); }

void App::update_claude_asks(const cJSON *value) {
  const cJSON *asks = json::get(value, "asks");
  const int count = cJSON_IsArray(asks) ? cJSON_GetArraySize(asks) : 0;

  // Forget the dismissed approvals that are gone, and find the first one to show
  std::set<std::string> still_pending;
  const cJSON *next = nullptr;
  int position = 0;
  for (int i = 0; i < count; i++) {
    const cJSON *ask = cJSON_GetArrayItem(asks, i);
    const std::string id = json::str(ask, "id");
    if (id.empty()) continue;
    if (claude_dismissed_.count(id)) {
      still_pending.insert(id);
    } else if (!next) {
      next = ask;
      position = i;
    }
  }
  claude_dismissed_.swap(still_pending);

  if (!next) {
    if (claude_sheet_) close_sheet();
    return;
  }
  // A pairing code stays on screen: the approval shows once it is done
  if (pairing_sheet_) return;
  if (claude_sheet_ && claude_ask_id_ == json::str(next, "id")) return;
  open_claude_ask(next, position, count);
}

void App::open_claude_ask(const cJSON *ask, int position, int count) {
  if (services_.wake) services_.wake();
  lv_display_trigger_activity(nullptr);

  // Closing without an answer (tap outside) hands every pending approval back to the terminal
  lv_obj_t *panel = open_sheet(420, 330, [this] {
    claude_sheet_ = false;
    const cJSON *asks = json::get(bus_.get("pc/claude_asks"), "asks");
    for (int i = 0; cJSON_IsArray(asks) && i < cJSON_GetArraySize(asks); i++) {
      const std::string id = json::str(cJSON_GetArrayItem(asks, i), "id");
      if (!claude_dismissed_.insert(id).second) continue;
      if (services_.pc_claude_answer) services_.pc_claude_answer(id, "ask");
    }
  });
  claude_sheet_ = true;
  claude_ask_id_ = json::str(ask, "id");
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(panel, 8, 0);

  // Header: icon, title and the position in the queue
  lv_obj_t *head = lv_obj_create(panel);
  lv_obj_add_style(head, theme::bare(), 0);
  lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(head, 10, 0);
  theme::make_icon(head, &dm_icons_32, "shield-alert-outline", theme::warn());
  lv_obj_t *title = theme::make_label(head, &dm_font_20, theme::text(), tr(Str::claude_ask_title));
  lv_obj_set_flex_grow(title, 1);
  theme::single_line(title);
  if (count > 1) {
    char queue[24];
    snprintf(queue, sizeof queue, "%d/%d", position + 1, count);
    theme::make_label(head, &dm_font_14, theme::text3(), queue);
  }

  lv_obj_t *project = theme::make_label(panel, &dm_font_14, theme::text2(), json::str(ask, "project", "Claude Code"));
  lv_obj_set_width(project, lv_pct(100));
  theme::single_line(project);

  lv_obj_t *tool = theme::make_label(panel, &dm_font_28, theme::accent(), json::str(ask, "tool", tr(Str::claude_tool)));
  lv_obj_set_width(tool, lv_pct(100));
  theme::single_line(tool);

  // What the tool will run or touch, three lines at most
  lv_obj_t *detail = theme::make_label(panel, &dm_font_16, theme::text(), json::str(ask, "detail"));
  lv_obj_set_width(detail, lv_pct(100));
  lv_obj_set_flex_grow(detail, 1);
  lv_label_set_long_mode(detail, LV_LABEL_LONG_DOT);

  lv_obj_t *buttons = lv_obj_create(panel);
  lv_obj_add_style(buttons, theme::bare(), 0);
  lv_obj_set_size(buttons, lv_pct(100), 64);
  lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(buttons, 12, 0);
  const auto make_button = [&](const char *text, const char *icon, lv_color_t bg, lv_color_t fg, bool allow) {
    lv_obj_t *button = lv_obj_create(buttons);
    lv_obj_remove_style_all(button);
    lv_obj_set_height(button, lv_pct(100));
    lv_obj_set_flex_grow(button, 1);
    lv_obj_set_style_radius(button, 20, 0);
    lv_obj_set_style_bg_color(button, bg, 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, lv_color_mix(lv_color_white(), bg, 50), LV_STATE_PRESSED);
    lv_obj_set_flex_flow(button, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(button, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(button, 8, 0);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    theme::make_icon(button, &dm_icons_24, icon, fg);
    theme::make_label(button, &dm_font_20, fg, text);
    const lv_event_cb_t on_click =
        allow ? +[](lv_event_t *e) { static_cast<App *>(lv_event_get_user_data(e))->answer_claude_ask(true); }
              : +[](lv_event_t *e) { static_cast<App *>(lv_event_get_user_data(e))->answer_claude_ask(false); };
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, this);
  };
  make_button(tr(Str::claude_deny), "close", theme::track(), theme::crit(), false);
  make_button(tr(Str::claude_allow), "check", theme::accent(), lv_color_white(), true);
}

void App::answer_claude_ask(bool allow) {
  const std::string id = claude_ask_id_;
  if (!services_.pc_claude_answer || !services_.pc_claude_answer(id, allow ? "allow" : "deny")) toast(tr(Str::pc_not_connected));
  // Answered: only this approval leaves the queue, the next one shows right away
  claude_dismissed_.insert(id);
  sheet_on_close_ = nullptr;
  claude_sheet_ = false;
  close_sheet();
  update_claude_asks(bus_.get("pc/claude_asks"));
}

void App::show_pairing_code(const char *code, const char *pc_name) {
  lv_obj_t *panel = open_sheet(380, 250, [this] { pairing_sheet_ = false; });
  pairing_sheet_ = true;
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(panel, 6, 0);

  theme::make_icon(panel, &dm_icons_32, "laptop", theme::accent());
  theme::make_label(panel, &dm_font_20, theme::text(), tr(Str::pair_title));
  lv_obj_t *who = theme::make_label(panel, &dm_font_14, theme::text2(), *pc_name ? pc_name : "PC");
  lv_obj_set_width(who, lv_pct(100));
  lv_obj_set_style_text_align(who, LV_TEXT_ALIGN_CENTER, 0);
  theme::single_line(who);
  lv_obj_t *digits = theme::make_label(panel, &dm_font_72, theme::text(), code);
  lv_obj_set_style_text_letter_space(digits, 4, 0);
  theme::make_label(panel, &dm_font_14, theme::text2(), tr(Str::pair_hint));
}

void App::update_setup_banner(const cJSON *wifi) {
  const char *ap = json::str(wifi, "ap");
  const bool online = cJSON_IsNumber(json::get(wifi, "rssi"));
  if (!*ap || online) {
    if (setup_) lv_obj_add_flag(setup_, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  // Setup mode: explain how to reach the editor through the screen's own access point
  if (!setup_) {
    setup_ = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(setup_);
    lv_obj_set_size(setup_, 400, LV_SIZE_CONTENT);
    lv_obj_center(setup_);
    lv_obj_set_style_radius(setup_, 28, 0);
    lv_obj_set_style_bg_color(setup_, theme::panel(), 0);
    lv_obj_set_style_bg_opa(setup_, theme::panel_opa(), 0);
    lv_obj_set_style_border_color(setup_, lv_color_white(), 0);
    lv_obj_set_style_border_opa(setup_, 40, 0);
    lv_obj_set_style_border_width(setup_, 1, 0);
    lv_obj_set_style_pad_all(setup_, 24, 0);
    lv_obj_set_style_pad_row(setup_, 10, 0);
    lv_obj_set_flex_flow(setup_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(setup_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    theme::make_icon(setup_, &dm_icons_48, "wifi", theme::accent());
    theme::make_label(setup_, &dm_font_28, theme::text(), tr(Str::setup_title));
  } else {
    lv_obj_remove_flag(setup_, LV_OBJ_FLAG_HIDDEN);
    while (lv_obj_get_child_count(setup_) > 2) lv_obj_delete(lv_obj_get_child(setup_, 2));
  }
  const std::string step1 = trf(Str::setup_step_wifi, ap);
  const std::string step2 = trf(Str::setup_step_open, json::str(wifi, "ap_ip", "192.168.4.1"));
  for (const std::string &line : {step1, step2}) {
    lv_obj_t *label = theme::make_label(setup_, &dm_font_16, theme::text2(), line.c_str());
    lv_obj_set_width(label, lv_pct(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  }
}

void App::update_page_indicator() {
  lv_obj_t *active = lv_tileview_get_tile_active(tileview_);
  const int index = active ? static_cast<int>(lv_obj_get_index(active)) : 0;
  if (index < page_count()) lv_label_set_text(title_, layout_->pages[index].title.c_str());
  for (uint32_t i = 0; i < lv_obj_get_child_count(dock_); i++) {
    lv_obj_t *button = lv_obj_get_child(dock_, static_cast<int32_t>(i));
    if (static_cast<int>(i) == index) lv_obj_add_state(button, LV_STATE_CHECKED);
    else lv_obj_remove_state(button, LV_STATE_CHECKED);
  }
}

void App::add_dock_button(const PageSpec &page, int count) {
  // Up to 8 pages get roomy buttons; past that they shrink so that 12 still fit on the screen
  const int room = theme::SCREEN_W - 2 * theme::GRID_PAD - 2 * (DOCK_PAD + 1);
  const int width = count <= 8 ? DOCK_BUTTON_W : std::min(DOCK_BUTTON_W, (room - (count - 1) * DOCK_GAP) / count);

  lv_obj_t *button = lv_obj_create(dock_);
  lv_obj_remove_style_all(button);
  lv_obj_set_size(button, width, DOCK_BUTTON_H);
  lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_text_color(button, theme::text2(), 0);
  lv_obj_set_style_text_color(button, theme::text(), LV_STATE_CHECKED);
  lv_obj_set_style_bg_color(button, theme::accent(), LV_STATE_CHECKED);
  lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_STATE_CHECKED);
  lv_obj_set_style_bg_color(button, lv_color_white(), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(button, 40, LV_STATE_PRESSED);
  lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(
      button,
      [](lv_event_t *e) {
        auto *app = static_cast<App *>(lv_event_get_user_data(e));
        auto *target = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
        app->show_page(static_cast<int>(lv_obj_get_index(target)), true);
      },
      LV_EVENT_CLICKED, this);

  // The page's icon, else the first letter of its title (one UTF-8 character)
  lv_obj_t *label = lv_label_create(button);
  if (!page.icon.empty()) {
    lv_obj_set_style_text_font(label, &dm_icons_24, 0);
    lv_label_set_text(label, theme::icon(page.icon.c_str()));
  } else {
    size_t length = page.title.empty() ? 0 : 1;
    while (length < page.title.size() && (static_cast<unsigned char>(page.title[length]) & 0xC0) == 0x80) length++;
    lv_obj_set_style_text_font(label, &dm_font_20, 0);
    lv_label_set_text(label, page.title.substr(0, length).c_str());
  }
  lv_obj_center(label);
}

void App::on_pointer(lv_event_t *e) {
  const lv_event_code_t code = lv_event_get_code(e);
  if (code != LV_EVENT_PRESSED && code != LV_EVENT_RELEASED) return;
  auto *indev = static_cast<lv_indev_t *>(lv_event_get_current_target(e));
  lv_point_t point;
  lv_indev_get_point(indev, &point);
  lv_obj_t *active = tileview_ ? lv_tileview_get_tile_active(tileview_) : nullptr;
  const int index = active ? static_cast<int>(lv_obj_get_index(active)) : -1;

  if (code == LV_EVENT_PRESSED) {
    // Only presses on a page count (not on a popup, which lives on the top layer)
    auto *target = static_cast<lv_obj_t *>(lv_event_get_param(e));
    swipe_page_ = -1;
    for (lv_obj_t *obj = target; obj; obj = lv_obj_get_parent(obj)) {
      if (obj == tileview_) {
        swipe_page_ = index;
        swipe_start_ = point;
        break;
      }
    }
    return;
  }

  const int count = page_count();
  if (swipe_page_ < 0 || index != swipe_page_ || count < 2) return;
  const int dx = point.x - swipe_start_.x, dy = point.y - swipe_start_.y;
  swipe_page_ = -1;
  if (std::abs(dx) < 80 || std::abs(dy) > std::abs(dx)) return;
  const bool to_first = dx < 0 && index == count - 1, to_last = dx > 0 && index == 0;
  if (!to_first && !to_last) return;
  // This handler runs before the widgets get the release: reset the pointer so that the card under
  // the finger does not get a click, then jump
  lv_indev_reset(indev, nullptr);
  show_page(to_first ? 0 : count - 1, true);
}

void App::show_page(int index, bool animate) {
  if (index < 0 || index >= page_count()) return;
  lv_tileview_set_tile_by_index(tileview_, index, 0, animate ? LV_ANIM_ON : LV_ANIM_OFF);
  update_page_indicator();
}

int App::page_count() const { return layout_ ? static_cast<int>(layout_->pages.size()) : 0; }

lv_obj_t *App::open_sheet(int width, int height, std::function<void()> on_close) {
  close_sheet();
  sheet_on_close_ = std::move(on_close);

  // Dimmed backdrop: a tap outside the panel closes the sheet
  sheet_ = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(sheet_);
  lv_obj_set_size(sheet_, theme::SCREEN_W, theme::SCREEN_H);
  lv_obj_set_style_bg_color(sheet_, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(sheet_, theme::backdrop_opa(), 0);
  lv_obj_add_flag(sheet_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(
      sheet_,
      [](lv_event_t *e) {
        auto *app = static_cast<App *>(lv_event_get_user_data(e));
        if (lv_event_get_target(e) == lv_event_get_current_target(e)) app->close_sheet();
      },
      LV_EVENT_CLICKED, this);

  lv_obj_t *panel = lv_obj_create(sheet_);
  lv_obj_remove_style_all(panel);
  lv_obj_set_size(panel, width, height);
  lv_obj_center(panel);
  lv_obj_set_style_radius(panel, 28, 0);
  lv_obj_set_style_bg_color(panel, theme::panel(), 0);
  lv_obj_set_style_bg_opa(panel, theme::panel_opa(), 0);
  lv_obj_set_style_border_color(panel, lv_color_white(), 0);
  // Without a dimmed backdrop, a brighter border sets the panel apart
  lv_obj_set_style_border_opa(panel, theme::style() == theme::Style::Glass ? 40 : 90, 0);
  lv_obj_set_style_border_width(panel, 1, 0);
  lv_obj_set_style_pad_all(panel, 18, 0);
  lv_obj_set_style_text_color(panel, theme::text(), 0);
  lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);
  return panel;
}

void App::close_sheet() {
  if (!sheet_) return;
  // Deleted asynchronously: this may run from an event of an object inside the sheet
  lv_obj_delete_async(sheet_);
  sheet_ = nullptr;
  auto on_close = std::move(sheet_on_close_);
  sheet_on_close_ = nullptr;
  if (on_close) on_close();
}

void App::toast(const std::string &text) {
  static lv_timer_t *hide_timer = nullptr;
  if (!toast_) {
    toast_ = lv_label_create(lv_layer_top());
    lv_obj_set_style_text_font(toast_, &dm_font_16, 0);
    lv_obj_set_style_text_color(toast_, theme::text(), 0);
    lv_obj_set_style_bg_color(toast_, theme::panel(), 0);
    lv_obj_set_style_bg_opa(toast_, theme::panel_opa(), 0);
    lv_obj_set_style_border_color(toast_, lv_color_white(), 0);
    lv_obj_set_style_border_opa(toast_, 50, 0);
    lv_obj_set_style_border_width(toast_, 1, 0);
    lv_obj_set_style_radius(toast_, 20, 0);
    // Long messages (e.g. an error from the PC) wrap on two lines instead of overflowing
    lv_obj_set_width(toast_, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(toast_, 420, 0);
    lv_label_set_long_mode(toast_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(toast_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_hor(toast_, 18, 0);
    lv_obj_set_style_pad_ver(toast_, 10, 0);
    lv_obj_align(toast_, LV_ALIGN_BOTTOM_MID, 0, -30);
  }
  lv_label_set_text(toast_, text.c_str());
  lv_obj_remove_flag(toast_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(toast_);
  if (!hide_timer) {
    hide_timer = lv_timer_create(
        [](lv_timer_t *t) {
          lv_obj_add_flag(static_cast<lv_obj_t *>(lv_timer_get_user_data(t)), LV_OBJ_FLAG_HIDDEN);
          lv_timer_pause(t);
        },
        2500, toast_);
  }
  lv_timer_set_period(hide_timer, text.size() > 40 ? 4500 : 2500);
  lv_timer_reset(hide_timer);
  lv_timer_resume(hide_timer);
}

void App::tick() {
  const time_t now = time(nullptr);
  struct tm local;
  localtime_r(&now, &local);
  // Before SNTP sync the clock reads 1970: show dashes instead
  if (local.tm_year + 1900 >= 2024) lv_label_set_text_fmt(clock_, "%02d:%02d", local.tm_hour, local.tm_min);
  else lv_label_set_text(clock_, "--:--");
  for (auto &widget : widgets_) widget->tick();
}

std::string App::benchmark(int frames) {
  frames = std::max(1, frames);
  lv_obj_t *page = lv_tileview_get_tile_active(tileview_);
  const auto time_frames = [&] {
    // Wall clock: the simulator's LVGL tick is simulated and does not move here
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < frames; i++) {
      lv_obj_invalidate(lv_screen_active());
      lv_refr_now(nullptr);
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / frames;
  };
  char out[160];
  const double full = time_frames();
  if (page) lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
  const double no_cards = time_frames();
  const bool wallpaper_shown = !lv_obj_has_flag(wallpaper_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(wallpaper_, LV_OBJ_FLAG_HIDDEN);
  const double bare = time_frames();
  if (wallpaper_shown) lv_obj_remove_flag(wallpaper_, LV_OBJ_FLAG_HIDDEN);
  if (page) lv_obj_remove_flag(page, LV_OBJ_FLAG_HIDDEN);
  lv_obj_invalidate(lv_screen_active());
  snprintf(out, sizeof out, "full %.1f ms, without cards %.1f ms, without cards and wallpaper %.1f ms", full, no_cards,
           bare);
  return out;
}

}  // namespace dm
