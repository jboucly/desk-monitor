//! System "Now Playing" (the media shown by the macOS Control Center, whatever the app: Music,
//! Spotify, Chrome, Safari…), sent to the screen as `media` and `media_art` messages.

use serde_json::{json, Map, Value};
use std::collections::hash_map::DefaultHasher;
use std::hash::{Hash, Hasher};
use std::sync::Arc;
use tokio::sync::watch;

/// Cover size on the screen, in pixels (square).
pub const COVER_SIZE: u32 = 160;

/// A cover ready for the screen.
pub struct Art {
    pub id: String,
    /// `media_art` message (RGB565 pixels in base64)
    pub message: Value,
    /// Dominant color, "#RRGGBB"
    pub color: String,
}

/// Latest now playing state. `media` is the `media` message, `None` when nothing plays.
#[derive(Clone, Default)]
pub struct Snapshot {
    pub media: Option<Value>,
    pub art: Option<Arc<Art>>,
}

/// Handle to the platform watcher.
#[derive(Clone)]
pub struct Media {
    pub updates: watch::Receiver<Snapshot>,
    #[allow(dead_code)]
    resources: Option<std::path::PathBuf>,
}

impl Media {
    /// Runs a command of the screen ("toggle", "next", "prev") on the current player.
    pub fn command(&self, cmd: &str) {
        #[cfg(target_os = "macos")]
        if let Some(dir) = &self.resources {
            macos::send(dir, cmd);
        }
        #[cfg(windows)]
        win::send(cmd);
        #[cfg(not(any(target_os = "macos", windows)))]
        let _ = cmd;
    }
}

/// Starts watching. `resources` is the folder holding the bundled `mediaremote/` adapter (macOS).
pub fn start(resources: Option<std::path::PathBuf>) -> Media {
    let (tx, rx) = watch::channel(Snapshot::default());
    #[cfg(target_os = "macos")]
    if let Some(dir) = resources.clone() {
        tauri::async_runtime::spawn(macos::watch(dir, tx));
    }
    #[cfg(windows)]
    win::watch(tx);
    #[cfg(not(any(target_os = "macos", windows)))]
    drop(tx);
    Media { updates: rx, resources }
}

/// Builds the `media` message from the adapter's now playing dictionary.
fn media_message(info: &Map<String, Value>, app: &str, color: Option<&str>, art_id: Option<&str>) -> Option<Value> {
    let title = info.get("title").and_then(Value::as_str).filter(|t| !t.trim().is_empty())?;
    let playing = info.get("playing").and_then(Value::as_bool).unwrap_or(false);
    let mut elapsed = info.get("elapsedTime").and_then(Value::as_f64);
    // elapsedTime is the position at `timestamp`: bring it to now while playing
    if let (true, Some(base), Some(stamp)) = (playing, elapsed, info.get("timestamp").and_then(Value::as_str)) {
        if let Some(age) = seconds_since(stamp) {
            let rate = info.get("playbackRate").and_then(Value::as_f64).unwrap_or(1.0);
            elapsed = Some(base + age.max(0.0) * rate);
        }
    }
    let mut m = json!({
        "type": "media",
        "title": clean(title),
        "artist": clean(info.get("artist").and_then(Value::as_str).unwrap_or("")),
        "album": clean(info.get("album").and_then(Value::as_str).unwrap_or("")),
        "app": app,
        "playing": playing,
    });
    if let Some(duration) = info.get("duration").and_then(Value::as_f64).filter(|d| *d > 0.0) {
        m["duration"] = json!((duration * 10.0).round() / 10.0);
    }
    if let Some(elapsed) = elapsed {
        m["elapsed"] = json!((elapsed * 10.0).round() / 10.0);
    }
    if let Some(color) = color {
        m["color"] = json!(color);
    }
    if let Some(id) = art_id {
        m["art"] = json!(id);
    }
    Some(m)
}

/// The screen's fonts are Latin-1: typographic punctuation becomes its ASCII form.
fn clean(text: &str) -> String {
    text.chars()
        .flat_map(|c| -> Vec<char> {
            match c {
                '\u{2018}' | '\u{2019}' | '\u{201B}' | '\u{2032}' => vec!['\''],
                '\u{201C}' | '\u{201D}' | '\u{201E}' => vec!['"'],
                '\u{2010}'..='\u{2015}' | '\u{2212}' => vec!['-'],
                '\u{2026}' => vec!['.', '.', '.'],
                '\u{00A0}' | '\u{2009}' | '\u{202F}' => vec![' '],
                c => vec![c],
            }
        })
        .collect()
}

