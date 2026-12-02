// GitHub Actions provider: REST API v3 (api.github.com), workflow runs and their jobs.
#include <algorithm>
#include <cstring>
#include <ctime>

#include "ci_provider.h"
#include "dm/util.h"

namespace dm {

namespace {

// Repos pushed to within this many seconds are followed by the discovery
constexpr double RECENT_PUSH = 2 * 86400;
constexpr int DISCOVER_COUNT = 10;
constexpr int RUNS_PER_REPO = 5;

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
    if (login.empty()) error = "réponse inattendue de GitHub";
    return !login.empty();
  }

  bool discover(std::vector<CiRepoRef> &out, std::string &error) override {
    json::Ptr tree;
    bool changed;
    // No ETag: a 304 has no body, and the list is rebuilt from it every time
    if (!get("/user/repos?sort=pushed&per_page=" + std::to_string(DISCOVER_COUNT), tree, changed, error, false)) return false;
    const double now = static_cast<double>(time(nullptr));
    const cJSON *repo = nullptr;
    cJSON_ArrayForEach(repo, tree.get()) {
      const double pushed = iso(repo, "pushed_at");
      // Without a set clock, keep them all
      if (now > 1700000000 && !std::isnan(pushed) && now - pushed > RECENT_PUSH) continue;
      if (json::boolean(repo, "archived")) continue;
      const char *path = json::str(repo, "full_name");
      if (*path) out.push_back({path, path});
    }
    return true;
  }

  bool resolve(const std::string &path, CiRepoRef &out, std::string &error) override {
    if (path.find('/') == std::string::npos) {
      error = "dépôt GitHub invalide : " + path + " (propriétaire/nom)";
      return false;
    }
    out = {path, path};
    return true;
  }

  bool runs(const CiRepoRef &repo, const std::string &login, CiVector<CiRun> &out, bool &changed,
            std::string &error) override {
    json::Ptr tree;
    const std::string path = "/repos/" + repo.project + "/actions/runs?exclude_pull_requests=true&per_page=" +
                             std::to_string(RUNS_PER_REPO) + "&actor=" + login;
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
};

}  // namespace

std::unique_ptr<CiProvider> make_github_provider(CiHttp http, const std::string &token) {
  return std::make_unique<GitHub>(std::move(http), "https://api.github.com", token);
}

}  // namespace dm
