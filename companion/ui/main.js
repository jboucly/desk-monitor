// Companion window: shows the link to the screen, pairing, screen address, permissions, language, autostart.
// Texts come from i18n.js (t, applyTexts), loaded first.
const { invoke } = window.__TAURI__.core;
const { listen } = window.__TAURI__.event;

const $ = (id) => document.getElementById(id);

/**
 * @description Dot color of each link status; the label is the "status_<status>" text.
 */
const STATUS_COLORS = {
  connecting: 'warn',
  connected: 'ok',
  pair_required: 'warn',
  pairing: 'warn',
  offline: 'crit',
};

/**
 * @description Last states received, rendered again when the language changes.
 */
let lastState = null;
let lastClaude = null;

/**
 * @description Renders the link state sent by the Rust side.
 * @param {{status: string, host: string, custom_host: string, paired: boolean, message: string, editor_url: string, language: string}} state
 */
function render(state) {
  lastState = state;
  if (state.language && state.language !== language) {
    applyTexts(state.language);
    if (lastClaude) renderClaude(lastClaude);
    if (!forgetTimer) resetForget();
  }
  $('language').value = language;
  const color = STATUS_COLORS[state.status];
  $('status').textContent = color ? t(`status_${state.status}`) : state.status;
  $('dot').className = `dot ${color ?? ''}`;
  $('message').textContent = state.message;
  $('host').textContent = state.host;
  if (document.activeElement !== $('host-input')) $('host-input').value = state.custom_host;
  $('pair-start').hidden = state.status !== 'pair_required';
  const pairing = state.status === 'pairing';
  if (pairing && $('pair-form').hidden) setTimeout(() => $('code').focus(), 0);
  $('pair-form').hidden = !pairing;
  $('forget-button').hidden = !state.paired;
  $('editor-button').disabled = !state.editor_url;
  $('editor-button').title = state.editor_url || t('screen_unreachable');
}

/**
 * @description Shows the Accessibility card on macOS while key presses are not allowed.
 */
async function refreshAccessibility() {
  $('accessibility-card').hidden = await invoke('accessibility', { prompt: false });
}

/**
 * @description Renders the Claude Code switches and the number of sessions followed.
 * @param {{hooks: boolean, statusline: boolean, error: string, sessions: number}} state
 */
function renderClaude(state) {
  lastClaude = state;
  $('claude-hooks').checked = state.hooks;
  $('claude-statusline').checked = state.statusline;
  const count = state.sessions === 1 ? t('sessions_one') : t('sessions_many', { count: state.sessions });
  $('claude-message').textContent = state.error || (state.hooks ? count : '');
}

/**
 * @description Reads the Claude Code state again (the settings may have changed outside the app).
 */
async function refreshClaude() {
  renderClaude(await invoke('claude_state'));
}

for (const [id, part] of [
  ['claude-hooks', 'hooks'],
  ['claude-statusline', 'statusline'],
]) {
  $(id).addEventListener('change', async (event) => {
    try {
      renderClaude(await invoke('set_claude', { part, enabled: event.target.checked }));
    } catch (error) {
      // Back to the real state, then show why (rendering clears the message)
      await refreshClaude().catch(() => {});
      $('claude-message').textContent = String(error);
    }
  });
}

$('pair-button').addEventListener('click', () => invoke('start_pairing'));

$('editor-button').addEventListener('click', () => {
  invoke('open_editor').catch((error) => ($('message').textContent = t('open_editor_failed', { error })));
});

$('pair-form').addEventListener('submit', (event) => {
  event.preventDefault();
  const code = $('code').value.replace(/\D/g, '');
  if (code.length === 6) invoke('submit_code', { code });
  $('code').value = '';
});

$('host-form').addEventListener('submit', (event) => {
  event.preventDefault();
  invoke('set_host', { host: $('host-input').value });
  $('host-input').blur();
});

$('accessibility-button').addEventListener('click', async () => {
  await invoke('accessibility', { prompt: true });
  setTimeout(refreshAccessibility, 3000);
});

/**
 * @description Pending confirmation of the forget button. A native confirm() dialog would blur
 * the overlay, which hides it: the button asks for a second click instead.
 */
let forgetTimer = null;

/**
 * @description Puts the forget button back in its first state.
 */
function resetForget() {
  clearTimeout(forgetTimer);
  forgetTimer = null;
  $('forget-button').textContent = t('forget');
}

$('forget-button').addEventListener('click', () => {
  if (forgetTimer) {
    resetForget();
    invoke('forget');
    return;
  }
  $('forget-button').textContent = t('forget_confirm');
  forgetTimer = setTimeout(resetForget, 4000);
});

document.addEventListener('keydown', (event) => {
  if (event.key === 'Escape') invoke('hide_overlay');
});

$('language').addEventListener('change', (event) => {
  // The screen answers with its new language, which comes back in the link state
  invoke('set_language', { language: event.target.value });
});

$('autostart').addEventListener('change', (event) => {
  invoke(event.target.checked ? 'plugin:autostart|enable' : 'plugin:autostart|disable');
});

applyTexts(language);
listen('link-state', (event) => render(event.payload));
invoke('link_state').then(render);
invoke('plugin:autostart|is_enabled').then((enabled) => ($('autostart').checked = enabled));
refreshAccessibility();
refreshClaude();
window.addEventListener('focus', refreshAccessibility);
window.addEventListener('focus', refreshClaude);