/// Seconds elapsed since an ISO 8601 UTC time ("2026-10-28T16:05:40Z").
fn seconds_since(stamp: &str) -> Option<f64> {
    let (date, time) = stamp.trim_end_matches('Z').split_once('T')?;
    let mut d = date.split('-').map(|p| p.parse::<i64>().ok());
    let (y, mo, da) = (d.next()??, d.next()??, d.next()??);
    let mut t = time.split(':');
    let (h, mi) = (t.next()?.parse::<i64>().ok()?, t.next()?.parse::<i64>().ok()?);
    let s: f64 = t.next()?.parse().ok()?;
    // Days from the civil date (proleptic Gregorian calendar)
    let yy = if mo <= 2 { y - 1 } else { y };
    let era = if yy >= 0 { yy } else { yy - 399 } / 400;
    let yoe = yy - era * 400;
    let doy = (153 * (mo + if mo > 2 { -3 } else { 9 }) + 2) / 5 + da - 1;
    let days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    let then = days as f64 * 86400.0 + (h * 3600 + mi * 60) as f64 + s;
    let now = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).ok()?.as_secs_f64();
    Some(now - then)
}

/// Decodes an artwork, crops it to a square, scales it to the cover size and converts it to the
/// screen's pixel format (RGB565, little-endian). Also picks a dominant color for the controls.
fn prepare_art(bytes: &[u8]) -> Option<Art> {
    let image = image::load_from_memory(bytes).ok()?.to_rgb8();
    let side = image.width().min(image.height());
    let x = (image.width() - side) / 2;
    let y = (image.height() - side) / 2;
    let square = image::imageops::crop_imm(&image, x, y, side, side).to_image();
    let cover = image::imageops::resize(&square, COVER_SIZE, COVER_SIZE, image::imageops::FilterType::Triangle);

    let mut pixels = Vec::with_capacity((COVER_SIZE * COVER_SIZE * 2) as usize);
    for p in cover.pixels() {
        let [r, g, b] = p.0;
        let rgb565 = ((r as u16 >> 3) << 11) | ((g as u16 >> 2) << 5) | (b as u16 >> 3);
        pixels.extend_from_slice(&rgb565.to_le_bytes());
    }

    let mut hasher = DefaultHasher::new();
    bytes.hash(&mut hasher);
    let id = format!("{:016x}", hasher.finish());
    Some(Art {
        message: json!({
            "type": "media_art",
            "id": id,
            "w": COVER_SIZE,
            "h": COVER_SIZE,
            "data": base64_encode(&pixels),
        }),
        color: dominant_color(&cover),
        id,
    })
}

/// Average of the most colorful pixels, kept bright enough to be visible on the dark theme.
fn dominant_color(image: &image::RgbImage) -> String {
    let (mut r, mut g, mut b, mut n) = (0u64, 0u64, 0u64, 0u64);
    for p in image.pixels() {
        let [pr, pg, pb] = p.0;
        let max = pr.max(pg).max(pb) as i32;
        let min = pr.min(pg).min(pb) as i32;
        // Skip greys, near-blacks and near-whites
        if max - min < 40 || max < 60 || min > 220 {
            continue;
        }
        r += pr as u64;
        g += pg as u64;
        b += pb as u64;
        n += 1;
    }
    let (mut r, mut g, mut b) = if n > 0 { ((r / n) as f64, (g / n) as f64, (b / n) as f64) } else { (124.0, 156.0, 255.0) };
    let max = r.max(g).max(b);
    if max < 170.0 {
        let k = 170.0 / max.max(1.0);
        (r, g, b) = ((r * k).min(255.0), (g * k).min(255.0), (b * k).min(255.0));
    }
    format!("#{:02X}{:02X}{:02X}", r as u8, g as u8, b as u8)
}

fn base64_encode(data: &[u8]) -> String {
    const TABLE: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity(data.len().div_ceil(3) * 4);
    for chunk in data.chunks(3) {
        let n = (chunk[0] as u32) << 16 | (*chunk.get(1).unwrap_or(&0) as u32) << 8 | *chunk.get(2).unwrap_or(&0) as u32;
        out.push(TABLE[(n >> 18) as usize & 63] as char);
        out.push(TABLE[(n >> 12) as usize & 63] as char);
        out.push(if chunk.len() > 1 { TABLE[(n >> 6) as usize & 63] as char } else { '=' });
        out.push(if chunk.len() > 2 { TABLE[n as usize & 63] as char } else { '=' });
    }
    out
}

