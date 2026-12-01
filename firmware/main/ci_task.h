// CI pipelines on the device: the HTTPS transport of dm::CiSession and its poll task.
#pragma once

#include <string>
#include <vector>

#include "dm/ci.h"

namespace dm::esp32 {

/**
 * @description Blocking HTTPS GET for the CI session. The connection to the last host is kept open between
 * requests (no new TLS handshake every 10 s). Thread-safe: one request at a time.
 */
CiResponse ci_http_get(const std::string &url, const std::vector<std::string> &headers);

/**
 * @description Starts the poll task (stack in PSRAM): it waits for the network, then calls session.poll() as it asks.
 */
void ci_start(CiSession &session);

/**
 * @description Makes the task poll right away (new settings).
 */
void ci_wake();

}  // namespace dm::esp32
