//! Language of the companion's messages: the screen's language once it is known (see
//! protocol/README.md, "PC link"), else the one saved in the config, else the system's.

use std::sync::atomic::{AtomicU8, Ordering};

/// Languages the screen and the companion share, as the codes the protocol uses.
const CODES: [&str; 2] = ["fr", "en"];

/// Index in CODES of the current language.
static CURRENT: AtomicU8 = AtomicU8::new(0);

/// Sets the current language from a protocol code. Returns false (and changes nothing) for an
/// unknown code.
pub fn set(code: &str) -> bool {
    match CODES.iter().position(|c| *c == code) {
        Some(index) => {
            CURRENT.store(index as u8, Ordering::Relaxed);
            true
        }
        None => false,
    }
}

/// Code of the current language ("fr", "en").
pub fn code() -> &'static str {
    CODES[CURRENT.load(Ordering::Relaxed) as usize]
}

/// True when messages must be in English.
pub fn is_en() -> bool {
    code() == "en"
}

/// Language of the system ("fr" for any French locale, else "en"), used until the screen tells its own.
pub fn system() -> &'static str {
    match sys_locale::get_locale() {
        Some(locale) if locale.to_lowercase().starts_with("fr") => "fr",
        _ => "en",
    }
}

/// Message in the current language: `tr!("French {x}", "English {x}")` formats one of the two,
/// with the variables of the caller.
macro_rules! tr {
    ($fr:literal, $en:literal $(,)?) => {
        if $crate::i18n::is_en() {
            format!($en)
        } else {
            format!($fr)
        }
    };
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn switches_language_and_formats_messages() {
        let name = "F13";
        assert!(set("en"));
        assert_eq!(tr!("touche « {name} » inconnue", "unknown key “{name}”"), "unknown key “F13”");
        assert!(!set("de"));
        assert_eq!(code(), "en");
        assert!(set("fr"));
        assert_eq!(tr!("touche « {name} » inconnue", "unknown key “{name}”"), "touche « F13 » inconnue");
    }
}
