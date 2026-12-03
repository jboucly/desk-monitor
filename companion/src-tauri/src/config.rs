//! Companion settings, stored as JSON in the app's config folder.

use serde::{Deserialize, Serialize};
use std::path::PathBuf;

/// Address used when the user has not typed one: the screen announces itself with mDNS.
pub const DEFAULT_HOST: &str = "desk-monitor.local";

#[derive(Clone, Debug, Default, Serialize, Deserialize)]
pub struct Config {
    /// Screen address ("desk-monitor.local", "192.168.1.50", "localhost:8081" for the simulator).
    #[serde(default)]
    pub host: String,
    /// Token given by the screen at pairing time.
    #[serde(default)]
    pub token: String,
    /// Last IP:port that answered, tried first so that a slow name lookup does not delay the link.
    #[serde(default)]
    pub last_address: String,
    /// Secret the Claude Code hooks send to the local hook server (generated once).
    #[serde(default)]
    pub claude_token: String,
    /// Language of the screen, last told by it ("fr", "en"); empty until the first connection.
    #[serde(default)]
    pub language: String,
}

impl Config {
    /// Creates the hook secret on first use.
    pub fn ensure_claude_token(&mut self) -> bool {
        if !self.claude_token.is_empty() {
            return false;
        }
        use std::hash::{BuildHasher, Hasher};
        // RandomState is seeded from the OS random source: two of them give 128 random bits
        let part = || {
            let mut hasher = std::collections::hash_map::RandomState::new().build_hasher();
            hasher.write_u128(std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap_or_default().as_nanos());
            hasher.finish()
        };
        self.claude_token = format!("{:016x}{:016x}", part(), part());
        true
    }

    /// Address to connect to, falling back to the mDNS name.
    pub fn host_or_default(&self) -> String {
        if self.host.trim().is_empty() {
            DEFAULT_HOST.to_string()
        } else {
            self.host.trim().to_string()
        }
    }
}

/// Reads and writes the config file.
#[derive(Clone)]
pub struct ConfigStore {
    path: PathBuf,
}

impl ConfigStore {
    pub fn new(dir: PathBuf) -> Self {
        Self { path: dir.join("config.json") }
    }

    pub fn load(&self) -> Config {
        std::fs::read_to_string(&self.path)
            .ok()
            .and_then(|text| serde_json::from_str(&text).ok())
            .unwrap_or_default()
    }

    pub fn save(&self, config: &Config) {
        if let Some(dir) = self.path.parent() {
            let _ = std::fs::create_dir_all(dir);
        }
        match serde_json::to_string_pretty(config) {
            Ok(text) => {
                if let Err(e) = std::fs::write(&self.path, text) {
                    log::error!("cannot save {}: {e}", self.path.display());
                }
            }
            Err(e) => log::error!("cannot serialize the config: {e}"),
        }
    }
}
