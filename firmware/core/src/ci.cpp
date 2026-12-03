#include "dm/ci.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <set>

#include "ci_provider.h"
#include "dm/i18n.h"
#include "dm/json.h"
#include "dm/settings.h"

namespace dm {

namespace {

// Longest answer kept: past it the forge is asked for less (per_page) anyway
constexpr size_t MAX_ETAGS = 64;
// Pipelines remembered per forge (shown or not), so that a pipeline that leaves the top still finishes its toasts
constexpr size_t MAX_KNOWN = CiSession::MAX_RUNS + 4;
// A repo without active pipelines for this long is polled at QUIET_SECONDS
constexpr double QUIET_AFTER = 3600;

double monotonic() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void add_time(cJSON *obj, const char *key, double value) {
  if (!std::isnan(value)) cJSON_AddNumberToObject(obj, key, value);
}

/**
 * @description Appends a code point as UTF-8.
 */
void put_utf8(CiString &out, unsigned cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

const char *event_label(const CiString &event) {
  if (event == "pull_request") return "PR/MR";
  return event.c_str();
}

}  // namespace

// ── Helpers ──────────────────────────────────────────────────────────────────

bool ci_active(const CiString &status) { return status == "pending" || status == "running"; }

CiString ci_stage_status(const CiVector<CiJob> &jobs) {
  bool failed = false, running = false, pending = false, manual = false, canceled = false, success = false;
  for (const CiJob &job : jobs) {
    failed |= job.status == "failed";
    running |= job.status == "running";
    pending |= job.status == "pending";
    manual |= job.status == "manual";
    canceled |= job.status == "canceled";
    success |= job.status == "success";
  }
  if (failed) return "failed";
  if (running) return "running";
  // Some jobs done and others waiting: the stage is under way
  if (pending) return success ? "running" : "pending";
  if (canceled) return "canceled";
  if (manual) return success ? "success" : "manual";
  return success ? "success" : "skipped";
}

CiString ci_screen_text(const char *raw) {
  const std::string text = raw ? raw : "";
  CiString out;
  for (size_t i = 0; i < text.size();) {
    const auto c = static_cast<unsigned char>(text[i]);
    unsigned cp = c;
    size_t len = 1;
    if (c >= 0xF0) cp = c & 0x07, len = 4;
    else if (c >= 0xE0) cp = c & 0x0F, len = 3;
    else if (c >= 0xC0) cp = c & 0x1F, len = 2;
    else if (c >= 0x80) cp = '?';  // stray continuation byte
    if (len > 1) {
      if (i + len > text.size()) break;
      for (size_t k = 1; k < len; k++) cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
    }
    i += len;
    if (cp == '\n' || cp == '\r') break;
    if (cp < 0x20) cp = ' ';
    // Emoji and dingbats are dropped, other characters the fonts lack become "?"
    if (cp >= 0x1F000 || (cp >= 0x2600 && cp <= 0x27BF) || cp == 0xFE0F || cp == 0x200D) continue;
    if (cp == 0x2019 || cp == 0x2018) cp = '\'';
    if (cp == 0x2013 || cp == 0x2014) cp = '-';
    if (cp > 0xFF) cp = '?';
    put_utf8(out, cp);
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

/**
 * @description Splits "a, b,,c" into {"a", "b", "c"}.
 */
static std::vector<std::string> split_list(const std::string &text) {
  std::vector<std::string> out;
  std::string item;
  for (size_t i = 0; i <= text.size(); i++) {
    const char c = i < text.size() ? text[i] : ',';
    if (c == ',' || c == ' ' || c == '\n' || c == ';') {
      if (!item.empty()) out.push_back(item);
      item.clear();
    } else {
      item += c;
    }
  }
  return out;
}

CiConfig make_ci_config(const SettingsData &s) {
  CiConfig c;
  c.github = s.ci_github;
  c.github_token = s.ci_github_token;
  c.github_repos = split_list(s.ci_github_repos);
  c.gitlab = s.ci_gitlab;
  c.gitlab_url = s.ci_gitlab_url;
  c.gitlab_token = s.ci_gitlab_token;
  c.gitlab_projects = split_list(s.ci_gitlab_projects);
  c.events = split_list(s.ci_events);
  c.branch = s.ci_branch;
  while (!c.branch.empty() && c.branch.back() == ' ') c.branch.pop_back();
  while (!c.branch.empty() && c.branch.front() == ' ') c.branch.erase(0, 1);
  c.notify_success = s.ci_notify_success;
  return c;
}

// ── Provider HTTP ────────────────────────────────────────────────────────────

bool CiProvider::get(const std::string &path, json::Ptr &tree, bool &changed, std::string &error, bool cache) {
  std::vector<std::string> headers = {auth_header(), "Accept: application/json", "User-Agent: desk-monitor"};
  if (!strcmp(name(), "github")) {
    headers.push_back("Accept: application/vnd.github+json");
    headers.push_back("X-GitHub-Api-Version: 2022-11-28");
  }
  const CiString key = ci_string(path);
  auto etag = etags_.find(key);
  if (cache && etag != etags_.end()) headers.push_back("If-None-Match: " + std::string(etag->second.c_str()));
  CiResponse response = http_(base_ + path, headers);
  last_status_ = response.status;
  tree.reset();
  changed = true;
  if (response.status == 304) {
    changed = false;
    return true;
  }
  if (response.status != 200) {
    error = http_error(response.status);
    return false;
  }
  tree = json::parse(response.body);
  if (!tree) {
    error = tr(Str::ci_err_unreadable);
    return false;
  }
  if (cache && !response.etag.empty()) {
    if (etags_.size() >= MAX_ETAGS) etags_.clear();
    etags_[key] = ci_string(response.etag);
  }
  return true;
}

std::string CiProvider::http_error(int status) {
  switch (status) {
    case 0: return tr(Str::ci_err_network);
    case 401: return tr(Str::ci_err_401);
    case 403: return tr(Str::ci_err_403);
    case 404: return tr(Str::ci_err_404);
    case 429: return tr(Str::ci_err_429);
    default: return trf(Str::ci_err_http, status);
  }
}

// ── Session ──────────────────────────────────────────────────────────────────

CiSession::CiSession(Bus &bus) : bus_(bus) {}

CiSession::~CiSession() = default;

void CiSession::set_http(CiHttp http) {
  std::lock_guard<std::mutex> lock(mutex_);
  http_ = std::move(http);
}

void CiSession::configure(const CiConfig &config) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    config_ = config;
    generation_++;
    reset_ = true;
    runs_.clear();
    state_ = config.github || config.gitlab ? "connecting" : "off";
  }
  publish(false);
  if (on_wake) on_wake();
}

void CiSession::refresh() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    force_ = true;
  }
  if (on_wake) on_wake();
}

