// GitLab CI provider: REST API v4 of gitlab.com or a self-hosted instance, pipelines and their jobs.
#include <algorithm>
#include <cctype>
#include <cstring>

#include "ci_provider.h"
#include "dm/util.h"

namespace dm {

namespace {

constexpr int DISCOVER_COUNT = 10;
constexpr int RUNS_PER_REPO = 5;

double iso(const cJSON *obj, const char *key) {
  const double t = util::parse_iso8601(json::str(obj, key, nullptr));
  return t < 0 ? NAN : t;
}

std::string status_of(const char *status) {
  if (!strcmp(status, "running")) return "running";
  if (!strcmp(status, "success")) return "success";
  if (!strcmp(status, "failed")) return "failed";
  if (!strcmp(status, "canceled") || !strcmp(status, "canceling")) return "canceled";
  if (!strcmp(status, "skipped")) return "skipped";
  if (!strcmp(status, "manual")) return "manual";
  return "pending";  // created, waiting_for_resource, preparing, pending, scheduled
}

std::string event_of(const char *source) {
  if (!strcmp(source, "push")) return "push";
  if (!strcmp(source, "merge_request_event") || !strcmp(source, "external_pull_request_event")) return "pull_request";
  if (!strcmp(source, "schedule")) return "schedule";
  if (!strcmp(source, "web") || !strcmp(source, "api") || !strcmp(source, "trigger")) return "manual";
  return "other";
}

/**
 * @description Percent-encodes a project path for the API ("group/project" → "group%2Fproject").
 */
std::string encode(const std::string &text) {
  static const char HEX[] = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : text) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += HEX[c >> 4];
      out += HEX[c & 15];
    }
  }
  return out;
}

class GitLab : public CiProvider {
 public:
  using CiProvider::CiProvider;

  const char *name() const override { return "gitlab"; }

  bool user(std::string &login, std::string &error) override {
    json::Ptr tree;
    bool changed;
    if (!get("/api/v4/user", tree, changed, error, false)) return false;
    login = json::str(tree.get(), "username");
    if (login.empty()) error = "réponse inattendue de GitLab";
    return !login.empty();
  }

  bool discover(std::vector<CiRepoRef> &out, std::string &error) override {
    json::Ptr tree;
    bool changed;
    const std::string path = "/api/v4/projects?membership=true&simple=true&archived=false&order_by=last_activity_at&per_page=" +
                             std::to_string(DISCOVER_COUNT);
    // No ETag: a 304 has no body, and the list is rebuilt from it every time
    if (!get(path, tree, changed, error, false)) return false;
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, tree.get()) {
      const double id = json::num(item, "id", -1);
      if (id < 0) continue;
      out.push_back({std::to_string(static_cast<long long>(id)), json::str(item, "path_with_namespace")});
    }
    return true;
  }

  bool resolve(const std::string &path, CiRepoRef &out, std::string &error) override {
    json::Ptr tree;
    bool changed;
    if (!get("/api/v4/projects/" + encode(path), tree, changed, error, false)) {
      error = "projet GitLab " + path + " : " + error;
      return false;
    }
    out = {std::to_string(static_cast<long long>(json::num(tree.get(), "id"))), json::str(tree.get(), "path_with_namespace")};
    return true;
  }

  bool runs(const CiRepoRef &repo, const std::string &login, CiVector<CiRun> &out, bool &changed,
            std::string &error) override {
    json::Ptr tree;
    const std::string path = "/api/v4/projects/" + repo.project + "/pipelines?order_by=id&per_page=" +
                             std::to_string(RUNS_PER_REPO) + "&username=" + encode(login);
    if (!get(path, tree, changed, error)) return false;
    if (!changed) return true;
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, tree.get()) {
      CiRun run;
      run.provider = "gitlab";
      run.id = ci_string(std::to_string(static_cast<long long>(json::num(item, "id"))));
      run.repo = ci_string(repo.path);
      run.project = ci_string(repo.project);
      run.ref = json::str(item, "ref");
      // Merge request pipelines run on "refs/merge-requests/12/head"
      if (run.ref.rfind("refs/merge-requests/", 0) == 0) run.ref = "!" + run.ref.substr(20, run.ref.find('/', 20) - 20);
      run.ref = ci_screen_text(run.ref.c_str());
      run.event = ci_string(event_of(json::str(item, "source")));
      run.status = ci_string(status_of(json::str(item, "status")));
      run.url = json::str(item, "web_url");
      run.sha = json::str(item, "sha");
      run.created = iso(item, "created_at");
      out.push_back(std::move(run));
    }
    return true;
  }

  bool jobs(CiRun &run, std::string &error) override {
    // The title is the commit's, read once
    if (run.title.empty() && !run.sha.empty()) {
      json::Ptr commit;
      bool changed;
      if (get("/api/v4/projects/" + std::string(run.project.c_str()) + "/repository/commits/" + run.sha.c_str(), commit, changed, error, false) && commit)
        run.title = ci_screen_text(json::str(commit.get(), "title"));
    }
    json::Ptr tree;
    bool changed;
    if (!get("/api/v4/projects/" + std::string(run.project.c_str()) + "/pipelines/" + run.id.c_str() + "/jobs?per_page=50", tree, changed, error))
      return false;
    if (!changed) return true;
    std::vector<std::pair<CiString, CiJob>> jobs;
    const cJSON *item = nullptr;
    double first = NAN, last = NAN;
    cJSON_ArrayForEach(item, tree.get()) {
      CiJob job;
      job.name = ci_screen_text(json::str(item, "name"));
      job.status = ci_string(status_of(json::str(item, "status")));
      // A failure allowed to fail does not fail the stage
      if (job.status == "failed" && json::boolean(item, "allow_failure")) job.status = "success";
      job.url = json::str(item, "web_url");
      job.started = iso(item, "started_at");
      job.duration = json::num(item, "duration", NAN);
      job.order = static_cast<long long>(json::num(item, "id"));
      if (!std::isnan(job.started) && (std::isnan(first) || job.started < first)) first = job.started;
      const double end = iso(item, "finished_at");
      if (!std::isnan(end) && (std::isnan(last) || end > last)) last = end;
      jobs.emplace_back(ci_screen_text(json::str(item, "stage")), std::move(job));
    }
    // Stages in pipeline order: the order of their first job
    std::sort(jobs.begin(), jobs.end(), [](const auto &a, const auto &b) { return a.second.order < b.second.order; });
    run.stages.clear();
    for (auto &entry : jobs) {
      const CiString &stage = entry.first;
      CiJob &job = entry.second;
      auto it = std::find_if(run.stages.begin(), run.stages.end(), [&](const CiStage &s) { return s.name == stage; });
      if (it == run.stages.end()) {
        run.stages.push_back({stage, "", {}});
        it = run.stages.end() - 1;
      }
      it->jobs.push_back(std::move(job));
    }
    for (CiStage &stage : run.stages) stage.status = ci_stage_status(stage.jobs);
    run.started = first;
    run.finished = ci_active(run.status) ? NAN : last;
    return true;
  }

 protected:
  std::string auth_header() const override { return "PRIVATE-TOKEN: " + token_; }
};

}  // namespace

std::unique_ptr<CiProvider> make_gitlab_provider(CiHttp http, const std::string &base, const std::string &token) {
  std::string url = base.empty() ? "https://gitlab.com" : base;
  while (!url.empty() && url.back() == '/') url.pop_back();
  return std::make_unique<GitLab>(std::move(http), url, token);
}

}  // namespace dm
