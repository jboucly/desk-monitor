// GitHub Actions provider: REST API v3 (api.github.com), workflow runs and their jobs.

#include <algorithm>
#include <cstring>
#include <ctime>

#include "ci_provider.h"
#include "dm/i18n.h"
#include "dm/util.h"

namespace dm {

namespace {


double iso(const cJSON *obj, const char *key) {
  const double t = util::parse_iso8601(json::str(obj, key, nullptr));
  return t < 0 ? NAN : t;
}

/**
 * @description Common status of a run or a job from GitHub's status and conclusion.
 */
std::string status_of(const cJSON *obj) {
  const char *status = json::str(obj, "status");
  if (!strcmp(status, "in_progress")) return "running";
  if (strcmp(status, "completed") != 0) return "pending";  // queued, waiting, requested, pending
  const char *conclusion = json::str(obj, "conclusion");
  if (!strcmp(conclusion, "success")) return "success";
  if (!strcmp(conclusion, "cancelled")) return "canceled";
  if (!strcmp(conclusion, "skipped") || !strcmp(conclusion, "neutral") || !strcmp(conclusion, "stale")) return "skipped";
  if (!strcmp(conclusion, "action_required")) return "manual";
  return "failed";  // failure, timed_out, startup_failure
}

std::string event_of(const char *event) {
  if (!strcmp(event, "push")) return "push";
  if (!strncmp(event, "pull_request", 12)) return "pull_request";
  if (!strcmp(event, "schedule")) return "schedule";
  if (!strcmp(event, "workflow_dispatch") || !strcmp(event, "repository_dispatch")) return "manual";
  return "other";
}

/**
 * @description Stage of a job: its name without the matrix part, "test (ubuntu, 18)" → "test".
 */
CiString stage_of(const CiString &job) {
  const size_t paren = job.find(" (");
  return paren == std::string::npos ? job : job.substr(0, paren);
}

class GitHub : public CiProvider {
 public:
  using CiProvider::CiProvider;

  const char *name() const override { return "github"; }

  bool user(std::string &login, std::string &error) override {
    json::Ptr tree;
    bool changed;
    if (!get("/user", tree, changed, error, false)) return false;
    login = json::str(tree.get(), "login");
    login_ = login;
    if (login.empty()) error = tr(Str::ci_err_github_answer);
    return !login.empty();
  }

  bool discover(std::vector<CiRepoRef> &out, std::string &error) override {
    // The authenticated user's own events include those of their private repos
    json::Ptr tree;
    bool changed;
    // No ETag: a 304 has no body, and the list is rebuilt from it every time
    if (!get("/users/" + login_ + "/events?per_page=" + std::to_string(CI_EVENTS_COUNT), tree, changed, error, false))
      return false;
    // No date filter on GitHub's side; without a set clock, keep them all
    const double now = static_cast<double>(time(nullptr));
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, tree.get()) {
      const double at = iso(item, "created_at");
      if (now > 1700000000 && !std::isnan(at) && now - at > CI_RECENT_DAYS * 86400.0) continue;
      const std::string path = json::str(json::get(item, "repo"), "name");
      if (path.empty()) continue;
      if (std::find_if(out.begin(), out.end(), [&](const CiRepoRef &r) { return r.project == path; }) != out.end()) continue;
      out.push_back({path, path});
      if (out.size() >= static_cast<size_t>(CI_DISCOVER_COUNT)) break;
    }
    return true;
  }

  bool resolve(const std::string &path, CiRepoRef &out, std::string &error) override {
    if (path.find('/') == std::string::npos) {
      error = trf(Str::ci_err_github_repo, path.c_str());
      return false;
    }
    out = {path, path};
    return true;
  }

  bool runs(const CiRepoRef &repo, const std::string &login, CiVector<CiRun> &out, bool &changed,
            std::string &error) override {
    json::Ptr tree;
    const std::string path = "/repos/" + repo.project + "/actions/runs?exclude_pull_requests=true&per_page=" +
                             std::to_string(CI_RUNS_PER_REPO) + "&actor=" + login;
    if (!get(path, tree, changed, error)) return false;
    if (!changed) return true;
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, json::get(tree.get(), "workflow_runs")) {
      CiRun run;
      run.provider = "github";
      run.id = ci_string(std::to_string(static_cast<long long>(json::num(item, "id"))));
      run.repo = ci_string(repo.path);
      run.project = ci_string(repo.project);
      run.workflow = ci_screen_text(json::str(item, "name"));
      run.title = ci_screen_text(json::str(item, "display_title"));
      run.ref = ci_screen_text(json::str(item, "head_branch"));
      run.event = ci_string(event_of(json::str(item, "event")));
      run.status = ci_string(status_of(item));
      run.url = json::str(item, "html_url");
      run.sha = json::str(item, "head_sha");
      run.created = iso(item, "created_at");
      run.started = iso(item, "run_started_at");
      // A re-run keeps the run's id and created_at: date it from its last attempt so that it comes back on top
      if (json::num(item, "run_attempt", 1) > 1 && !std::isnan(run.started)) run.created = run.started;
      if (!ci_active(run.status)) run.finished = iso(item, "updated_at");
      out.push_back(std::move(run));
    }
    return true;
  }

  bool jobs(CiRun &run, std::string &error) override {
    json::Ptr tree;
    bool changed;
    if (!get("/repos/" + std::string(run.project.c_str()) + "/actions/runs/" + run.id.c_str() + "/jobs?per_page=50", tree, changed, error)) return false;
    if (!changed) return true;
    run.stages.clear();
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, json::get(tree.get(), "jobs")) {
      CiJob job;
      job.name = ci_screen_text(json::str(item, "name"));
      job.status = ci_string(status_of(item));
      job.url = json::str(item, "html_url");
      job.started = iso(item, "started_at");
      const double completed = iso(item, "completed_at");
      if (!std::isnan(job.started) && !std::isnan(completed)) job.duration = completed - job.started;
      job.order = static_cast<long long>(json::num(item, "id"));
      const CiString stage = stage_of(job.name);
      auto it = std::find_if(run.stages.begin(), run.stages.end(), [&](const CiStage &s) { return s.name == stage; });
      if (it == run.stages.end()) {
        run.stages.push_back({stage, "", {}});
        it = run.stages.end() - 1;
      }
      it->jobs.push_back(std::move(job));
    }
    for (CiStage &stage : run.stages) stage.status = ci_stage_status(stage.jobs);
    return true;
  }

 protected:
  std::string auth_header() const override { return "Authorization: Bearer " + token_; }

 private:
  std::string login_;  // from user(), for the events of discover()
};

}  // namespace

std::unique_ptr<CiProvider> make_github_provider(CiHttp http, const std::string &token) {
  return std::make_unique<GitHub>(std::move(http), "https://api.github.com", token);
}

}  // namespace dm