int CiSession::poll() {
  unsigned generation;
  bool force;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    generation = generation_;
    force = force_;
    force_ = false;
    round_ = config_;
    if (reset_) {
      reset_ = false;
      first_round_ = true;
      accounts_.clear();
      if (config_.github && !config_.github_token.empty()) {
        Account a;
        a.provider = make_github_provider(http_, config_.github_token);
        a.fixed = !config_.github_repos.empty();
        accounts_.push_back(std::move(a));
      }
      if (config_.gitlab && !config_.gitlab_token.empty()) {
        Account a;
        a.provider = make_gitlab_provider(http_, config_.gitlab_url, config_.gitlab_token);
        a.fixed = !config_.gitlab_projects.empty();
        accounts_.push_back(std::move(a));
      }
      if (accounts_.empty()) state_ = config_.github || config_.gitlab ? "error" : "off";
    }
  }
  if (accounts_.empty()) {
    publish(true);
    return 300;
  }

  const double now = monotonic();
  if (force)
    for (Account &account : accounts_)
      for (Repo &repo : account.repos) repo.next = 0;
  for (Account &account : accounts_) poll_account(account, now, generation);

  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (generation != generation_) return 1;
    first_round_ = false;
    bool any_ok = false;
    for (const Account &account : accounts_) any_ok |= account.error.empty();
    state_ = any_ok ? "ok" : "error";
  }
  publish(true);

  // Sleep until the next request that is due
  double next = now + 300;
  for (const Account &account : accounts_) {
    if (!account.fixed || account.login.empty()) next = std::min(next, account.next_discover);
    for (const Repo &repo : account.repos) next = std::min(next, repo.next);
  }
  return std::clamp(static_cast<int>(next - monotonic() + 0.999), 2, 300);
}

