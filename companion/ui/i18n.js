// Texts of the companion window in each language of the screen (French and English).
// Elements carry data-i18n (text), data-i18n-html (trusted markup of this file) or
// data-i18n-placeholder; main.js calls applyTexts() whenever the language changes.

/**
 * @description Every text of the window, by language. Keys must exist in both languages.
 */
const TEXTS = {
  fr: {
    status_connecting: 'Connexion à l’écran…',
    status_connected: 'Connecté à l’écran',
    status_pair_required: 'Appairage nécessaire',
    status_pairing: 'Code affiché sur l’écran',
    status_offline: 'Écran injoignable',
    connecting: 'Connexion…',
    not_paired: 'Cet ordinateur n’est pas encore appairé avec l’écran.',
    pair: 'Appairer cet ordinateur',
    enter_code: 'Saisis le code affiché sur l’écran.',
    submit: 'Valider',
    open_editor: 'Ouvrir l’éditeur de l’écran',
    open_editor_failed: 'Impossible d’ouvrir l’éditeur : {error}',
    screen_unreachable: 'Écran injoignable',
    address_title: 'Adresse de l’écran',
    address_placeholder: 'Automatique (desk-monitor.local)',
    apply: 'Appliquer',
    address_hint: 'Vide = automatique. Une adresse IP marche aussi, et <code>localhost:8081</code> pour le simulateur.',
    claude_hooks: 'Sessions et autorisations sur l’écran',
    claude_hooks_hint:
      'Ajoute des hooks à <code>~/.claude/settings.json</code>. Les demandes d’autorisation réveillent l’écran, et tu y réponds directement.',
    claude_statusline: 'Limites du forfait depuis la status line',
    claude_statusline_hint:
      'Pour le terminal : ta status line actuelle reste affichée. Sinon, les limites viennent de l’app Claude.',
    sessions_one: '1 session en cours',
    sessions_many: '{count} sessions en cours',
    shortcuts_title: 'Raccourcis clavier',
    shortcuts_hint: 'macOS doit autoriser Desk Monitor à simuler des touches.',
    accessibility: 'Ouvrir l’autorisation Accessibilité',
    language: 'Langue (écran et application)',
    autostart: 'Lancer au démarrage de l’ordinateur',
    forget: 'Oublier l’appairage',
    forget_confirm: 'Confirmer (nouveau code requis)',
  },
  en: {
    status_connecting: 'Connecting to the screen…',
    status_connected: 'Connected to the screen',
    status_pair_required: 'Pairing needed',
    status_pairing: 'Code shown on the screen',
    status_offline: 'Screen unreachable',
    connecting: 'Connecting…',
    not_paired: 'This computer is not paired with the screen yet.',
    pair: 'Pair this computer',
    enter_code: 'Enter the code shown on the screen.',
    submit: 'Submit',
    open_editor: 'Open the screen’s editor',
    open_editor_failed: 'Cannot open the editor: {error}',
    screen_unreachable: 'Screen unreachable',
    address_title: 'Screen address',
    address_placeholder: 'Automatic (desk-monitor.local)',
    apply: 'Apply',
    address_hint: 'Empty = automatic. An IP address works too, and <code>localhost:8081</code> for the simulator.',
    claude_hooks: 'Sessions and approvals on the screen',
    claude_hooks_hint:
      'Adds hooks to <code>~/.claude/settings.json</code>. Approval requests wake the screen up, and you answer them there.',
    claude_statusline: 'Plan limits from the status line',
    claude_statusline_hint:
      'For the terminal: your current status line stays shown. Otherwise, the limits come from the Claude app.',
    sessions_one: '1 running session',
    sessions_many: '{count} running sessions',
    shortcuts_title: 'Keyboard shortcuts',
    shortcuts_hint: 'macOS must allow Desk Monitor to simulate key presses.',
    accessibility: 'Open the Accessibility permission',
    language: 'Language (screen and app)',
    autostart: 'Launch when the computer starts',
    forget: 'Forget the pairing',
    forget_confirm: 'Confirm (a new code is needed)',
  },
};

/**
 * @description Current language of the window: the screen's one, sent by the Rust side.
 */
let language = 'fr';

/**
 * @description Text of a key in the current language, with {name} placeholders filled from vars.
 * @param {string} key Key of TEXTS.
 * @param {Record<string, string | number>} [vars] Values of the placeholders.
 * @returns {string}
 */
function t(key, vars = {}) {
  const text = TEXTS[language]?.[key] ?? TEXTS.fr[key] ?? key;
  return text.replace(/\{(\w+)\}/g, (_, name) => String(vars[name] ?? ''));
}

/**
 * @description Switches the language and rewrites every marked element.
 * @param {string} next Language code ("fr", "en"); unknown codes keep the current language.
 */
function applyTexts(next) {
  if (TEXTS[next]) language = next;
  document.documentElement.lang = language;
  for (const el of document.querySelectorAll('[data-i18n]')) el.textContent = t(el.dataset.i18n);
  for (const el of document.querySelectorAll('[data-i18n-html]')) el.innerHTML = t(el.dataset.i18nHtml);
  for (const el of document.querySelectorAll('[data-i18n-placeholder]')) el.placeholder = t(el.dataset.i18nPlaceholder);
}
