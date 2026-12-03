//! WebSocket link to the screen: hello / pairing / metrics / actions (see protocol/README.md, "PC link").

use crate::actions;
use crate::claude::Claude;
use crate::config::{Config, ConfigStore};
use crate::media::{Media, Snapshot};
use crate::metrics::Collector;
use futures_util::{SinkExt, StreamExt};
use serde::Serialize;
use serde_json::{json, Value};
use std::net::SocketAddr;
use std::sync::{Arc, Mutex};
use std::time::Duration;
use tauri::{AppHandle, Emitter};
use tokio::sync::mpsc;
use tokio_tungstenite::tungstenite::Message;

/// What the window shows. Sent to it as the "link-state" event.
#[derive(Clone, Debug, Serialize)]
pub struct LinkState {
    /// connecting, connected, pair_required, pairing, offline
    pub status: String,
    /// Address being used
    pub host: String,
    /// Address typed by the user (empty: automatic)
    pub custom_host: String,
    pub paired: bool,
    /// Last error or hint, in the current language (i18n)
    pub message: String,
    /// Web editor served by the screen; empty while it is not reachable
    pub editor_url: String,
    /// Language of the window and of the messages ("fr", "en"): the screen's one
    pub language: String,
}

/// Requests from the window to the link task.
#[derive(Debug)]
pub enum Command {
    StartPairing,
    SubmitCode(String),
    SetHost(String),
    Forget,
    /// Language chosen in the window ("fr", "en")
    SetLanguage(String),
}

/// Shared handle used by the Tauri commands.
#[derive(Clone)]
pub struct Link {
    pub state: Arc<Mutex<LinkState>>,
    pub commands: mpsc::UnboundedSender<Command>,
}

const RETRY_DELAY: Duration = Duration::from_secs(3);
const METRICS_PERIOD: Duration = Duration::from_secs(1);

/// Starts the link task. It reconnects forever.
pub fn start(app: AppHandle, store: ConfigStore, media: Media, claude: Claude) -> Link {
    let config = store.load();
    let state = Arc::new(Mutex::new(LinkState {
        status: "connecting".into(),
        host: config.host_or_default(),
        custom_host: config.host.clone(),
        paired: !config.token.is_empty(),
        message: String::new(),
        editor_url: String::new(),
        language: crate::i18n::code().to_string(),
    }));
    let (tx, rx) = mpsc::unbounded_channel();
    let link = Link { state: state.clone(), commands: tx };
    tauri::async_runtime::spawn(run(app, store, config, state, rx, media, claude));
    link
}

/// Updates the shared state and tells the window.
fn publish(app: &AppHandle, state: &Arc<Mutex<LinkState>>, update: impl FnOnce(&mut LinkState)) {
    let snapshot = {
        let mut s = state.lock().unwrap();
        update(&mut s);
        s.clone()
    };
    let _ = app.emit("link-state", snapshot);
}

/// Why a connection ended.
enum End {
    Retry,
    Reconnect,
}

async fn run(
    app: AppHandle,
    store: ConfigStore,
    mut config: Config,
    state: Arc<Mutex<LinkState>>,
    mut commands: mpsc::UnboundedReceiver<Command>,
    media: Media,
    claude: Claude,
) {
    let collector = Arc::new(Mutex::new(Collector::new()));
    loop {
        let host = config.host_or_default();
        publish(&app, &state, |s| {
            s.status = "connecting".into();
            s.host = host.clone();
            s.custom_host = config.host.clone();
            s.paired = !config.token.is_empty();
            s.editor_url.clear();
        });
        let end = match connect(&host, &config.last_address).await {
            Ok((socket, address)) => {
                log::info!("connected to {address}");
                if config.last_address != address.to_string() {
                    config.last_address = address.to_string();
                    store.save(&config);
                }
                publish(&app, &state, |s| s.editor_url = editor_url(address));
                let end = session(&app, &store, &mut config, &state, &mut commands, &collector, &media, &claude, socket).await;
                // Approvals waiting for this screen go back to the terminal
                claude.set_screen(false);
                end
            }
            Err(e) => {
                log::warn!("cannot reach {host}: {e}");
                publish(&app, &state, |s| {
                    s.status = "offline".into();
                    s.message = tr!("Écran introuvable à l'adresse {host} ({e})", "Screen not found at {host} ({e})");
                });
                End::Retry
            }
        };
        if let End::Retry = end {
            // Wait, but react at once to a new address typed meanwhile
            tokio::select! {
                _ = tokio::time::sleep(RETRY_DELAY) => {}
                Some(cmd) = commands.recv() => apply_offline_command(&app, &store, &mut config, &state, cmd),
            }
        }
    }
}

