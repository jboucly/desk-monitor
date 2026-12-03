// CI pipelines widget and its full-screen view, fed by dm::CiSession (bus key "ci", see protocol/README.md
// "CI pipelines"):
// - the card lists the latest pipelines of the user, one row each: status, repo and branch, time, and a strip of
//   stage badges in the GitLab style (a spinning ring on running stages, a pulse on waiting ones);
// - a tap on a row opens the pipeline's view (stages as columns with their jobs), a long press opens it in the
//   browser: on the PC through the companion's "url" action, else as a QR code to scan.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <vector>

#include "claude_common.h"
#include "dm/ci.h"
#include "dm/util.h"

namespace dm::widgets {

namespace {

using claude::make_column;
using claude::make_row;
using claude::pass_clicks;

// Three rows fit in a two-row tile (148 px of content)
constexpr int ROW_H = 46;
constexpr int ROW_GAP = 4;
// Badges drawn in a card strip; the rest shows as "+N"
constexpr int MAX_BADGES = 9;

lv_color_t status_color(const char *status) {
  if (!strcmp(status, "success")) return theme::ok();
  if (!strcmp(status, "failed")) return theme::crit();
  if (!strcmp(status, "running")) return theme::accent();
  if (!strcmp(status, "manual")) return theme::warn();
  return theme::text3();
}

const char *status_icon(const char *status) {
  if (!strcmp(status, "success")) return "check-circle";
  if (!strcmp(status, "failed")) return "close-circle";
  if (!strcmp(status, "canceled")) return "cancel";
  if (!strcmp(status, "skipped")) return "minus-circle";
  if (!strcmp(status, "manual")) return "cog-play";
  return "circle-outline";  // running (with its ring) and pending
}

const char *status_text(const char *status) {
  if (!strcmp(status, "success")) return tr(Str::ci_success);
  if (!strcmp(status, "failed")) return tr(Str::ci_failed);
  if (!strcmp(status, "running")) return tr(Str::ci_running);
  if (!strcmp(status, "canceled")) return tr(Str::ci_canceled);
  if (!strcmp(status, "skipped")) return tr(Str::ci_skipped);
  if (!strcmp(status, "manual")) return tr(Str::ci_manual);
  return tr(Str::ci_pending);
}

/**
 * @description Last part of a repo path: "group/sub/app" → "app".
 */
std::string short_repo(const char *repo) {
  const char *slash = strrchr(repo, '/');
  return slash ? slash + 1 : repo;
}

/**
 * @description Time shown for a pipeline: how long it has run, or how long it took.
 */
std::string run_time(const cJSON *run) {
  const double started = json::num(run, "started", json::num(run, "created", NAN));
  const double finished = json::num(run, "finished", NAN);
  const double now = static_cast<double>(time(nullptr));
  if (std::isnan(started)) return "";
  if (!std::isnan(finished)) return util::format_duration(finished - started);
  if (now < 1700000000) return "";
  return util::format_duration(now - started);
}

/**
 * @description "il y a 12 min" for a finished pipeline, empty while it runs or when unknown.
 */
std::string run_ago(const cJSON *run) {
  const double finished = json::num(run, "finished", NAN);
  const double now = static_cast<double>(time(nullptr));
  if (std::isnan(finished) || now < 1700000000) return "";
  const double ago = now - finished;
  return util::format_ago(ago);
}

void spin(void *arc, int32_t value) { lv_arc_set_rotation(static_cast<lv_obj_t *>(arc), value); }

void pulse(void *obj, int32_t value) { lv_obj_set_style_opa(static_cast<lv_obj_t *>(obj), static_cast<lv_opa_t>(value), 0); }

/**
 * @description A status badge: the status glyph, with a spinning ring while running and a slow pulse while
 * waiting. The animations belong to the objects: LVGL drops them when the objects are deleted.
 */
lv_obj_t *make_badge(lv_obj_t *parent, const char *status, const lv_font_t *font, int size) {
  lv_obj_t *box = lv_obj_create(parent);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, size, size);
  lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
  const lv_color_t color = status_color(status);
  const bool running = !strcmp(status, "running");
  lv_obj_t *icon = theme::make_icon(box, font, status_icon(status), running ? theme::track() : color);
  lv_obj_center(icon);
  if (running) {
    lv_obj_t *arc = lv_arc_create(box);
    lv_obj_remove_style_all(arc);
    lv_obj_set_size(arc, size, size);
    lv_obj_center(arc);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_angles(arc, 0, 100);
    lv_obj_set_style_arc_width(arc, size / 7 + 1, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, color, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, arc);
    lv_anim_set_values(&a, 0, 360);
    lv_anim_set_duration(&a, 1100);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_exec_cb(&a, spin);
    lv_anim_start(&a);
  } else if (!strcmp(status, "pending")) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, icon);
    lv_anim_set_values(&a, LV_OPA_30, LV_OPA_COVER);
    lv_anim_set_duration(&a, 900);
    lv_anim_set_reverse_duration(&a, 900);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_exec_cb(&a, pulse);
    lv_anim_start(&a);
  }
  return box;
}

