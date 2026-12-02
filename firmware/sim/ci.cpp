#include "ci.h"

#include <curl/curl.h>

#include <chrono>
#include <cstring>
#include <ctime>

namespace sim {

namespace {

size_t append_body(char *data, size_t size, size_t count, void *out) {
  static_cast<std::string *>(out)->append(data, size * count);
  return size * count;
}

size_t read_header(char *data, size_t size, size_t count, void *out) {
  const std::string line(data, size * count);
  if (line.size() > 5 && strncasecmp(line.c_str(), "etag:", 5) == 0) {
    std::string value = line.substr(5);
    while (!value.empty() && (value.front() == ' ')) value.erase(0, 1);
    while (!value.empty() && (value.back() == '\r' || value.back() == '\n' || value.back() == ' ')) value.pop_back();
    *static_cast<std::string *>(out) = value;
  }
  return size * count;
}

/**
 * @description ISO 8601 UTC time, as the forges write them.
 */
std::string iso(long t) {
  const time_t when = t;
  struct tm tm {};
  gmtime_r(&when, &tm);
  char buf[32];
  strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
  return buf;
}

dm::CiResponse ok(const std::string &body) { return {200, body, ""}; }

// Jobs of the moving GitHub pipeline, in order
const char *const JOBS[] = {"build", "test (ubuntu)", "test (macos)", "lint", "deploy"};
constexpr int JOB_COUNT = 5;

}  // namespace

dm::CiResponse ci_http_get(const std::string &url, const std::vector<std::string> &headers) {
  dm::CiResponse response;
  CURL *curl = curl_easy_init();
  if (!curl) return response;
  struct curl_slist *list = nullptr;
  for (const std::string &header : headers) list = curl_slist_append(list, header.c_str());
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append_body);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body);
  curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, read_header);
  curl_easy_setopt(curl, CURLOPT_HEADERDATA, &response.etag);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
  long status = 0;
  if (curl_easy_perform(curl) == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
  response.status = static_cast<int>(status);
  curl_slist_free_all(list);
  curl_easy_cleanup(curl);
  return response;
}

// ── Fake forge ───────────────────────────────────────────────────────────────

void MockForge::set_state(const std::string &state) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (state == "pending") step_ = 0;
  else if (state == "running") step_ = 2;
  else if (state == "success") step_ = JOB_COUNT;
  else if (state == "failed") step_ = JOB_COUNT + 1;
}

void MockForge::advance() {
  std::lock_guard<std::mutex> lock(mutex_);
  step_ = step_ >= JOB_COUNT + 1 ? 0 : step_ + 1;
  if (step_ == 0) base_ = 0;
}

dm::CiResponse MockForge::get(const std::string &url, const std::vector<std::string> &) {
  std::lock_guard<std::mutex> lock(mutex_);
  const long now = static_cast<long>(time(nullptr));
  if (!base_) base_ = now - 95;

  // GitHub
  if (url.find("api.github.com/users/dev/events") != std::string::npos) {
    return ok(R"([{"type":"PushEvent","repo":{"name":"acme/desk-app"},"created_at":")" + iso(now - 100) +
              R"("},{"type":"PullRequestEvent","repo":{"name":"acme/api"},"created_at":")" + iso(now - 3000) +
              R"("},{"type":"PushEvent","repo":{"name":"acme/desk-app"},"created_at":")" + iso(now - 3100) +
              R"("},{"type":"PushEvent","repo":{"name":"acme/old"},"created_at":")" + iso(now - 30 * 86400) + R"("}])");
  }
  if (url.find("api.github.com/user") != std::string::npos) return ok(R"({"login":"dev"})");
  if (url.find("/actions/runs/1003/jobs") != std::string::npos) return ok(github_jobs("1003"));
  if (url.find("/actions/runs/2002/jobs") != std::string::npos) return ok(github_jobs("2002"));
  if (url.find("api.github.com/repos/acme/desk-app/actions/runs") != std::string::npos) return ok(github_runs("acme/desk-app"));
  if (url.find("api.github.com/repos/acme/api/actions/runs") != std::string::npos) return ok(github_runs("acme/api"));

  // GitLab
  if (url.find("/api/v4/user") != std::string::npos) return ok(R"({"username":"dev"})");
  if (url.find("/api/v4/events") != std::string::npos)
    return ok(R"([{"project_id":42,"action_name":"pushed to"},{"project_id":null,"action_name":"joined"},{"project_id":42,"action_name":"opened"}])");
  if (url.find("/api/v4/projects/42?") != std::string::npos) return ok(R"({"id":42,"path_with_namespace":"home/firmware"})");
  if (url.find("/repository/commits/") != std::string::npos) return ok(R"({"title":"Bump LVGL to 9.5 🚀"})");
  if (url.find("/pipelines/77/jobs") != std::string::npos) {
    const std::string t = iso(now - 4000);
    return ok(R"([{"id":5,"name":"deploy","stage":"deploy","status":"skipped"},
{"id":4,"name":"e2e","stage":"test","status":"failed","started_at":")" + t + R"(","finished_at":")" + iso(now - 3700) + R"(","duration":300,"web_url":"https://gitlab.com/home/firmware/-/jobs/4"},
{"id":3,"name":"unit","stage":"test","status":"success","started_at":")" + t + R"(","finished_at":")" + iso(now - 3800) + R"(","duration":200},
{"id":2,"name":"lint","stage":"build","status":"failed","allow_failure":true,"duration":40},
{"id":1,"name":"compile","stage":"build","status":"success","started_at":")" + iso(now - 4300) + R"(","duration":290}])");
  }
  if (url.find("/projects/42/pipelines") != std::string::npos) {
    return ok(R"([{"id":77,"status":"failed","ref":"refs/merge-requests/12/head","source":"merge_request_event","sha":"abc",
"web_url":"https://gitlab.com/home/firmware/-/pipelines/77","created_at":")" + iso(now - 4400) + R"("}])");
  }
  return {404, "{}", ""};
}