/// Commands received while not connected: only the address, "forget" and the language make sense.
fn apply_offline_command(app: &AppHandle, store: &ConfigStore, config: &mut Config, state: &Arc<Mutex<LinkState>>, cmd: Command) {
    match cmd {
        Command::SetHost(host) => {
            config.host = host;
            config.last_address.clear();
            store.save(config);
        }
        Command::Forget => {
            config.token.clear();
            store.save(config);
        }
        Command::SetLanguage(language) => apply_language(app, store, config, state, &language),
        Command::StartPairing | Command::SubmitCode(_) => {}
    }
}

/// Switches the companion to a language of the screen, remembers it and tells the window.
/// An unknown code (from a newer screen) is ignored.
fn apply_language(app: &AppHandle, store: &ConfigStore, config: &mut Config, state: &Arc<Mutex<LinkState>>, language: &str) {
    if !crate::i18n::set(language) {
        return;
    }
    if config.language != language {
        config.language = language.to_string();
        store.save(config);
    }
    publish(app, state, |s| s.language = language.to_string());
}

type Socket = tokio_tungstenite::WebSocketStream<tokio::net::TcpStream>;

/// Splits "host" or "host:port" (port 80 by default).
fn split_host(host: &str) -> (String, u16) {
    match host.rsplit_once(':') {
        Some((name, port)) if !name.contains(':') => match port.parse() {
            Ok(port) => (name.to_string(), port),
            Err(_) => (host.to_string(), 80),
        },
        _ => (host.trim_matches(['[', ']']).to_string(), 80),
    }
}

/// IPv4 addresses of a name. Asking for IPv4 only matters for "desk-monitor.local": a lookup of any
/// family also waits for the IPv6 answer, which the screen never sends (seconds of delay).
fn lookup_ipv4(name: &str, port: u16) -> Vec<SocketAddr> {
    let hints = dns_lookup::AddrInfoHints {
        flags: 0,
        address: dns_lookup::AddrFamily::Inet.into(),
        socktype: dns_lookup::SockType::Stream.into(),
        protocol: 0,
    };
    match dns_lookup::getaddrinfo(Some(name), Some(&port.to_string()), Some(hints)) {
        Ok(found) => found.filter_map(Result::ok).map(|info| info.sockaddr).collect(),
        Err(_) => Vec::new(),
    }
}

/// Addresses to try, in order.
async fn resolve(name: &str, port: u16) -> Result<Vec<SocketAddr>, String> {
    if let Ok(ip) = name.parse::<std::net::IpAddr>() {
        return Ok(vec![SocketAddr::new(ip, port)]);
    }
    let owned = name.to_string();
    let ipv4 = tokio::task::spawn_blocking(move || lookup_ipv4(&owned, port));
    if let Ok(Ok(found)) = tokio::time::timeout(Duration::from_secs(6), ipv4).await {
        if !found.is_empty() {
            return Ok(found);
        }
    }
    // No IPv4 answer: any family, as a last resort
    match tokio::time::timeout(Duration::from_secs(8), tokio::net::lookup_host((name, port))).await {
        Ok(Ok(found)) => Ok(found.collect()),
        Ok(Err(e)) => Err(tr!("nom introuvable ({e})", "name not found ({e})")),
        Err(_) => Err(tr!("nom introuvable (délai dépassé)", "name not found (timeout)")),
    }
}

/// Connects to the screen: the last address that worked first, then the resolved ones.
/// Returns the socket and the address that answered.
async fn connect(host: &str, last_address: &str) -> Result<(Socket, SocketAddr), String> {
    let (name, port) = split_host(host);
    let mut last_error = tr!("aucune adresse", "no address");

    let cached: Option<SocketAddr> = last_address.parse().ok();
    if let Some(address) = cached {
        match attempt(address, host).await {
            Ok(socket) => return Ok((socket, address)),
            Err(e) => last_error = e,
        }
    }
    let mut addresses = match resolve(&name, port).await {
        Ok(found) => found,
        Err(e) if cached.is_some() => return Err(format!("{last_error} ; {e}")),
        Err(e) => return Err(e),
    };
    addresses.sort_by_key(|a| a.is_ipv6());
    addresses.dedup();
    for address in addresses.into_iter().filter(|a| Some(*a) != cached) {
        match attempt(address, host).await {
            Ok(socket) => return Ok((socket, address)),
            Err(e) => last_error = e,
        }
    }
    Err(last_error)
}