/**
 * @description GitLab-like strip: one badge per stage, joined by short lines.
 */
void make_strip(lv_obj_t *parent, const cJSON *stages, int max_badges) {
  const int count = cJSON_GetArraySize(stages);
  const int shown = count > max_badges ? max_badges - 1 : count;
  for (int i = 0; i < shown; i++) {
    if (i > 0) {
      lv_obj_t *line = lv_obj_create(parent);
      lv_obj_remove_style_all(line);
      lv_obj_set_size(line, 6, 2);
      lv_obj_set_style_bg_color(line, theme::track(), 0);
      lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
      lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE);
    }
    make_badge(parent, json::str(cJSON_GetArrayItem(stages, i), "status"), &dm_icons_18, 20);
  }
  if (shown < count) theme::make_label(parent, &dm_font_14, theme::text3(), ("+" + std::to_string(count - shown)).c_str());
}

/**
 * @description Finds a pipeline of the "ci" value by "provider:id".
 */
const cJSON *find_run(const cJSON *ci, const std::string &key) {
  const cJSON *run = nullptr;
  cJSON_ArrayForEach(run, json::get(ci, "runs")) {
    if (key == std::string(json::str(run, "provider")) + ":" + json::str(run, "id")) return run;
  }
  return nullptr;
}

std::string run_key(const cJSON *run) { return std::string(json::str(run, "provider")) + ":" + json::str(run, "id"); }

// ── Browser ──────────────────────────────────────────────────────────────────

/**
 * @description QR code of a URL, for when no PC can open it.
 */
void open_qr_sheet(WidgetContext &ctx, const std::string &url) {
  lv_obj_t *panel = ctx.app.open_sheet(340, 380);
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(panel, 10, 0);
  theme::make_label(panel, &dm_font_16, theme::text(), tr(Str::ci_scan_to_open));
  lv_obj_t *qr = lv_qrcode_create(panel);
  lv_qrcode_set_size(qr, 240);
  lv_qrcode_set_dark_color(qr, lv_color_black());
  lv_qrcode_set_light_color(qr, lv_color_white());
  lv_obj_set_style_border_color(qr, lv_color_white(), 0);
  lv_obj_set_style_border_width(qr, 8, 0);
  lv_qrcode_update(qr, url.data(), static_cast<uint32_t>(url.size()));
  theme::make_label(panel, &dm_font_14, theme::text3(), tr(Str::pc_not_connected));
}

/**
 * @description Opens a URL in the PC's browser, or shows its QR code without a PC.
 */
void open_url(WidgetContext &ctx, const std::string &url) {
  if (url.empty()) return;
  cJSON *action = cJSON_CreateObject();
  cJSON_AddStringToObject(action, "kind", "url");
  cJSON_AddStringToObject(action, "url", url.c_str());
  const bool sent = ctx.services.pc_action && ctx.services.pc_action(action);
  cJSON_Delete(action);
  if (sent) ctx.app.toast(tr(Str::ci_opened_on_pc));
  else open_qr_sheet(ctx, url);
}

// ── Card ─────────────────────────────────────────────────────────────────────

class CiCard : public Widget {
 public:
  CiCard(lv_obj_t *parent, const WidgetSpec &spec, WidgetContext &ctx) : ctx_(ctx), narrow_(spec.w < 2) {
    provider_ = json::str(spec.props, "provider", "all");
    repo_ = json::str(spec.props, "repo");
    // Rows past the tile's height scroll vertically
    const int count = static_cast<int>(json::num(spec.props, "count", 0));
    rows_ = std::clamp(count > 0 ? count : static_cast<int>(CiSession::MAX_RUNS), 1, static_cast<int>(CiSession::MAX_RUNS));
    root = theme::make_card(parent);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, ROW_GAP, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_CLICKABLE);

