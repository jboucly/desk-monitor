// CI pipelines in the simulator: the HTTPS transport (libcurl), a fake forge and the poll thread.
#pragma once

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "dm/ci.h"

namespace sim {

/**
 * @description Blocking GET with libcurl for dm::CiSession: status, body and ETag.
 */
dm::CiResponse ci_http_get(const std::string &url, const std::vector<std::string> &headers);

/**
 * @description Fake GitHub and GitLab answering the session's requests (headless runs, --mock-ci): the user
 * "dev" has a GitHub pipeline that goes through its stages, a finished PR pipeline, and a failed GitLab
 * pipeline. Thread-safe.
 */
class MockForge {
 public:
  /**
   * @description Answers one API request like the real forge would.
   */
  dm::CiResponse get(const std::string &url, const std::vector<std::string> &headers);

  /**
   * @description Sets the state of the moving pipeline: "pending", "running", "failed" or "success".
   */
  void set_state(const std::string &state);

  /**
   * @description Moves the pipeline one step forward (live runs), starting over after its end.
   */
  void advance();

 private:
  std::string github_runs(const std::string &repo);
  std::string github_jobs(const std::string &run);

  std::mutex mutex_;
  int step_ = 2;  // 0 pending, 1..4 the jobs run one after the other, 5 success, 6 failed
  long base_ = 0;  // Unix time the moving pipeline was created
};

/**
 * @description Runs dm::CiSession::poll() in a background thread, woken early by wake().
 */
class CiWorker {
 public:
  ~CiWorker();

  /**
   * @description Starts the thread.
   */
  void start(dm::CiSession &session);

  /**
   * @description Makes the thread poll now.
   */
  void wake();

 private:
  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable cv_;
  bool woken_ = false, stop_ = false;
};

}  // namespace sim