/// Web editor of the screen whose link answered at `address`. The IP rather than the name: the
/// WebView would resolve desk-monitor.local again, slowly. The device serves both on port 80; the
/// simulator listens for the link on its HTTP port + 1.
fn editor_url(address: SocketAddr) -> String {
    let ip = match address.ip() {
        std::net::IpAddr::V6(ip) => format!("[{ip}]"),
        ip => ip.to_string(),
    };
    match address.port() {
        80 => format!("http://{ip}/"),
        port => format!("http://{ip}:{}/", port.saturating_sub(1)),
    }
}

/// Opens the TCP connection and the WebSocket on one address.
async fn attempt(address: SocketAddr, host: &str) -> Result<Socket, String> {
    let stream = match tokio::time::timeout(Duration::from_secs(3), tokio::net::TcpStream::connect(address)).await {
        Ok(Ok(stream)) => stream,
        Ok(Err(e)) => return Err(tr!("{address} : {e}", "{address}: {e}")),
        Err(_) => return Err(tr!("{address} : délai dépassé", "{address}: timeout")),
    };
    let _ = stream.set_nodelay(true);
    let url = format!("ws://{host}/api/pc");
    match tokio::time::timeout(Duration::from_secs(5), tokio_tungstenite::client_async(url.as_str(), stream)).await {
        Ok(Ok((socket, _))) => Ok(socket),
        Ok(Err(e)) => Err(tr!("{address} : {e}", "{address}: {e}")),
        Err(_) => Err(tr!("{address} : pas de réponse WebSocket", "{address}: no WebSocket answer")),
    }
}

/// Name shown on the screen: the computer name on macOS, the host name elsewhere.
fn computer_name() -> String {
    #[cfg(target_os = "macos")]
    if let Ok(out) = std::process::Command::new("/usr/sbin/scutil").args(["--get", "ComputerName"]).output() {
        let name = String::from_utf8_lossy(&out.stdout).trim().to_string();
        if !name.is_empty() {
            return name;
        }
    }
    hostname::get()
        .map(|h| h.to_string_lossy().trim_end_matches(".local").to_string())
        .unwrap_or_else(|_| "PC".into())
}

fn os_name() -> &'static str {
    if cfg!(target_os = "macos") {
        "macos"
    } else if cfg!(windows) {
        "windows"
    } else {
        "linux"
    }
}