    // Optional title (which account or project the tile shows), fixed above the rows
    title_ = json::str(spec.props, "name");
    if (!title_.empty()) {
      lv_obj_t *head = make_row(root, 6);
      theme::make_icon(head, &dm_icons_18, provider_icon(), theme::text2());
      lv_obj_t *label = theme::make_label(head, &dm_font_14, theme::text2(), title_.c_str());
      lv_obj_set_width(label, 0);
      lv_obj_set_flex_grow(label, 1);
      theme::single_line(label);
    }
    list_ = make_column(root, ROW_GAP);
    lv_obj_set_height(list_, 0);
    lv_obj_set_flex_grow(list_, 1);
    lv_obj_add_flag(list_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_ACTIVE);
    ctx.bus.subscribe("ci", [this](const cJSON *v) { render(v); });
    if (!ctx.bus.get("ci")) render(nullptr);
  }

  void tick() override {
    for (const Timer &t : timers_) lv_label_set_text(t.label, run_time(find_run(ctx_.bus.get("ci"), t.key)).c_str());
  }

 private:
  struct Timer {
    lv_obj_t *label;
    std::string key;
  };

  const char *provider_icon() const {
    return provider_ == "github" ? "github" : provider_ == "gitlab" ? "gitlab" : "source-branch";
  }

  bool wanted(const cJSON *run) const {
    if (provider_ != "all" && provider_ != json::str(run, "provider")) return false;
    return repo_.empty() || strstr(json::str(run, "repo"), repo_.c_str());
  }

  /**
   * @description What the card draws, to skip the rebuilds that would change nothing (and restart the spins).
   */
  std::string signature(const cJSON *ci) const {
    std::string out = json::str(ci, "state") + std::string("|") + json::str(ci, "error");
    const cJSON *run = nullptr;
    cJSON_ArrayForEach(run, json::get(ci, "runs")) {
      if (!wanted(run)) continue;
      out += "|" + run_key(run) + json::str(run, "status") + json::str(run, "ref") + json::str(run, "title") +
             (json::get(run, "finished") ? "f" : "");
      const cJSON *stage = nullptr;
      cJSON_ArrayForEach(stage, json::get(run, "stages")) out += json::str(stage, "status")[0];
    }
    return out;
  }

  void render(const cJSON *ci) {
    const std::string sig = signature(ci);
    if (sig == signature_) return;
    signature_ = sig;
    timers_.clear();
    keys_.clear();
    // A rebuild keeps the list where it was scrolled to
    const int32_t scrolled = lv_obj_get_scroll_y(list_);
    lv_obj_clean(list_);

    const char *state = json::str(ci, "state", "off");
    std::vector<const cJSON *> runs;
    const cJSON *run = nullptr;
    cJSON_ArrayForEach(run, json::get(ci, "runs")) if (wanted(run) && static_cast<int>(runs.size()) < rows_) runs.push_back(run);
    if (runs.empty()) {
      const char *message = !strcmp(state, "off")       ? tr(Str::ci_configure)
                            : !strcmp(state, "error")   ? json::str(ci, "error", tr(Str::common_error))
                            : !strcmp(state, "connecting") ? tr(Str::common_connecting)
                                                           : tr(Str::ci_no_pipeline);
      if (title_.empty()) {
        lv_obj_t *head = make_row(list_, 8);
        theme::make_icon(head, &dm_icons_24, provider_icon(), theme::text2());
        theme::make_label(head, &dm_font_16, theme::text(), "Pipelines");
      }
      lv_obj_t *label = theme::make_label(list_, &dm_font_14, !strcmp(state, "error") ? theme::crit() : theme::text3(), message);
      lv_obj_set_width(label, lv_pct(100));
      lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
      lv_obj_set_flex_grow(label, 1);
      return;
    }
    for (const cJSON *r : runs) build_row(r);
    lv_obj_update_layout(list_);
    lv_obj_scroll_to_y(list_, std::min(scrolled, lv_obj_get_scroll_y(list_) + lv_obj_get_scroll_bottom(list_)), LV_ANIM_OFF);
  }

  void build_row(const cJSON *run) {
    const char *status = json::str(run, "status");
    lv_obj_t *row = make_column(list_, 4);
    lv_obj_set_height(row, ROW_H);

    lv_obj_t *top = make_row(row, 6);
    make_badge(top, status, &dm_icons_18, 20);
    std::string name = short_repo(json::str(run, "repo"));
    const char *ref = json::str(run, "ref");
    if (*ref && !narrow_) name += std::string(" · ") + ref;
    lv_obj_t *label = theme::make_label(top, &dm_font_16, theme::text(), name.c_str());
    lv_obj_set_width(label, 0);
    lv_obj_set_flex_grow(label, 1);
    theme::single_line(label);
    if (!narrow_) {
      lv_obj_t *clock = theme::make_label(top, &dm_font_14, status_color(status), run_time(run).c_str());
      timers_.push_back({clock, run_key(run)});
    }

    lv_obj_t *bottom = make_row(row, 0);
    lv_obj_set_style_pad_left(bottom, 2, 0);
    const cJSON *stages = json::get(run, "stages");
    if (cJSON_GetArraySize(stages) > 0) {
      make_strip(bottom, stages, narrow_ ? 3 : MAX_BADGES);
    }
    if (!narrow_) {
      lv_obj_t *title = theme::make_label(bottom, &dm_font_14, theme::text3(), json::str(run, "title"));
      lv_obj_set_style_pad_left(title, cJSON_GetArraySize(stages) > 0 ? 8 : 0, 0);
      lv_obj_set_width(title, 0);
      lv_obj_set_flex_grow(title, 1);
      theme::single_line(title);
    }

    pass_clicks(row);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(row, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 20, LV_STATE_PRESSED);
    lv_obj_set_style_radius(row, 10, 0);
    lv_obj_set_user_data(row, reinterpret_cast<void *>(static_cast<intptr_t>(keys_.size())));
    keys_.push_back(run_key(run));
    lv_obj_add_event_cb(row, on_row, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(row, on_row, LV_EVENT_LONG_PRESSED, this);
  }

  static void on_row(lv_event_t *e) {
    auto *self = static_cast<CiCard *>(lv_event_get_user_data(e));
    const auto index = reinterpret_cast<intptr_t>(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_current_target(e))));
    if (index < 0 || static_cast<size_t>(index) >= self->keys_.size()) return;
    const std::string key = self->keys_[static_cast<size_t>(index)];
    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) {
      const cJSON *run = find_run(self->ctx_.bus.get("ci"), key);
      if (run) open_url(self->ctx_, json::str(run, "url"));
      lv_indev_wait_release(lv_indev_active());
    } else {
      open_ci_run(self->ctx_, key);
    }
  }

  WidgetContext &ctx_;
  bool narrow_;
  int rows_ = 1;
  std::string provider_, repo_, title_, signature_ = "\x01";
  lv_obj_t *list_ = nullptr;  // the rows, scrolled vertically
  std::vector<std::string> keys_;
  std::vector<Timer> timers_;
};