#[cfg(any(target_os = "macos", test))]
fn base64_decode(text: &str) -> Option<Vec<u8>> {
    let mut out = Vec::with_capacity(text.len() * 3 / 4);
    let (mut buffer, mut bits) = (0u32, 0);
    for c in text.bytes() {
        let value = match c {
            b'A'..=b'Z' => c - b'A',
            b'a'..=b'z' => c - b'a' + 26,
            b'0'..=b'9' => c - b'0' + 52,
            b'+' => 62,
            b'/' => 63,
            b'=' | b'\n' | b'\r' => continue,
            _ => return None,
        };
        buffer = (buffer << 6) | value as u32;
        bits += 6;
        if bits >= 8 {
            bits -= 8;
            out.push((buffer >> bits) as u8);
        }
    }
    Some(out)
}

#[cfg(target_os = "macos")]
mod macos {
    use super::*;
    use std::collections::HashMap;
    use std::path::{Path, PathBuf};
    use std::process::Stdio;
    use std::time::Duration;
    use tokio::io::{AsyncBufReadExt, BufReader};

    fn script(dir: &Path) -> PathBuf {
        dir.join("mediaremote-adapter.pl")
    }

    fn framework(dir: &Path) -> PathBuf {
        dir.join("MediaRemoteAdapter.framework")
    }

    /// MediaRemote command ids of the adapter's `send` command.
    pub fn send(dir: &Path, cmd: &str) {
        let id = match cmd {
            "toggle" => "2",
            "next" => "4",
            "prev" => "5",
            _ => return,
        };
        let _ = std::process::Command::new("/usr/bin/perl")
            .arg(script(dir))
            .arg(framework(dir))
            .args(["send", id])
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn();
    }

    /// Display name of an app from its bundle identifier ("tv.plex.labs.plexamp" → "Plexamp").
    fn app_name(bundle: &str, cache: &mut HashMap<String, String>) -> String {
        if let Some(name) = cache.get(bundle) {
            return name.clone();
        }
        let query = format!("kMDItemCFBundleIdentifier == '{}'", bundle.replace('\'', ""));
        let name = std::process::Command::new("/usr/bin/mdfind")
            .arg(query)
            .output()
            .ok()
            .and_then(|out| {
                String::from_utf8_lossy(&out.stdout)
                    .lines()
                    .next()
                    .and_then(|path| Path::new(path).file_stem().map(|s| s.to_string_lossy().into_owned()))
            })
            .unwrap_or_else(|| bundle.rsplit('.').next().unwrap_or(bundle).to_string());
        cache.insert(bundle.to_string(), name.clone());
        name
    }

    /// Runs the adapter's stream and publishes snapshots. Restarts it when it stops.
    pub async fn watch(dir: PathBuf, tx: watch::Sender<Snapshot>) {
        let mut names = HashMap::new();
        loop {
            let child = tokio::process::Command::new("/usr/bin/perl")
                .arg(script(&dir))
                .arg(framework(&dir))
                .args(["stream", "--debounce=150"])
                .stdout(Stdio::piped())
                .stderr(Stdio::null())
                .kill_on_drop(true)
                .spawn();
            let mut child = match child {
                Ok(child) => child,
                Err(e) => {
                    log::error!("media adapter does not start: {e}");
                    return;
                }
            };
            let mut lines = BufReader::new(child.stdout.take().unwrap()).lines();
            let mut info: Map<String, Value> = Map::new();
            let mut art: Option<Arc<Art>> = None;
            let mut art_source = String::new();

            while let Ok(Some(line)) = lines.next_line().await {
                let Ok(update) = serde_json::from_str::<Value>(&line) else { continue };
                let Some(payload) = update.get("payload").and_then(Value::as_object) else { continue };
                if update.get("diff").and_then(Value::as_bool) == Some(true) {
                    for (key, value) in payload {
                        if value.is_null() {
                            info.remove(key);
                        } else {
                            info.insert(key.clone(), value.clone());
                        }
                    }
                } else {
                    info = payload.clone();
                }

                // New artwork: decode and scale it off the async runtime
                let data = info.get("artworkData").and_then(Value::as_str).unwrap_or("").to_string();
                if data != art_source {
                    art_source = data.clone();
                    art = if data.is_empty() {
                        None
                    } else {
                        tokio::task::spawn_blocking(move || base64_decode(&data).and_then(|bytes| prepare_art(&bytes)))
                            .await
                            .ok()
                            .flatten()
                            .map(Arc::new)
                    };
                }

                let bundle = info.get("bundleIdentifier").and_then(Value::as_str).unwrap_or("").to_string();
                let app = if bundle.is_empty() { String::new() } else { app_name(&bundle, &mut names) };
                let media = media_message(&info, &app, art.as_ref().map(|a| a.color.as_str()), art.as_ref().map(|a| a.id.as_str()));
                let _ = tx.send(Snapshot { media, art: art.clone() });
            }
            let _ = child.kill().await;
            log::warn!("media adapter stopped, restarting");
            let _ = tx.send(Snapshot::default());
            tokio::time::sleep(Duration::from_secs(5)).await;
        }
    }
}