async fn session(
    app: &AppHandle,
    store: &ConfigStore,
    config: &mut Config,
    state: &Arc<Mutex<LinkState>>,
    commands: &mut mpsc::UnboundedReceiver<Command>,
    collector: &Arc<Mutex<Collector>>,
    media: &Media,
    claude: &Claude,
    socket: Socket,
) -> End {
    let mut media_updates = media.updates.clone();
    let mut claude_snapshot = claude.snapshot.clone();
    let mut claude_asks = claude.asks.clone();
    let mut claude_detail = claude.detail.clone();
    // Cover already on the screen during this connection
    let mut sent_art: Option<String> = None;
    let (mut write, mut read) = socket.split();
    // Action results come back from other tasks through this channel
    let (out_tx, mut out_rx) = mpsc::unbounded_channel::<Value>();

    let hello = json!({
        "type": "hello",
        "name": computer_name(),
        "os": os_name(),
        "version": env!("CARGO_PKG_VERSION"),
        "token": config.token,
    });
    if write.send(Message::text(hello.to_string())).await.is_err() {
        return End::Retry;
    }

    let mut welcomed = false;
    let mut media_synced = false;
    let mut ticker = tokio::time::interval(METRICS_PERIOD);
    loop {
        // Right after the welcome, the screen gets the current media and cover
        if welcomed && !media_synced {
            media_synced = true;
            let snapshot = media_updates.borrow_and_update().clone();
            // Claude Code sessions and the approvals already waiting
            claude.set_screen(true);
            let mut messages = media_messages(&snapshot, &mut sent_art);
            messages.push(claude_snapshot.borrow_and_update().clone());
            messages.push(claude_asks.borrow_and_update().clone());
            for message in messages {
                if write.send(Message::text(message.to_string())).await.is_err() {
                    return End::Retry;
                }
            }
        }
        let outgoing: Option<Value> = tokio::select! {
            incoming = read.next() => {
                let text = match incoming {
                    Some(Ok(Message::Text(text))) => text.to_string(),
                    Some(Ok(Message::Close(_))) | None | Some(Err(_)) => break,
                    Some(Ok(_)) => continue,
                };
                let Ok(msg) = serde_json::from_str::<Value>(&text) else { continue };
                handle_message(app, store, config, state, media, claude, &out_tx, &mut welcomed, &msg)
            }
            _ = ticker.tick() => {
                if welcomed {
                    let collector = collector.clone();
                    tokio::task::spawn_blocking(move || collector.lock().unwrap().sample()).await.ok()
                } else {
                    // Keeps the link alive while the user types the pairing code
                    Some(json!({ "type": "ping" }))
                }
            }
            Some(result) = out_rx.recv() => Some(result),
            Ok(()) = media_updates.changed(), if media_synced => {
                let snapshot = media_updates.borrow_and_update().clone();
                let mut failed = false;
                for message in media_messages(&snapshot, &mut sent_art) {
                    if write.send(Message::text(message.to_string())).await.is_err() {
                        failed = true;
                        break;
                    }
                }
                if failed {
                    break;
                }
                None
            }
            Ok(()) = claude_snapshot.changed(), if media_synced => Some(claude_snapshot.borrow_and_update().clone()),
            Ok(()) = claude_asks.changed(), if media_synced => Some(claude_asks.borrow_and_update().clone()),
            // Data of the detail view open on the screen, if any
            Ok(()) = claude_detail.changed(), if media_synced => {
                let detail = claude_detail.borrow_and_update().clone();
                detail.get("view").is_some().then_some(detail)
            }
            Some(cmd) = commands.recv() => match cmd {
                Command::StartPairing => Some(json!({ "type": "pair_start" })),
                Command::SubmitCode(code) => Some(json!({ "type": "pair", "code": code.trim() })),
                Command::SetHost(host) => {
                    config.host = host;
                    config.last_address.clear();
                    store.save(config);
                    return End::Reconnect;
                }
                Command::Forget => {
                    config.token.clear();
                    store.save(config);
                    return End::Reconnect;
                }
                // The screen answers with a "language" frame, which switches the companion too;
                // before the welcome, only the companion changes
                Command::SetLanguage(language) => {
                    if welcomed {
                        Some(json!({ "type": "set_language", "language": language }))
                    } else {
                        apply_language(app, store, config, state, &language);
                        None
                    }
                }
            },
        };
        if let Some(message) = outgoing {
            if write.send(Message::text(message.to_string())).await.is_err() {
                break;
            }
        }
    }
    publish(app, state, |s| {
        s.status = "offline".into();
        s.message = tr!("Connexion à l'écran perdue", "Connection to the screen lost");
    });
    End::Retry
}

/// Messages that bring the screen up to date: the cover first when it changed, then the media
/// (an empty `media` when nothing plays).
fn media_messages(snapshot: &Snapshot, sent_art: &mut Option<String>) -> Vec<Value> {
    let mut messages = Vec::new();
    if let Some(art) = &snapshot.art {
        if sent_art.as_deref() != Some(art.id.as_str()) {
            messages.push(art.message.clone());
            *sent_art = Some(art.id.clone());
        }
    }
    messages.push(snapshot.media.clone().unwrap_or_else(|| json!({ "type": "media" })));
    messages
}