// ── Full-screen view ─────────────────────────────────────────────────────────

class CiDetail {
 public:
  CiDetail(WidgetContext &ctx, std::string key) : ctx_(ctx), key_(std::move(key)) {
    panel_ = ctx_.app.open_sheet(theme::SCREEN_W, theme::SCREEN_H, [this] { delete this; });
    lv_obj_set_style_radius(panel_, 0, 0);
    lv_obj_set_style_border_width(panel_, 0, 0);
    lv_obj_set_style_bg_opa(panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(panel_, 16, 0);
    lv_obj_set_flex_flow(panel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel_, 8, 0);
    lv_obj_add_event_cb(
        panel_,
        [](lv_event_t *e) {
          if (lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_BOTTOM) return;
          static_cast<CiDetail *>(lv_event_get_user_data(e))->ctx_.app.close_sheet();
        },
        LV_EVENT_GESTURE, this);

    lv_obj_t *head = make_row(panel_, 10);
    provider_icon_ = theme::make_icon(head, &dm_icons_24, "source-branch", theme::accent());
    title_ = theme::make_label(head, &dm_font_20, theme::text(), "Pipeline");
    lv_obj_set_width(title_, 0);
    lv_obj_set_flex_grow(title_, 1);
    theme::single_line(title_);
    lv_obj_t *close = make_round_button(head, "close", 44);
    lv_obj_set_ext_click_area(close, 8);
    lv_obj_add_event_cb(
        close, [](lv_event_t *e) { static_cast<CiDetail *>(lv_event_get_user_data(e))->ctx_.app.close_sheet(); },
        LV_EVENT_CLICKED, this);

    lv_obj_t *status_row = make_row(panel_, 8);
    badge_box_ = make_box(status_row, LV_FLEX_FLOW_ROW);
    status_ = theme::make_label(status_row, &dm_font_16, theme::text());
    lv_obj_set_width(status_, 0);
    lv_obj_set_flex_grow(status_, 1);
    theme::single_line(status_);
    time_ = theme::make_label(status_row, &dm_font_16, theme::text2());
    commit_ = theme::make_label(panel_, &dm_font_16, theme::text());
    lv_obj_set_width(commit_, lv_pct(100));
    theme::single_line(commit_);
    meta_ = theme::make_label(panel_, &dm_font_14, theme::text3());
    lv_obj_set_width(meta_, lv_pct(100));
    theme::single_line(meta_);

    lv_obj_t *open = make_chip(panel_, tr(Str::ci_open_in_browser), "open-in-new", 40);
    lv_obj_add_event_cb(
        open,
        [](lv_event_t *e) {
          auto *self = static_cast<CiDetail *>(lv_event_get_user_data(e));
          const cJSON *run = find_run(self->ctx_.bus.get("ci"), self->key_);
          if (run) open_url(self->ctx_, json::str(run, "url"));
        },
        LV_EVENT_CLICKED, this);

    // Stages side by side, scrolled sideways when they don't fit
    stages_ = lv_obj_create(panel_);
    lv_obj_add_style(stages_, theme::bare(), 0);
    lv_obj_set_width(stages_, lv_pct(100));
    lv_obj_set_height(stages_, 0);
    lv_obj_set_flex_grow(stages_, 1);
    lv_obj_set_flex_flow(stages_, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(stages_, 10, 0);
    lv_obj_set_style_pad_top(stages_, 6, 0);
    lv_obj_set_scroll_dir(stages_, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(stages_, LV_SCROLLBAR_MODE_ACTIVE);

    token_ = ctx_.bus.subscribe("ci", [this](const cJSON *v) { render(v); });
    timer_ = lv_timer_create(
        [](lv_timer_t *t) {
          auto *self = static_cast<CiDetail *>(lv_timer_get_user_data(t));
          const cJSON *run = find_run(self->ctx_.bus.get("ci"), self->key_);
          if (run) lv_label_set_text(self->time_, run_time(run).c_str());
        },
        1000, this);
  }

  ~CiDetail() {
    lv_timer_delete(timer_);
    ctx_.bus.unsubscribe(token_);
  }

 private:
  void render(const cJSON *ci) {
    const cJSON *run = find_run(ci, key_);
    if (!run) return;  // left the list: keep the last picture
    const char *status = json::str(run, "status");
    lv_label_set_text(provider_icon_, theme::icon(!strcmp(json::str(run, "provider"), "gitlab") ? "gitlab" : "github"));
    lv_label_set_text(title_, json::str(run, "repo"));
    lv_obj_clean(badge_box_);
    make_badge(badge_box_, status, &dm_icons_24, 26);
    std::string line = status_text(status);
    const std::string ago = run_ago(run);
    if (!ago.empty()) line += " · " + ago;
    lv_label_set_text(status_, line.c_str());
    lv_obj_set_style_text_color(status_, status_color(status), 0);
    lv_label_set_text(time_, run_time(run).c_str());
    lv_label_set_text(commit_, *json::str(run, "title") ? json::str(run, "title") : tr(Str::ci_untitled));
    std::string meta = json::str(run, "ref");
    for (const char *key : {"event", "workflow"}) {
      const char *value = json::str(run, key);
      if (*value) meta += (meta.empty() ? "" : " · ") + std::string(value);
    }
    lv_label_set_text(meta_, meta.c_str());

    // Stages are rebuilt only when a status changed: rebuilding restarts the spins
    std::string sig;
    const cJSON *stage = nullptr;
    cJSON_ArrayForEach(stage, json::get(run, "stages")) {
      sig += json::str(stage, "status") + std::string(",");
      const cJSON *job = nullptr;
      cJSON_ArrayForEach(job, json::get(stage, "jobs")) sig += json::str(job, "status")[0];
      sig += ";";
    }
    if (sig == stages_sig_ && !sig.empty()) return;
    stages_sig_ = sig;
    lv_obj_clean(stages_);
    urls_.clear();
    if (!cJSON_GetArraySize(json::get(run, "stages"))) {
      theme::make_label(stages_, &dm_font_14, theme::text3(), tr(Str::ci_loading_jobs));
      return;
    }
    cJSON_ArrayForEach(stage, json::get(run, "stages")) build_stage(stage);
  }

  void build_stage(const cJSON *stage) {
    lv_obj_t *col = lv_obj_create(stages_);
    lv_obj_add_style(col, theme::bare(), 0);
    lv_obj_set_size(col, 170, lv_pct(100));
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 6, 0);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);
    lv_obj_add_flag(col, LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *head = make_row(col, 6);
    make_badge(head, json::str(stage, "status"), &dm_icons_24, 26);
    lv_obj_t *name = theme::make_label(head, &dm_font_16, theme::text(), json::str(stage, "name"));
    lv_obj_set_width(name, 0);
    lv_obj_set_flex_grow(name, 1);
    theme::single_line(name);

    const cJSON *job = nullptr;
    cJSON_ArrayForEach(job, json::get(stage, "jobs")) {
      lv_obj_t *row = make_box(col, LV_FLEX_FLOW_ROW);
      lv_obj_set_width(row, lv_pct(100));
      lv_obj_set_height(row, 40);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_hor(row, 8, 0);
      lv_obj_set_style_pad_column(row, 6, 0);
      lv_obj_set_style_radius(row, 12, 0);
      lv_obj_set_style_bg_color(row, lv_color_white(), 0);
      lv_obj_set_style_bg_opa(row, 18, 0);
      lv_obj_set_style_bg_opa(row, 60, LV_STATE_PRESSED);
      make_badge(row, json::str(job, "status"), &dm_icons_18, 20);
      lv_obj_t *text = theme::make_label(row, &dm_font_14, theme::text(), json::str(job, "name"));
      lv_obj_set_width(text, 0);
      lv_obj_set_flex_grow(text, 1);
      theme::single_line(text);
      const double duration = json::num(job, "duration", NAN);
      if (!std::isnan(duration)) theme::make_label(row, &dm_font_14, theme::text3(), util::format_duration(duration).c_str());
      lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLL_CHAIN);
      lv_obj_set_user_data(row, reinterpret_cast<void *>(static_cast<intptr_t>(urls_.size())));
      urls_.push_back(json::str(job, "url"));
      lv_obj_add_event_cb(
          row,
          [](lv_event_t *e) {
            auto *self = static_cast<CiDetail *>(lv_event_get_user_data(e));
            const auto i = reinterpret_cast<intptr_t>(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_current_target(e))));
            if (i >= 0 && static_cast<size_t>(i) < self->urls_.size()) open_url(self->ctx_, self->urls_[static_cast<size_t>(i)]);
          },
          LV_EVENT_CLICKED, this);
    }
  }

  WidgetContext &ctx_;
  std::string key_;
  lv_obj_t *panel_ = nullptr, *provider_icon_ = nullptr, *title_ = nullptr, *badge_box_ = nullptr;
  lv_obj_t *status_ = nullptr, *time_ = nullptr, *commit_ = nullptr, *meta_ = nullptr, *stages_ = nullptr;
  std::string stages_sig_;
  std::vector<std::string> urls_;
  int token_ = 0;
  lv_timer_t *timer_ = nullptr;
};

}  // namespace

void open_ci_run(WidgetContext &ctx, const std::string &key) { new CiDetail(ctx, key); }

void open_ci_detail(WidgetContext &ctx, int index) {
  const cJSON *run = cJSON_GetArrayItem(json::get(ctx.bus.get("ci"), "runs"), index);
  if (run) open_ci_run(ctx, run_key(run));
}

std::unique_ptr<Widget> create_ci_pipelines(lv_obj_t *parent, const WidgetSpec &spec, WidgetContext &ctx) {
  return std::make_unique<CiCard>(parent, spec, ctx);
}

}  // namespace dm::widgets
