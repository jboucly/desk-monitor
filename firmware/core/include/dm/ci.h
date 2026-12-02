// CI pipelines session (transport-free): GitHub Actions and GitLab CI. See protocol/README.md, "CI pipelines".
//
// The platform runs poll() in a worker thread and gives the session a blocking HTTPS GET. The session finds the
// pipelines the token's user triggered, follows them in near real time, and publishes on the bus:
//   ci             {"state", "error", "runs": [run…]} newest first (see CiRun for the fields)
//   sys/toast      when one of the user's pipelines fails (or succeeds, when asked)
#pragma once

#include <cmath>
#include <functional>
#include <map>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "cJSON.h"
#include "dm/bus.h"

namespace dm {

/**
 * @description Allocator of the CI model: through cJSON's hooks, so in PSRAM on the device. A pipeline's jobs
 * make hundreds of small strings, and under 4 KB the default malloc takes the scarce internal RAM (Wi-Fi then
 * ran out of receive buffers).
 */
template <typename T>
struct CiAllocator {
  using value_type = T;
  CiAllocator() = default;
  template <typename U>
  CiAllocator(const CiAllocator<U> &) {}
  T *allocate(size_t n) {
    void *p = cJSON_malloc(n * sizeof(T));
    // Exceptions are off on the device: out of PSRAM is fatal anyway
    if (!p) abort();
    return static_cast<T *>(p);
  }
  void deallocate(T *p, size_t) { cJSON_free(p); }
  template <typename U>
  bool operator==(const CiAllocator<U> &) const { return true; }
  template <typename U>
  bool operator!=(const CiAllocator<U> &) const { return false; }
};

using CiString = std::basic_string<char, std::char_traits<char>, CiAllocator<char>>;
template <typename T>
using CiVector = std::vector<T, CiAllocator<T>>;
template <typename K, typename V>
using CiMap = std::map<K, V, std::less<K>, CiAllocator<std::pair<const K, V>>>;

/**
 * @description Copies a std::string into the CI heap.
 */
inline CiString ci_string(const std::string &text) { return CiString(text.data(), text.size()); }

/**
 * @description Answer of the platform's HTTP GET.
 */
struct CiResponse {
  int status = 0;     // HTTP status, 0 on a network error
  std::string body;   // empty for a 304
  std::string etag;   // ETag response header, if any
};

/**
 * @description Blocking HTTPS GET. Headers are "Name: value" lines. Called from the poll() thread only.
 */
using CiHttp = std::function<CiResponse(const std::string &url, const std::vector<std::string> &headers)>;

/**
 * @description What the session follows, from the settings.
 */
struct CiConfig {
  bool github = false;
  std::string github_token;
  std::vector<std::string> github_repos;  // "owner/name"; empty = repos the user pushed to lately
  bool gitlab = false;
  std::string gitlab_url = "https://gitlab.com";
  std::string gitlab_token;
  std::vector<std::string> gitlab_projects;  // "group/project" paths; empty = the projects the user was active in lately
  std::vector<std::string> events;           // normalized events to keep (see CiRun::event); empty = all
  std::string branch;                        // only this branch, empty = all
  bool notify_success = false;               // toast when a pipeline succeeds, not only when it fails
};

/**
 * @description A job of a pipeline.
 */
struct CiJob {
  CiString name, status, url;
  double started = NAN, duration = NAN;  // Unix seconds, seconds
  long long order = 0;                   // creation order (GitLab job id), for the stage order
};

/**
 * @description A stage: GitLab's stage, or on GitHub one job (matrix variants of a job grouped together).
 */
struct CiStage {
  CiString name, status;
  CiVector<CiJob> jobs;
};

/**
 * @description One pipeline (GitLab) or workflow run (GitHub), in the common model.
 * Statuses: "pending", "running", "success", "failed", "canceled", "skipped", "manual".
 * Events: "push", "pull_request" (GitHub PR and GitLab MR), "schedule", "manual", "other".
 */
struct CiRun {
  CiString provider;  // "github" or "gitlab"
  CiString id;        // run / pipeline id
  CiString repo;      // "owner/name" (GitHub) or project path (GitLab)
  CiString project;   // API id of the repo: "owner/name" (GitHub) or the numeric project id (GitLab)
  CiString title;     // commit or PR title
  CiString workflow;  // GitHub workflow name, empty on GitLab
  CiString ref, event, status, url, sha;
  double created = NAN, started = NAN, finished = NAN;  // Unix seconds
  CiVector<CiStage> stages;
  CiString jobs_status;  // run status when the jobs were last read, empty = never read
};

/**
 * @description Normalized status of a stage from its jobs' statuses, GitLab style.
 */
CiString ci_stage_status(const CiVector<CiJob> &jobs);

/**
 * @description True for "pending" and "running".
 */
bool ci_active(const CiString &status);

/**
 * @description Keeps the text drawable by the screen's Latin-1 fonts: other characters become "?" (emoji are
 * dropped), control characters become spaces, and only the first line is kept.
 */
CiString ci_screen_text(const char *text);

struct SettingsData;

/**
 * @description Session configuration from the settings (comma-separated lists split and trimmed).
 */
CiConfig make_ci_config(const SettingsData &settings);

class CiProvider;

/**
 * @description Follows the CI pipelines of the configured accounts. Thread-safe; poll() runs on one thread.
 */
class CiSession {
 public:
  // Pipelines of each forge in the "ci" bus value (newest first), so that one forge never crowds out the other
  static constexpr size_t MAX_RUNS = 10;
  // Poll period of a repo with an active pipeline, of the others, and of the repo discovery (seconds)
  static constexpr int ACTIVE_SECONDS = 10;
  static constexpr int IDLE_SECONDS = 30;
  static constexpr int QUIET_SECONDS = 120;  // repos without any pipeline for an hour
  static constexpr int DISCOVER_SECONDS = 180;

