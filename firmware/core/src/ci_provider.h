// CI providers of the pipelines session (private to core): one per forge API.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "dm/ci.h"
#include "dm/json.h"

namespace dm {

/**
 * @description A repo found by the discovery.
 */
struct CiRepoRef {
  std::string project;  // API id
  std::string path;     // display path
};

/**
 * @description Talks to one forge's REST API and turns its answers into the common model. Called from the
 * poll() thread without the session's lock.
 */
class CiProvider {
 public:
  CiProvider(CiHttp http, std::string base, std::string token)
      : http_(std::move(http)), base_(std::move(base)), token_(std::move(token)) {}
  virtual ~CiProvider() = default;

  virtual const char *name() const = 0;

  /**
   * @description Login of the token's user. Returns false with a French message in `error`.
   */
  virtual bool user(std::string &login, std::string &error) = 0;

  /**
   * @description Repos the user pushed to or worked on lately, most recent first.
   */
  virtual bool discover(std::vector<CiRepoRef> &out, std::string &error) = 0;

  /**
   * @description Resolves a repo typed in the settings ("owner/name", "group/sub/project").
   */
  virtual bool resolve(const std::string &path, CiRepoRef &out, std::string &error) = 0;

  /**
   * @description Latest pipelines of a repo triggered by `login`, newest first.
   * @param changed Set to false when the forge answered "not modified": `out` is left empty.
   */
  virtual bool runs(const CiRepoRef &repo, const std::string &login, CiVector<CiRun> &out, bool &changed,
                    std::string &error) = 0;

  /**
   * @description Reads the jobs of a pipeline into its stages, and fills what the list lacked (title, times).
   */
  virtual bool jobs(CiRun &run, std::string &error) = 0;

  /**
   * @description HTTP status of the last request (0 on a network error).
   */
  int last_status() const { return last_status_; }

 protected:
  /**
   * @description GET of an API path with the token, remembering ETags: a 304 returns true with `changed`
   * false and no tree.
   * @param cache False for a one-time read: no ETag is sent or remembered.
   */
  bool get(const std::string &path, json::Ptr &tree, bool &changed, std::string &error, bool cache = true);

  /**
   * @description Header carrying the token.
   */
  virtual std::string auth_header() const = 0;

  /**
   * @description Error text of an HTTP status, in French.
   */
  static std::string http_error(int status);

  CiHttp http_;
  std::string base_, token_;
  CiMap<CiString, CiString> etags_;  // by path
  int last_status_ = 0;
};

/**
 * @description Creates the GitHub provider (api.github.com).
 */
std::unique_ptr<CiProvider> make_github_provider(CiHttp http, const std::string &token);

/**
 * @description Creates the GitLab provider of an instance ("https://gitlab.com" when empty).
 */
std::unique_ptr<CiProvider> make_gitlab_provider(CiHttp http, const std::string &base, const std::string &token);

}  // namespace dm