void CiSession::poll_account(Account &account, double now, unsigned generation) {
  CiProvider &provider = *account.provider;
  std::string error;

  // Who the token belongs to, then which repos to follow
  if (account.login.empty()) {
    if (now < account.next_discover) return;
    if (!provider.user(account.login, error)) {
      account.error = error;
      account.next_discover = now + 60;
      return;
    }
    account.next_discover = 0;
  }
  if (now >= account.next_discover && (!account.fixed || account.repos.empty())) {
    std::vector<CiRepoRef> found;
    bool ok = true;
    if (account.fixed) {
      const std::vector<std::string> &paths = !strcmp(provider.name(), "github") ? round_.github_repos : round_.gitlab_projects;
      for (const std::string &path : paths) {
        CiRepoRef ref;
        if (provider.resolve(path, ref, error)) found.push_back(ref);
        else ok = false;
      }
    } else {
      ok = provider.discover(found, error);
    }
    account.next_discover = now + (ok ? DISCOVER_SECONDS : 60);
    if (!ok && found.empty()) {
      account.error = error;
      return;
    }
    // Keep the timing of the repos already followed; a newly pushed repo is polled at once
    std::vector<Repo> repos;
    for (const CiRepoRef &ref : found) {
      auto it = std::find_if(account.repos.begin(), account.repos.end(), [&](const Repo &r) { return r.project == ref.project; });
      if (it != account.repos.end()) repos.push_back(*it);
      else repos.push_back({ref.project, ref.path, 0, now});
    }
    // A repo pushed out of the user's latest events by a busier one is still followed for an hour after its
    // last activity, so that a pipeline still running there does not freeze on the screen
    for (const Repo &repo : account.repos) {
      const bool kept = std::any_of(repos.begin(), repos.end(), [&](const Repo &r) { return r.project == repo.project; });
      if (!kept && !account.fixed && now - repo.last_active < QUIET_AFTER) repos.push_back(repo);
    }
    account.repos = std::move(repos);
    if (account.fixed) account.next_discover = now + DISCOVER_SECONDS;
  }

  account.error.clear();
  for (Repo &repo : account.repos) {
    if (now < repo.next) continue;
    CiVector<CiRun> runs;
    bool changed = true;
    if (!provider.runs({repo.project, repo.path}, account.login, runs, changed, error)) {
      // A discovered repo the user cannot read the pipelines of (Reporter access, CI disabled): skip it for an hour
      const int status = provider.last_status();
      if (!account.fixed && (status == 403 || status == 404)) {
        repo.next = now + 3600;
        continue;
      }
      account.error = repo.path + " : " + error;
      repo.next = now + IDLE_SECONDS;
      continue;
    }
    if (changed) {
      runs.erase(std::remove_if(runs.begin(), runs.end(), [this](const CiRun &r) { return !keep(r); }), runs.end());
      std::lock_guard<std::mutex> lock(mutex_);
      if (generation != generation_) return;
      merge_runs(std::move(runs));
    }

    // Jobs of the shown pipelines of this repo: while they run, and once more when their status changes
    std::vector<CiRun> stale;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      for (const CiRun *run : shown_locked()) {
        if (run->provider != provider.name() || run->project != repo.project.c_str()) continue;
        if (ci_active(run->status) || run->jobs_status != run->status) stale.push_back(*run);
      }
    }
    bool active = false;
    for (CiRun &run : stale) {
      active |= ci_active(run.status);
      if (!provider.jobs(run, error)) continue;
      run.jobs_status = run.status;
      std::lock_guard<std::mutex> lock(mutex_);
      if (generation != generation_) return;
      auto it = runs_.find(run.provider + ":" + run.id);
      if (it == runs_.end()) continue;
      // The list may have moved on meanwhile: keep its status
      run.status = it->second.status;
      it->second = std::move(run);
    }
    if (active) repo.last_active = now;
    const bool quiet = now - repo.last_active > QUIET_AFTER;
    repo.next = now + (active ? ACTIVE_SECONDS : quiet ? QUIET_SECONDS : IDLE_SECONDS);
  }
}