/// Reacts to one message of the screen. Returns a message to send back, if any.
fn handle_message(
    app: &AppHandle,
    store: &ConfigStore,
    config: &mut Config,
    state: &Arc<Mutex<LinkState>>,
    media: &Media,
    claude: &Claude,
    out: &mpsc::UnboundedSender<Value>,
    welcomed: &mut bool,
    msg: &Value,
) -> Option<Value> {
    match msg.get("type").and_then(Value::as_str).unwrap_or("") {
        "welcome" => {
            *welcomed = true;
            // A screen too old to name its language keeps the companion's one
            if let Some(language) = msg.get("language").and_then(Value::as_str) {
                apply_language(app, store, config, state, language);
            }
            publish(app, state, |s| {
                s.status = "connected".into();
                s.paired = true;
                s.message.clear();
            });
            None
        }
        "pair_required" => {
            publish(app, state, |s| {
                s.status = "pair_required".into();
                s.paired = false;
                s.message = if config.token.is_empty() {
                    String::new()
                } else {
                    tr!("L'écran ne reconnaît plus ce PC : appaire-le à nouveau", "The screen no longer knows this PC: pair it again")
                };
            });
            None
        }
        "language" => {
            if let Some(language) = msg.get("language").and_then(Value::as_str) {
                apply_language(app, store, config, state, language);
            }
            None
        }
        "pair_pending" => {
            publish(app, state, |s| {
                s.status = "pairing".into();
                s.message.clear();
            });
            None
        }
        "paired" => {
            config.token = msg.get("token").and_then(Value::as_str).unwrap_or("").to_string();
            store.save(config);
            None
        }
        "error" => {
            let code = msg.get("code").and_then(Value::as_str).unwrap_or("");
            let text = msg.get("message").and_then(Value::as_str).map(str::to_string).unwrap_or_else(|| tr!("Erreur", "Error"));
            publish(app, state, |s| {
                if code == "pair_expired" {
                    s.status = "pair_required".into();
                }
                s.message = text;
            });
            None
        }
        "media_cmd" => {
            if let Some(cmd) = msg.get("cmd").and_then(Value::as_str) {
                media.command(cmd);
            }
            None
        }
        "claude_view" => {
            let id = msg.get("id").and_then(Value::as_str).unwrap_or("");
            claude.set_view(msg.get("view").and_then(Value::as_str), id);
            None
        }
        "claude_answer" => {
            let id = msg.get("id").and_then(Value::as_str).unwrap_or("");
            claude.answer(id, msg.get("decision").and_then(Value::as_str).unwrap_or("ask"));
            None
        }
        "action" => {
            let id = msg.get("id").cloned().unwrap_or(Value::Null);
            let action = msg.get("action").cloned().unwrap_or(Value::Null);
            run_action(app.clone(), id, action, out.clone());
            None
        }
        _ => None,
    }
}

/// Runs an action off the link task and queues its result. Key presses run on the main thread.
fn run_action(app: AppHandle, id: Value, action: Value, out: mpsc::UnboundedSender<Value>) {
    let reply = move |result: Result<(), String>| {
        if let Err(e) = &result {
            log::warn!("action failed: {e}");
        }
        let _ = out.send(match result {
            Ok(()) => json!({ "type": "action_result", "id": id, "ok": true }),
            Err(e) => json!({ "type": "action_result", "id": id, "ok": false, "error": e }),
        });
    };
    if actions::is_keys(&action) {
        if !crate::accessibility_granted(false) {
            reply(Err(tr!(
                "Autorise l'app Desk Monitor dans Réglages Système, Accessibilité",
                "Allow the Desk Monitor app in System Settings, Accessibility"
            )));
            return;
        }
        let keys = action.get("keys").and_then(Value::as_str).unwrap_or("").to_string();
        let _ = app.run_on_main_thread(move || reply(actions::press_keys(&keys)));
    } else {
        tauri::async_runtime::spawn_blocking(move || reply(actions::run(&action)));
    }
}

#[cfg(test)]
mod tests {
    use super::{editor_url, split_host};

    #[test]
    fn splits_host_and_port() {
        assert_eq!(split_host("desk-monitor.local"), ("desk-monitor.local".into(), 80));
        assert_eq!(split_host("localhost:8081"), ("localhost".into(), 8081));
        assert_eq!(split_host("192.168.1.50"), ("192.168.1.50".into(), 80));
    }

    #[test]
    fn editor_url_of_device_and_simulator() {
        assert_eq!(editor_url("192.168.1.50:80".parse().unwrap()), "http://192.168.1.50/");
        assert_eq!(editor_url("127.0.0.1:8081".parse().unwrap()), "http://127.0.0.1:8080/");
        assert_eq!(editor_url("[fe80::1]:80".parse().unwrap()), "http://[fe80::1]/");
    }
}