#[cfg(windows)]
mod win {
    //! Windows: the GlobalSystemMediaTransportControls (the media flyout of the volume keys),
    //! polled every second on a thread of its own, since the WinRT calls block.
    use super::*;
    use std::time::{Duration, Instant};
    use ::windows::Media::Control::{
        GlobalSystemMediaTransportControlsSessionManager as Manager, GlobalSystemMediaTransportControlsSessionPlaybackStatus as Status,
    };
    use ::windows::Storage::Streams::{DataReader, InputStreamOptions};

    const PERIOD: Duration = Duration::from_secs(1);
    /// A position further than this from the expected one is a seek, sent to the screen
    const SEEK_TOLERANCE: f64 = 2.0;

    /// Runs a command of the screen on the current session, off the caller's thread.
    pub fn send(cmd: &str) {
        let cmd = cmd.to_string();
        std::thread::spawn(move || {
            let result = (|| -> ::windows::core::Result<()> {
                let session = Manager::RequestAsync()?.join()?.GetCurrentSession()?;
                let _ = match cmd.as_str() {
                    "toggle" => session.TryTogglePlayPauseAsync()?.join()?,
                    "next" => session.TrySkipNextAsync()?.join()?,
                    "prev" => session.TrySkipPreviousAsync()?.join()?,
                    _ => return Ok(()),
                };
                Ok(())
            })();
            if let Err(e) = result {
                log::warn!("media command {cmd}: {e}");
            }
        });
    }

    /// Display name of a session's app from its AppUserModelID ("Spotify.exe",
    /// "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify", "MSEdge", "Microsoft.ZuneMusic_…!Microsoft.ZuneMusic").
    fn app_name(id: &str) -> String {
        // Chromium browsers register under a hash of their profile ("F0DC299D809B9700")
        if id.len() == 16 && id.chars().all(|c| c.is_ascii_hexdigit()) {
            thread_local!(static BROWSERS: std::cell::RefCell<std::collections::HashMap<String, String>> = Default::default());
            return BROWSERS.with(|cache| cache.borrow_mut().entry(id.to_string()).or_insert_with(running_browser).clone());
        }
        let name = id.rsplit('!').next().unwrap_or(id);
        let name = name.strip_suffix(".exe").or_else(|| name.strip_suffix(".EXE")).unwrap_or(name);
        let name = name.rsplit(['\\', '/']).next().unwrap_or(name);
        let lower = name.to_ascii_lowercase();
        let known = [
            ("zunemusic", "Media Player"),
            ("msedge", "Edge"),
            ("chrome", "Chrome"),
            ("firefox", "Firefox"),
            ("spotify", "Spotify"),
            ("vlc", "VLC"),
            ("deezer", "Deezer"),
            ("brave", "Brave"),
            ("opera", "Opera"),
        ];
        if let Some((_, display)) = known.iter().find(|(key, _)| lower.contains(key)) {
            return display.to_string();
        }
        let name = name.rsplit('.').next().unwrap_or(name);
        let mut chars = name.chars();
        chars.next().map(|c| c.to_uppercase().chain(chars).collect()).unwrap_or_default()
    }

    /// The first Chromium browser found running, for the sessions named by a hash.
    fn running_browser() -> String {
        use sysinfo::{ProcessRefreshKind, ProcessesToUpdate, System};
        let mut system = System::new();
        system.refresh_processes_specifics(ProcessesToUpdate::All, true, ProcessRefreshKind::nothing());
        let running = |exe: &str| system.processes().values().any(|p| p.name().eq_ignore_ascii_case(exe));
        [("chrome.exe", "Chrome"), ("brave.exe", "Brave"), ("vivaldi.exe", "Vivaldi"), ("opera.exe", "Opera"), ("msedge.exe", "Edge")]
            .iter()
            .find(|(exe, _)| running(exe))
            .map_or("Chrome", |(_, name)| name)
            .to_string()
    }

