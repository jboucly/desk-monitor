// GitLab CI provider: REST API v4 of gitlab.com or a self-hosted instance, pipelines and their jobs.

#include <algorithm>
#include <cctype>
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
    if (login.empty()) error = tr(Str::ci_err_gitlab_answer);
    return !login.empty();
  }

  bool discover(std::vector<CiRepoRef> &out, std::string &error) override {
    std::string path = "/api/v4/events?per_page=" + std::to_string(CI_EVENTS_COUNT);
    // `after` is a day, exclusive; without a set clock, take the latest events whatever their date
    const time_t now = time(nullptr);
    if (now > 1700000000) {
      const time_t from = now - (CI_RECENT_DAYS + 1) * 86400;
      struct tm utc;
      gmtime_r(&from, &utc);
      char day[16];
      strftime(day, sizeof day, "%Y-%m-%d", &utc);
      path += "&after=";
      path += day;
    }
    json::Ptr tree;
    bool changed;
    // No ETag: a 304 has no body, and the list is rebuilt from it every time
    if (!get(path, tree, changed, error, false)) return false;
    std::vector<long long> ids;
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, tree.get()) {
      const double id = json::num(item, "project_id", -1);
      if (id < 0) continue;
      const long long project = static_cast<long long>(id);
      if (std::find(ids.begin(), ids.end(), project) == ids.end()) ids.push_back(project);
      if (ids.size() >= static_cast<size_t>(CI_DISCOVER_COUNT)) break;
    }
    tree.reset();

    // Events only give the project's id: its path is read once and remembered
    for (long long project : ids) {
      const CiString key = ci_string(std::to_string(project));
      auto it = paths_.find(key);
      if (it == paths_.end()) {
        json::Ptr info;
        if (!get("/api/v4/projects/" + std::to_string(project) + "?simple=true", info, changed, error, false)) {
          // A project the user lost access to: leave it out; a network error stops the discovery
          if (last_status() == 403 || last_status() == 404) continue;
          return false;
        }
        const char *name = json::str(info.get(), "path_with_namespace");
        if (!*name) continue;
        it = paths_.emplace(key, ci_string(name)).first;
      }
      out.push_back({key.c_str(), it->second.c_str()});
    }
    return true;
  }

  bool resolve(const std::string &path, CiRepoRef &out, std::string &error) override {
    json::Ptr tree;
    bool changed;
    if (!get("/api/v4/projects/" + encode(path), tree, changed, error, false)) {
      error = trf(Str::ci_err_gitlab_project, path.c_str(), error.c_str());
      return false;
    }
    out = {std::to_string(static_cast<long long>(json::num(tree.get(), "id"))), json::str(tree.get(), "path_with_namespace")};
    return true;
  }

  bool runs(const CiRepoRef &repo, const std::string &login, CiVector<CiRun> &out, bool &changed,
            std::string &error) override {
    json::Ptr tree;
    const std::string path = "/api/v4/projects/" + repo.project + "/pipelines?order_by=id&per_page=" +
                             std::to_string(CI_RUNS_PER_REPO) + "&username=" + encode(login);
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

 private:
  CiMap<CiString, CiString> paths_;  // project id → "group/project"
};

}  // namespace

std::unique_ptr<CiProvider> make_gitlab_provider(CiHttp http, const std::string &base, const std::string &token) {
  std::string url = base.empty() ? "https://gitlab.com" : base;
  while (!url.empty() && url.back() == '/') url.pop_back();
  return std::make_unique<GitLab>(std::move(http), url, token);
}

}  // namespace dm