void CiSession::merge_runs(CiVector<CiRun> runs) {
  std::vector<std::string> toasts;
  for (CiRun &run : runs) {
    const CiString key = run.provider + ":" + run.id;
    auto it = runs_.find(key);
    if (it == runs_.end()) {
      runs_.emplace(key, std::move(run));
      continue;
    }
    notify_locked(it->second, run, toasts);
    // Keep what the jobs request added
    CiRun &known = it->second;
    known.status = run.status;
    known.ref = run.ref;
    // A re-run moves its date (GitHub)
    if (!std::isnan(run.created)) known.created = run.created;
    if (!run.title.empty()) known.title = run.title;
    if (!std::isnan(run.started)) known.started = run.started;
    if (!std::isnan(run.finished)) known.finished = run.finished;
  }
  // Forget the oldest pipelines of each forge
  for (const char *forge : {"github", "gitlab"}) {
    std::vector<std::pair<double, CiString>> order;
    for (const auto &[key, run] : runs_)
      if (run.provider == forge) order.emplace_back(run.created, key);
    if (order.size() <= MAX_KNOWN) continue;
    std::sort(order.begin(), order.end());
    for (size_t i = 0; i < order.size() - MAX_KNOWN; i++) runs_.erase(order[i].second);
  }
  for (const std::string &text : toasts) {
    cJSON *alert = cJSON_CreateObject();
    cJSON_AddStringToObject(alert, "text", text.c_str());
    bus_.post("ci_alert", alert);
  }
}

std::vector<const CiRun *> CiSession::shown_locked() const {
  std::vector<const CiRun *> all;
  for (const auto &[key, run] : runs_) all.push_back(&run);
  std::sort(all.begin(), all.end(), [](const CiRun *a, const CiRun *b) { return a->created > b->created; });
  std::vector<const CiRun *> shown;
  size_t github = 0, gitlab = 0;
  for (const CiRun *run : all) {
    size_t &count = run->provider == "github" ? github : gitlab;
    if (count < MAX_RUNS) {
      count++;
      shown.push_back(run);
    }
  }
  return shown;
}

bool CiSession::keep(const CiRun &run) const {
  if (!round_.branch.empty() && run.ref != round_.branch.c_str()) return false;
  if (round_.events.empty()) return true;
  return std::find(round_.events.begin(), round_.events.end(), run.event.c_str()) != round_.events.end();
}

void CiSession::notify_locked(const CiRun &before, const CiRun &after, std::vector<std::string> &toasts) const {
  if (first_round_ || before.status == after.status || !ci_active(before.status)) return;
  const std::string repo = after.repo.c_str(), ref = after.ref.c_str();
  const std::string where = repo.substr(repo.rfind('/') + 1) + (ref.empty() ? "" : " · " + ref);
  if (after.status == "failed") toasts.push_back(trf(Str::ci_toast_failed, where.c_str()));
  else if (after.status == "success" && config_.notify_success) toasts.push_back(trf(Str::ci_toast_success, where.c_str()));
}