    /// What the screen shows, without the position (it moves on its own while playing).
    #[derive(Clone, PartialEq, Default)]
    struct Track {
        title: String,
        artist: String,
        album: String,
        app: String,
        playing: bool,
        duration: Option<f64>,
    }

    struct Reading {
        track: Track,
        /// Position now, in seconds
        elapsed: Option<f64>,
    }

    fn read(manager: &Manager) -> ::windows::core::Result<Option<(Reading, ::windows::Media::Control::GlobalSystemMediaTransportControlsSession)>> {
        let Ok(session) = manager.GetCurrentSession() else { return Ok(None) };
        let props = session.TryGetMediaPropertiesAsync()?.join()?;
        let playing = session.GetPlaybackInfo()?.PlaybackStatus()? == Status::Playing;
        let timeline = session.GetTimelineProperties()?;
        // TimeSpan counts 100 ns ticks
        let end = timeline.EndTime()?.Duration as f64 / 1e7 - timeline.StartTime()?.Duration as f64 / 1e7;
        let mut elapsed = timeline.Position()?.Duration as f64 / 1e7;
        if playing {
            // The position is the one of LastUpdatedTime (a FILETIME: 100 ns since 1601)
            let updated = timeline.LastUpdatedTime()?.UniversalTime;
            let now = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs_f64()).unwrap_or(0.0);
            let age = now - (updated as f64 / 1e7 - 11_644_473_600.0);
            if updated > 0 && (0.0..86_400.0).contains(&age) {
                elapsed += age;
            }
        }
        let track = Track {
            title: props.Title()?.to_string_lossy(),
            artist: props.Artist()?.to_string_lossy(),
            album: props.AlbumTitle()?.to_string_lossy(),
            app: app_name(&session.SourceAppUserModelId()?.to_string_lossy()),
            playing,
            duration: (end > 0.0).then_some(end),
        };
        let elapsed = (end > 0.0).then(|| elapsed.clamp(0.0, end));
        Ok(Some((Reading { track, elapsed }, session)))
    }

    /// Bytes of the current session's thumbnail (often a PNG or a JPEG).
    fn thumbnail(session: &::windows::Media::Control::GlobalSystemMediaTransportControlsSession) -> ::windows::core::Result<Vec<u8>> {
        let props = session.TryGetMediaPropertiesAsync()?.join()?;
        let stream = props.Thumbnail()?.OpenReadAsync()?.join()?;
        let size = stream.Size()? as u32;
        if size == 0 || size > 8 * 1024 * 1024 {
            return Ok(Vec::new());
        }
        let reader = DataReader::CreateDataReader(&stream)?;
        reader.SetInputStreamOptions(InputStreamOptions::ReadAhead)?;
        let loaded = reader.LoadAsync(size)?.join()?;
        let mut bytes = vec![0u8; loaded as usize];
        reader.ReadBytes(&mut bytes)?;
        Ok(bytes)
    }

    pub fn watch(tx: watch::Sender<Snapshot>) {
        std::thread::Builder::new()
            .name("media".into())
            .spawn(move || {
                let manager = loop {
                    match Manager::RequestAsync().and_then(|op| op.join()) {
                        Ok(manager) => break manager,
                        Err(e) => {
                            log::warn!("media session manager: {e}");
                            std::thread::sleep(Duration::from_secs(30));
                        }
                    }
                };
                let mut shown: Option<Track> = None;
                // Position sent last and when, to tell a seek from normal playback
                let mut sent_at: Option<(f64, Instant)> = None;
                let mut art: Option<Arc<Art>> = None;
                let mut art_key = String::new();
                // Thumbnails often come a moment after the title: try a few times per track
                let mut art_tries = 0;
                loop {
                    let reading = read(&manager).unwrap_or_else(|e| {
                        log::debug!("media read: {e}");
                        None
                    });
                    let reading = reading.filter(|(r, _)| !r.track.title.trim().is_empty());
                    match reading {
                        None => {
                            if shown.is_some() {
                                shown = None;
                                sent_at = None;
                                art = None;
                                art_key.clear();
                                let _ = tx.send(Snapshot::default());
                            }
                        }
                        Some((reading, session)) => {
                            // A new track (or a cover that came late): read the thumbnail again
                            let key = format!("{}\u{1}{}\u{1}{}\u{1}{}", reading.track.app, reading.track.title, reading.track.artist, reading.track.album);
                            let mut art_changed = false;
                            if key != art_key {
                                art_tries = 0;
                            }
                            if key != art_key || (art.is_none() && art_tries < 5) {
                                art_tries += 1;
                                let new_art = thumbnail(&session).ok().filter(|b| !b.is_empty()).and_then(|b| prepare_art(&b)).map(Arc::new);
                                art_changed = new_art.as_ref().map(|a| &a.id) != art.as_ref().map(|a| &a.id);
                                if key != art_key || new_art.is_some() {
                                    art = new_art;
                                }
                                art_key = key;
                            }
                            let expected = sent_at.map(|(pos, at)| {
                                if shown.as_ref().is_some_and(|t| t.playing) { pos + at.elapsed().as_secs_f64() } else { pos }
                            });
                            let seeked = match (reading.elapsed, expected) {
                                (Some(now), Some(expected)) => (now - expected).abs() > SEEK_TOLERANCE,
                                (a, b) => a.is_some() != b.is_some(),
                            };
                            if shown.as_ref() != Some(&reading.track) || art_changed || seeked {
                                let mut info = Map::new();
                                info.insert("title".into(), json!(reading.track.title));
                                info.insert("artist".into(), json!(reading.track.artist));
                                info.insert("album".into(), json!(reading.track.album));
                                info.insert("playing".into(), json!(reading.track.playing));
                                if let Some(d) = reading.track.duration {
                                    info.insert("duration".into(), json!(d));
                                }
                                if let Some(e) = reading.elapsed {
                                    info.insert("elapsedTime".into(), json!(e));
                                }
                                let media = media_message(&info, &reading.track.app, art.as_ref().map(|a| a.color.as_str()), art.as_ref().map(|a| a.id.as_str()));
                                sent_at = reading.elapsed.map(|e| (e, Instant::now()));
                                shown = Some(reading.track);
                                let _ = tx.send(Snapshot { media, art: art.clone() });
                            }
                        }
                    }
                    std::thread::sleep(PERIOD);
                }
            })
            .expect("media thread");
    }

    #[cfg(test)]
    mod tests {
        use super::*;

        #[test]
        fn app_names() {
            assert_eq!(app_name("Spotify.exe"), "Spotify");
            assert_eq!(app_name("SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify"), "Spotify");
            assert_eq!(app_name("Microsoft.ZuneMusic_8wekyb3d8bbwe!Microsoft.ZuneMusic"), "Media Player");
            assert_eq!(app_name("MSEdge"), "Edge");
            assert_eq!(app_name("foobar2000.exe"), "Foobar2000");
        }

        /// Prints what plays now: `cargo test windows_now_playing -- --ignored --nocapture`
        #[test]
        #[ignore]
        fn windows_now_playing() {
            let manager = Manager::RequestAsync().unwrap().join().unwrap();
            for session in manager.GetSessions().unwrap() {
                let status = session.GetPlaybackInfo().and_then(|i| i.PlaybackStatus()).map(|s| s.0).unwrap_or(-1);
                println!("session: {} status={status}", session.SourceAppUserModelId().unwrap_or_default());
            }
            match read(&manager).unwrap() {
                Some((r, session)) => {
                    let t = &r.track;
                    println!("{} | {} - {} ({}) playing={} {:?}/{:?}", t.app, t.artist, t.title, t.album, t.playing, r.elapsed, t.duration);
                    let bytes = thumbnail(&session).unwrap_or_default();
                    println!("thumbnail: {} bytes, decoded: {}", bytes.len(), prepare_art(&bytes).map(|a| a.color).unwrap_or_default());
                }
                None => println!("nothing plays"),
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cleans_typography() {
        assert_eq!(clean("L’été – “live”…"), "L'été - \"live\"...");
    }

    #[test]
    fn base64_round_trip() {
        let data = b"desk monitor";
        assert_eq!(base64_decode(&base64_encode(data)).unwrap(), data);
    }

    #[test]
    fn builds_media_message() {
        let info = json!({ "title": "Song", "artist": "A", "playing": false, "duration": 200.0, "elapsedTime": 12.0 });
        let m = media_message(info.as_object().unwrap(), "Plexamp", Some("#112233"), None).unwrap();
        assert_eq!(m["title"], "Song");
        assert_eq!(m["elapsed"], 12.0);
        assert_eq!(m["color"], "#112233");
        assert!(media_message(json!({ "playing": true }).as_object().unwrap(), "", None, None).is_none());
    }
}