  explicit CiSession(Bus &bus);
  ~CiSession();

  /**
   * @description Sets the platform's HTTP GET. Call once before the first poll().
   */
  void set_http(CiHttp http);

  /**
   * @description Called when poll() should run early (new settings). May run under no lock, any thread.
   */
  std::function<void()> on_wake;

  /**
   * @description Replaces the configuration and forgets the pipelines. Any thread.
   */
  void configure(const CiConfig &config);

  /**
   * @description Makes the next poll() read every repo, whatever their timing. Any thread.
   */
  void refresh();

  /**
   * @description Does the requests that are due, publishes the result, and returns how long to wait before
   * the next call (seconds). Blocking; one thread only.
   */
  int poll();

  /**
   * @description Checks a token for the editor: "github" or "gitlab" (with its instance URL).
   * @returns True with the user's login in `out`, else false with a French message.
   */
  bool test(const std::string &provider, const std::string &url, const std::string &token, std::string &out);

  /**
   * @description Last "ci" bus value, for GET /api/ci.
   */
  std::string status_json();

 private:
  struct Repo {
    std::string project, path;
    double next = 0;          // monotonic time of the next runs request
    double last_active = -1;  // last time one of its pipelines was active (monotonic seconds)
  };
  struct Account {
    std::unique_ptr<CiProvider> provider;
    std::string login, error;
    std::vector<Repo> repos;
    double next_discover = 0;
    bool fixed = false;  // repos come from the settings, no discovery
  };

  void poll_account(Account &account, double now, unsigned generation);
  void merge_runs(CiVector<CiRun> runs);
  bool keep(const CiRun &run) const;
  void notify_locked(const CiRun &before, const CiRun &after, std::vector<std::string> &toasts) const;
  cJSON *tree_locked(bool with_accounts) const;
  /**
   * @description The pipelines of the "ci" value: the newest MAX_RUNS of each forge, newest first.
   */
  std::vector<const CiRun *> shown_locked() const;
  void publish(bool with_accounts);

  Bus &bus_;
  std::mutex mutex_;
  CiHttp http_;
  CiConfig config_;
  CiConfig round_;  // copy of config_ for the current poll round (poll thread only)
  std::string last_json_;
  std::vector<Account> accounts_;
  // Every pipeline seen, by "provider:id"
  CiMap<CiString, CiRun> runs_;
  std::string state_ = "off";
  unsigned generation_ = 0;  // bumped by configure(): a poll round of the old settings drops its results
  bool reset_ = true;        // configure() asks poll() to rebuild the accounts
  bool first_round_ = true;
  bool force_ = false;       // refresh(): every repo is due  // no toast for the pipelines found by the first round
};

}  // namespace dm