cJSON *CiSession::tree_locked(bool with_accounts) const {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "state", state_.c_str());
  std::string error;
  cJSON *accounts = cJSON_AddArrayToObject(root, "accounts");
  // The poll thread owns the accounts: other threads leave them out
  for (const Account &account : accounts_) {
    if (!with_accounts) break;
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "provider", account.provider->name());
    cJSON_AddStringToObject(a, "login", account.login.c_str());
    cJSON_AddStringToObject(a, "error", account.error.c_str());
    cJSON_AddNumberToObject(a, "repos", static_cast<double>(account.repos.size()));
    cJSON_AddItemToArray(accounts, a);
    if (!account.error.empty() && error.empty())
      error = trf(Str::common_labeled, !strcmp(account.provider->name(), "github") ? "GitHub" : "GitLab", account.error.c_str());
  }
  if (state_ == "error" && error.empty()) error = tr(Str::ci_err_token_missing);
  cJSON_AddStringToObject(root, "error", error.c_str());

  cJSON *runs = cJSON_AddArrayToObject(root, "runs");
  for (const CiRun *run : shown_locked()) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "provider", run->provider.c_str());
    cJSON_AddStringToObject(r, "id", run->id.c_str());
    cJSON_AddStringToObject(r, "repo", run->repo.c_str());
    cJSON_AddStringToObject(r, "title", run->title.c_str());
    cJSON_AddStringToObject(r, "workflow", run->workflow.c_str());
    cJSON_AddStringToObject(r, "ref", run->ref.c_str());
    cJSON_AddStringToObject(r, "event", event_label(run->event));
    cJSON_AddStringToObject(r, "status", run->status.c_str());
    cJSON_AddStringToObject(r, "url", run->url.c_str());
    add_time(r, "created", run->created);
    add_time(r, "started", run->started);
    add_time(r, "finished", run->finished);
    cJSON *stages = cJSON_AddArrayToObject(r, "stages");
    for (const CiStage &stage : run->stages) {
      cJSON *s = cJSON_CreateObject();
      cJSON_AddStringToObject(s, "name", stage.name.c_str());
      cJSON_AddStringToObject(s, "status", stage.status.c_str());
      cJSON *jobs = cJSON_AddArrayToObject(s, "jobs");
      for (const CiJob &job : stage.jobs) {
        cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "name", job.name.c_str());
        cJSON_AddStringToObject(j, "status", job.status.c_str());
        cJSON_AddStringToObject(j, "url", job.url.c_str());
        add_time(j, "started", job.started);
        add_time(j, "duration", job.duration);
        cJSON_AddItemToArray(jobs, j);
      }
      cJSON_AddItemToArray(stages, s);
    }
    cJSON_AddItemToArray(runs, r);
  }
  return root;
}

void CiSession::publish(bool with_accounts) {
  cJSON *tree;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    tree = tree_locked(with_accounts);
    last_json_ = json::print(tree);
  }
  bus_.post("ci", tree);
}

std::string CiSession::status_json() {
  std::lock_guard<std::mutex> lock(mutex_);
  return last_json_.empty() ? R"({"state":"off","runs":[]})" : last_json_;
}

bool CiSession::test(const std::string &provider, const std::string &url, const std::string &token, std::string &out) {
  CiHttp http;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    http = http_;
  }
  if (!http) {
    out = tr(Str::ci_unavailable);
    return false;
  }
  if (token.empty()) {
    out = tr(Str::ci_err_token_missing);
    return false;
  }
  std::unique_ptr<CiProvider> p = provider == "gitlab" ? make_gitlab_provider(http, url, token) : make_github_provider(http, token);
  std::string login;
  if (!p->user(login, out)) return false;
  std::vector<CiRepoRef> repos;
  std::string error;
  p->discover(repos, error);
  out = login + " · " + trf(Str::ci_test_repos, static_cast<int>(repos.size()));
  return true;
}

}  // namespace dm
