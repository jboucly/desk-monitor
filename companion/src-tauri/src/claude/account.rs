//! Plan limits read from the Claude account, as Claude Code's `/usage` reads them: the
//! `api/oauth/usage` endpoint (undocumented) with the OAuth token Claude Code keeps in the macOS
//! keychain (`Claude Code-credentials`) or in `~/.claude/.credentials.json`.
//!
//! The status line only runs in the terminal CLI and the desktop app records its samples rarely, so
//! without this the limits shown in VS Code were hours or days old. The request reads a counter of
//! the account: it does not use the model and costs no tokens.
//!
//! The token is only read, never refreshed: refreshing it would rotate the refresh token Claude Code
//! holds and log it out. When it expired, the poll waits until Claude Code renews it.

use super::Shared;
use serde_json::Value;
use std::sync::Arc;
use std::time::Duration;

const URL: &str = "https://api.anthropic.com/api/oauth/usage";
/// Time between two readings while the screen is connected
const EVERY: Duration = Duration::from_secs(60);
/// Wait after an error, a missing token or an expired one
const RETRY: Duration = Duration::from_secs(2 * 60);
/// Wait while no screen is connected
const IDLE: Duration = Duration::from_secs(5);

/// An OAuth access token and its expiry (Unix milliseconds, 0 when unknown).
struct Token {
    access: String,
    expires_at: i64,
}

impl Token {
    fn expired(&self) -> bool {
        self.expires_at > 0 && self.expires_at <= chrono::Utc::now().timestamp_millis()
    }
}

/// Polls the account's limits while the screen is connected, and hands them to the collector.
pub async fn poll(shared: Arc<Shared>) {
    let client = match reqwest::Client::builder().timeout(Duration::from_secs(10)).build() {
        Ok(client) => client,
        Err(e) => {
            log::warn!("Claude limits: no HTTP client: {e}");
            return;
        }
    };
    let mut token: Option<Token> = None;
    let mut warned = false;
    loop {
        if !shared.screen_connected() {
            tokio::time::sleep(IDLE).await;
            continue;
        }
        if token.as_ref().map_or(true, Token::expired) {
            token = read_token().await.filter(|t| !t.expired());
        }
        let wait = match &token {
            None => RETRY,
            Some(t) => match fetch(&client, &t.access).await {
                Ok(limits) => {
                    warned = false;
                    shared.limits_history.lock().unwrap().record(&limits);
                    *shared.account_limits.lock().unwrap() = Some(limits);
                    shared.wake();
                    EVERY
                }
                Err(Failure { status, retry_after }) => {
                    if !warned {
                        log::warn!("Claude limits: the account answered {status:?}");
                        warned = true;
                    }
                    // A refused token is read again: Claude Code may have renewed it
                    if matches!(status, Some(401 | 403)) {
                        token = None;
                    }
                    retry_after.unwrap_or(RETRY)
                }
            },
        };
        tokio::time::sleep(wait).await;
    }
}

/// A failed reading: the HTTP status (None for a network error) and the server's `Retry-After`.
struct Failure {
    status: Option<u16>,
    retry_after: Option<Duration>,
}

/// Reads the limits once, in the snapshot's shape (`source` = `account`).
async fn fetch(client: &reqwest::Client, access: &str) -> Result<Value, Failure> {
    let network = |_| Failure { status: None, retry_after: None };
    let response = client
        .get(URL)
        .bearer_auth(access)
        .header("anthropic-beta", "oauth-2025-04-20")
        .header("Accept", "application/json")
        .send()
        .await
        .map_err(network)?;
    let status = response.status();
    if !status.is_success() {
        let retry_after = response
            .headers()
            .get("retry-after")
            .and_then(|v| v.to_str().ok())
            .and_then(|v| v.parse::<u64>().ok())
            .map(|s| Duration::from_secs(s.clamp(60, 3600)));
        return Err(Failure { status: Some(status.as_u16()), retry_after });
    }
    let body: Value = serde_json::from_slice(&response.bytes().await.map_err(network)?).map_err(|_| Failure { status: Some(status.as_u16()), retry_after: None })?;
    let mut limits = super::statusline_limits(&body).ok_or(Failure { status: Some(status.as_u16()), retry_after: None })?;
    limits["source"] = "account".into();
    Ok(limits)
}

/// Reads Claude Code's OAuth token: the macOS keychain first, then the credentials file.
async fn read_token() -> Option<Token> {
    #[cfg(target_os = "macos")]
    {
        let output = tokio::process::Command::new("/usr/bin/security")
            .args(["find-generic-password", "-s", "Claude Code-credentials", "-w"])
            .output()
            .await
            .ok()
            .filter(|o| o.status.success());
        if let Some(token) = output.and_then(|o| parse_credentials(&String::from_utf8_lossy(&o.stdout))) {
            return Some(token);
        }
    }
    let path = super::claude_dir()?.join(".credentials.json");
    parse_credentials(&tokio::fs::read_to_string(path).await.ok()?)
}

/// `{"claudeAiOauth": {"accessToken", "expiresAt"}}`, as Claude Code stores it.
fn parse_credentials(text: &str) -> Option<Token> {
    let credentials: Value = serde_json::from_str(text.trim()).ok()?;
    let oauth = &credentials["claudeAiOauth"];
    let access = oauth["accessToken"].as_str().filter(|t| !t.is_empty())?.to_string();
    Some(Token { access, expires_at: oauth["expiresAt"].as_i64().unwrap_or(0) })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_credentials() {
        let token = parse_credentials(r#"{"claudeAiOauth":{"accessToken":"abc","expiresAt":1}}"#).unwrap();
        assert_eq!(token.access, "abc");
        assert!(token.expired());
        assert!(parse_credentials(r#"{"claudeAiOauth":{}}"#).is_none());
        assert!(parse_credentials("").is_none());
    }

    #[test]
    fn reads_account_limits() {
        let body = serde_json::json!({
            "five_hour": { "utilization": 12.0, "resets_at": "2026-12-02T18:00:00.000000+00:00" },
            "seven_day": { "utilization": 34.5, "resets_at": "2026-12-05T08:00:00+00:00" },
            "seven_day_opus": null
        });
        let limits = super::super::statusline_limits(&body).unwrap();
        assert_eq!(limits["five_hour"]["pct"], 12.0);
        assert_eq!(limits["week"]["pct"], 34.5);
        assert_eq!(limits["five_hour"]["resets_at"], 1796234400);
    }
}