std::string MockForge::github_runs(const std::string &repo) {
  const long now = static_cast<long>(time(nullptr));
  if (repo == "acme/api") {
    return R"({"workflow_runs":[{"id":2002,"name":"CI","display_title":"Fix token refresh","head_branch":"fix/token","event":"pull_request",
"status":"completed","conclusion":"success","html_url":"https://github.com/acme/api/actions/runs/2002","head_sha":"def",
"created_at":")" + iso(now - 1500) + R"(","run_started_at":")" + iso(now - 1500) + R"(","updated_at":")" + iso(now - 1260) + R"("}]})";
  }
  const char *status = step_ == 0 ? "queued" : step_ <= JOB_COUNT - 1 ? "in_progress" : "completed";
  const char *conclusion = step_ == JOB_COUNT ? "success" : step_ > JOB_COUNT ? "failure" : "";
  return R"({"workflow_runs":[{"id":1003,"name":"Build & test","display_title":"feat: CI pipelines widget","head_branch":"main","event":"push",
"status":")" + std::string(status) + R"(","conclusion":")" + conclusion + R"(","html_url":"https://github.com/acme/desk-app/actions/runs/1003","head_sha":"0a1",
"created_at":")" + iso(base_) + R"(","run_started_at":")" + iso(base_) + R"(","updated_at":")" + iso(now) + R"("}]})";
}

std::string MockForge::github_jobs(const std::string &run) {
  const long now = static_cast<long>(time(nullptr));
  std::string out = R"({"jobs":[)";
  for (int i = 0; i < JOB_COUNT; i++) {
    std::string status = "queued", conclusion;
    if (run == "2002" || step_ == JOB_COUNT) {
      status = "completed", conclusion = "success";
    } else if (step_ > JOB_COUNT) {
      // The failure: the macOS tests; what comes after never ran
      status = "completed";
      conclusion = i < 2 ? "success" : i == 2 ? "failure" : "skipped";
    } else if (i < step_ - 1) {
      status = "completed", conclusion = "success";
    } else if (i == step_ - 1 || (step_ == 2 && i == 2)) {
      // Both test jobs run side by side
      status = "in_progress";
    }
    if (i) out += ",";
    out += R"({"id":)" + std::to_string(10 + i) + R"(,"name":")" + JOBS[i] + R"(","status":")" + status +
           R"(","conclusion":")" + conclusion + R"(","html_url":"https://github.com/acme/desk-app/actions/runs/)" + run +
           "/job/" + std::to_string(10 + i) + R"(","started_at":")" + iso(now - 90 + i * 15) + "\"";
    if (status == "completed") out += R"(,"completed_at":")" + iso(now - 60 + i * 15) + "\"";
    out += "}";
  }
  return out + "]}";
}

// ── Poll thread ──────────────────────────────────────────────────────────────

CiWorker::~CiWorker() {
  if (!thread_.joinable()) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  cv_.notify_all();
  thread_.join();
}

void CiWorker::start(dm::CiSession &session) {
  thread_ = std::thread([this, &session] {
    while (true) {
      const int wait = session.poll();
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait_for(lock, std::chrono::seconds(wait), [this] { return woken_ || stop_; });
      if (stop_) return;
      woken_ = false;
    }
  });
}

void CiWorker::wake() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    woken_ = true;
  }
  cv_.notify_all();
}

}  // namespace sim
