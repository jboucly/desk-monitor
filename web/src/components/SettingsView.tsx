// Device settings: Wi-Fi, Home Assistant, weather location, time zone, display and language, PIN, paired PC, 3D printer, CI pipelines.
import { useEffect, useState } from 'preact/hooks';

import { api, searchPlace, type Place } from '../api';
import { PRINTER_DRIVERS, PRINTER_MODELS } from '../generated/printers';
import { LANGUAGES, language, setLanguage, t, type Language, type TextKey } from '../i18n';
import type { CiState, PrinterState, Settings } from '../types';
import { ask } from './Dialog';

// Text keys of the printer states shown under the form
const PRINTER_STATES: Record<PrinterState['state'], TextKey> = {
  off: 'settings.printer_state.off',
  connecting: 'settings.printer_state.connecting',
  offline: 'settings.printer_state.offline',
  idle: 'settings.printer_state.idle',
  printing: 'settings.printer_state.printing',
  paused: 'settings.printer_state.paused',
  finished: 'settings.printer_state.finished',
  stopped: 'settings.printer_state.stopped',
  error: 'settings.printer_state.error',
};

// Pipeline events the screen can keep (comma-separated in the settings, none = all)
const CI_EVENTS: [string, TextKey][] = [
  ['push', 'settings.ci_event.push'],
  ['pull_request', 'settings.ci_event.pull_request'],
  ['schedule', 'settings.ci_event.schedule'],
  ['manual', 'settings.ci_event.manual'],
  ['other', 'settings.ci_event.other'],
];

// Models grouped by brand, for the <optgroup>s of the picker
const PRINTER_BRANDS = [...new Set(PRINTER_MODELS.map((m) => m.brand))];

// POSIX time zones (the ESP32 has no tz database)
const TIMEZONES: [TextKey, string][] = [
  ['settings.tz.central_europe', 'CET-1CEST,M3.5.0,M10.5.0/3'],
  ['settings.tz.uk', 'GMT0BST,M3.5.0/1,M10.5.0'],
  ['settings.tz.eastern_europe', 'EET-2EEST,M3.5.0/3,M10.5.0/4'],
  ['settings.tz.utc', 'UTC0'],
  ['settings.tz.us_east', 'EST5EDT,M3.2.0,M11.1.0'],
  ['settings.tz.us_pacific', 'PST8PDT,M3.2.0,M11.1.0'],
  ['settings.tz.reunion', '<+04>-4'],
  ['settings.tz.antilles', 'AST4'],
  ['settings.tz.new_caledonia', '<+11>-11'],
  ['settings.tz.tokyo', 'JST-9'],
];

/**
 * @description Settings form. Secrets are write-only: an empty field keeps the stored value.
 */
export function SettingsView({ onError, onSaved }: { onError: (error: unknown) => void; onSaved: (message: string) => void }) {
  const [settings, setSettings] = useState<Settings | null>(null);
  const [draft, setDraft] = useState<Settings | null>(null);
  const [query, setQuery] = useState('');
  const [places, setPlaces] = useState<Place[]>([]);
  const [printer, setPrinter] = useState<PrinterState | null>(null);
  const [ci, setCi] = useState<CiState | null>(null);
  const [ciTest, setCiTest] = useState<Record<string, string>>({});

  useEffect(() => {
    api.getSettings().then((s) => (setSettings(s), setDraft(structuredClone(s))), onError);
  }, []);

  // Live connection state of the printer while the settings are open
  useEffect(() => {
    const poll = () => {
      api.getPrinter().then(setPrinter, () => setPrinter(null));
      api.getCi().then(setCi, () => setCi(null));
    };
    poll();
    const timer = setInterval(poll, 3000);
    return () => clearInterval(timer);
  }, []);

  if (!draft || !settings) return <div class="panel">{t('common.loading')}</div>;

  const set = <K extends keyof Settings>(key: K, patch: Partial<Settings[K]>) => setDraft({ ...draft, [key]: { ...draft[key], ...patch } });

  const save = async () => {
    try {
      const saved = await api.putSettings(draft);
      setSettings(saved);
      setDraft(structuredClone(saved));
      // The editor follows the language the screen accepted
      setLanguage(saved.display.language);
      onSaved(t('settings.saved'));
    } catch (e) {
      onError(e);
    }
  };

  const forgetPc = async () => {
    const message = t('settings.forget_pc_ask', { name: settings.pc.name || t('settings.this_pc') });
    if (!(await ask(message, { confirmLabel: t('settings.forget'), danger: true }))) return;
    try {
      const saved = await api.putSettings({ pc: { name: '', forget: true } });
      setSettings(saved);
      setDraft(structuredClone(saved));
      onSaved(t('settings.pc_forgotten'));
    } catch (e) {
      onError(e);
    }
  };

  const setCiPart = <K extends 'github' | 'gitlab'>(key: K, patch: Partial<Settings['ci'][K]>) =>
    setDraft({ ...draft, ci: { ...draft.ci, [key]: { ...draft.ci[key], ...patch } } });

  const events = draft.ci.events.split(/[\s,;]+/).filter(Boolean);
  const toggleEvent = (event: string, on: boolean) => {
    const next = on ? [...events, event] : events.filter((e) => e !== event);
    setDraft({ ...draft, ci: { ...draft.ci, events: next.join(',') } });
  };

  const testCi = async (provider: 'github' | 'gitlab') => {
    setCiTest({ ...ciTest, [provider]: t('settings.ci_checking') });
    try {
      const token = draft.ci[provider].token ?? '';
      const { result } = await api.testCi(provider, token, provider === 'gitlab' ? draft.ci.gitlab.url : '');
      setCiTest((tests) => ({ ...tests, [provider]: `✓ ${result}` }));
    } catch (e) {
      setCiTest((tests) => ({ ...tests, [provider]: `✗ ${(e as Error).message}` }));
    }
  };

  const ciAccount = (provider: 'github' | 'gitlab') => ci?.accounts?.find((a) => a.provider === provider);

  const search = async () => setPlaces(query.trim() ? await searchPlace(query.trim()) : []);
  const custom = !TIMEZONES.some(([, tz]) => tz === draft.time.timezone);

  return (
    <div class="settings">
      <section class="panel">
        <h3>Wi-Fi</h3>
        <label class="field">
          <span>{t('settings.wifi_ssid')}</span>
          <input value={draft.wifi.ssid} onInput={(e) => set('wifi', { ssid: e.currentTarget.value })} />
        </label>
        <label class="field">
          <span>{t('settings.wifi_password')} {settings.wifi.has_password && <em>{t('settings.stored')}</em>}</span>
          <input type="password" placeholder={settings.wifi.has_password ? '••••••••' : ''} onInput={(e) => set('wifi', { password: e.currentTarget.value })} />
        </label>
        <small class="hint">{t('settings.wifi_hint')}</small>
      </section>

      <section class="panel">
        <h3>Home Assistant</h3>
        <label class="field">
          <span>{t('settings.ha_url')}</span>
          <input value={draft.ha.url} placeholder="http://homeassistant.local:8123" onInput={(e) => set('ha', { url: e.currentTarget.value })} />
        </label>
        <label class="field">
          <span>{t('settings.ha_token')} {settings.ha.has_token && <em>{t('settings.stored')}</em>}</span>
          <input type="password" placeholder={settings.ha.has_token ? '••••••••' : t('settings.ha_token_placeholder')} onInput={(e) => set('ha', { token: e.currentTarget.value })} />
        </label>
      </section>

      <section class="panel">
        <h3>{t('settings.weather')}</h3>
        <p>
          {t('settings.weather_place')} <strong>{draft.weather.name}</strong>{' '}
          <span class="muted">
            ({draft.weather.lat.toFixed(3)}, {draft.weather.lon.toFixed(3)})
          </span>
        </p>
        <div class="row">
          <input placeholder={t('settings.weather_search')} value={query} onInput={(e) => setQuery(e.currentTarget.value)} onKeyDown={(e) => e.key === 'Enter' && search()} />
          <button class="ghost" onClick={search}>
            {t('settings.search')}
          </button>
        </div>
        {places.length > 0 && (
          <ul class="places">
            {places.map((p) => (
              <li key={`${p.latitude},${p.longitude}`}>
                <button
                  class="ghost"
                  onClick={() => (set('weather', { name: p.name, lat: p.latitude, lon: p.longitude }), setPlaces([]))}
                >
                  {p.name} <span class="muted">{[p.admin1, p.country].filter(Boolean).join(', ')}</span>
                </button>
              </li>
            ))}
          </ul>
        )}
        <label class="field">
          <span>{t('settings.timezone')}</span>
          <select value={custom ? 'custom' : draft.time.timezone} onChange={(e) => e.currentTarget.value !== 'custom' && set('time', { timezone: e.currentTarget.value })}>
            {TIMEZONES.map(([label, tz]) => (
              <option key={tz} value={tz}>
                {t(label)}
              </option>
            ))}
            <option value="custom">{t('settings.tz.custom')}</option>
          </select>
        </label>
        {custom && <input value={draft.time.timezone} onInput={(e) => set('time', { timezone: e.currentTarget.value })} />}
      </section>

      <section class="panel">
        <h3>{t('settings.display')}</h3>
        <label class="field">
          <span>{t('settings.brightness', { value: draft.display.brightness })}</span>
          <input type="range" min={5} max={100} value={draft.display.brightness} onInput={(e) => set('display', { brightness: Number(e.currentTarget.value) })} />
        </label>
        <label class="field">
          <span>{t('settings.sleep')}</span>
          <input type="number" min={0} max={240} value={draft.display.sleep_minutes} onInput={(e) => set('display', { sleep_minutes: Number(e.currentTarget.value) })} />
        </label>
        <label class="field">
          <span>{t('settings.language')}</span>
          <select value={draft.display.language ?? language()} onChange={(e) => set('display', { language: e.currentTarget.value as Language })}>
            {(Object.entries(LANGUAGES) as [Language, string][]).map(([code, name]) => (
              <option key={code} value={code}>
                {name}
              </option>
            ))}
          </select>
        </label>
        <small class="hint">{t('settings.language_hint')}</small>
      </section>

      <section class="panel">
        <h3>{t('settings.computer')}</h3>
        {settings.pc?.paired ? (
          <div class="row">
            <span>
              {t('settings.paired_with')} <strong>{settings.pc.name || t('settings.a_pc')}</strong>
            </span>
            <button class="ghost" onClick={forgetPc}>
              {t('settings.forget_pc')}
            </button>
          </div>
        ) : (
          <small class="hint">{t('settings.no_pc')}</small>
        )}
      </section>

      <section class="panel">
        <h3>{t('widget.printer')}</h3>
        <label class="field">
          <span>{t('settings.printer_model')}</span>
          <select value={draft.printer.model} onChange={(e) => set('printer', { model: e.currentTarget.value })}>
            <option value="">{t('settings.no_printer')}</option>
            {PRINTER_BRANDS.map((brand) => (
              <optgroup key={brand} label={brand}>
                {PRINTER_MODELS.filter((m) => m.brand === brand).map((m) => (
                  <option key={m.id} value={m.id}>
                    {m.name}
                    {m.tested ? '' : ` ${t('settings.untested')}`}
                  </option>
                ))}
              </optgroup>
            ))}
          </select>
        </label>
        {draft.printer.model && (
          <>
            <div class="row">
              <label class="field">
                <span>{t('settings.printer_ip')}</span>
                <input value={draft.printer.host} placeholder="192.168.1.60" onInput={(e) => set('printer', { host: e.currentTarget.value.trim() })} />
              </label>
              <label class="field narrow">
                <span>Port</span>
                <input
                  type="number"
                  min={0}
                  max={65535}
                  value={draft.printer.port || ''}
                  placeholder={String(PRINTER_DRIVERS[PRINTER_MODELS.find((m) => m.id === draft.printer.model)?.driver ?? '']?.port ?? '')}
                  onInput={(e) => set('printer', { port: Number(e.currentTarget.value) || 0 })}
                />
              </label>
            </div>
            <small class="hint">
              {PRINTER_DRIVERS[PRINTER_MODELS.find((m) => m.id === draft.printer.model)?.driver ?? '']?.label[language()]}.{' '}
              {t('settings.printer_hint')}
            </small>
          </>
        )}
        {settings.printer.model && printer && (
          <p>
            {t('settings.state')} <strong>{PRINTER_STATES[printer.state] ? t(PRINTER_STATES[printer.state]) : printer.state}</strong>
            {printer.name && printer.state !== 'off' && <span class="muted"> · {printer.name}</span>}
          </p>
        )}
      </section>

      <section class="panel">
        <h3>{t('widget.ci_pipelines')}</h3>
        <small class="hint">{t('settings.ci_hint')}</small>

        <label class="check">
          <input type="checkbox" checked={draft.ci.github.enabled} onChange={(e) => setCiPart('github', { enabled: e.currentTarget.checked })} /> GitHub
          Actions
        </label>
        {draft.ci.github.enabled && (
          <>
            <label class="field">
              <span>{t('settings.token')} {settings.ci.github.has_token && <em>{t('settings.stored')}</em>}</span>
              <div class="row">
                <input
                  type="password"
                  placeholder={settings.ci.github.has_token ? '••••••••' : t('settings.github_token_placeholder')}
                  onInput={(e) => setCiPart('github', { token: e.currentTarget.value })}
                />
                <button class="ghost" onClick={() => testCi('github')}>
                  {t('settings.test')}
                </button>
              </div>
            </label>
            {ciTest.github && <small class="hint">{ciTest.github}</small>}
            <label class="field">
              <span>{t('settings.github_repos')}</span>
              <input value={draft.ci.github.repos} placeholder={t('settings.github_repos_placeholder')} onInput={(e) => setCiPart('github', { repos: e.currentTarget.value })} />
            </label>
            {settings.ci.github.has_token && (
              <label class="check">
                <input type="checkbox" checked={!!draft.ci.github.clear_token} onChange={(e) => setCiPart('github', { clear_token: e.currentTarget.checked })} />{' '}
                {t('settings.clear_token')}
              </label>
            )}
            {ciAccount('github') && (
              <p class="small">
                {ciAccount('github')!.error ? (
                  <span class="error">{ciAccount('github')!.error}</span>
                ) : (
                  <>
                    {t('settings.connected')} <strong>{ciAccount('github')!.login}</strong> · {t('settings.repos_followed', { count: ciAccount('github')!.repos })}
                  </>
                )}
              </p>
            )}
          </>
        )}

        <label class="check">
          <input type="checkbox" checked={draft.ci.gitlab.enabled} onChange={(e) => setCiPart('gitlab', { enabled: e.currentTarget.checked })} /> GitLab CI
        </label>
        {draft.ci.gitlab.enabled && (
          <>
            <label class="field">
              <span>{t('settings.instance')}</span>
              <input value={draft.ci.gitlab.url} placeholder="https://gitlab.com" onInput={(e) => setCiPart('gitlab', { url: e.currentTarget.value.trim() })} />
            </label>
            <label class="field">
              <span>{t('settings.token')} {settings.ci.gitlab.has_token && <em>{t('settings.stored')}</em>}</span>
              <div class="row">
                <input
                  type="password"
                  placeholder={settings.ci.gitlab.has_token ? '••••••••' : t('settings.gitlab_token_placeholder')}
                  onInput={(e) => setCiPart('gitlab', { token: e.currentTarget.value })}
                />
                <button class="ghost" onClick={() => testCi('gitlab')}>
                  {t('settings.test')}
                </button>
              </div>
            </label>
            {ciTest.gitlab && <small class="hint">{ciTest.gitlab}</small>}
            <label class="field">
              <span>{t('settings.gitlab_projects')}</span>
              <input value={draft.ci.gitlab.projects} placeholder={t('settings.gitlab_projects_placeholder')} onInput={(e) => setCiPart('gitlab', { projects: e.currentTarget.value })} />
            </label>
            {settings.ci.gitlab.has_token && (
              <label class="check">
                <input type="checkbox" checked={!!draft.ci.gitlab.clear_token} onChange={(e) => setCiPart('gitlab', { clear_token: e.currentTarget.checked })} />{' '}
                {t('settings.clear_token')}
              </label>
            )}
            {ciAccount('gitlab') && (
              <p class="small">
                {ciAccount('gitlab')!.error ? (
                  <span class="error">{ciAccount('gitlab')!.error}</span>
                ) : (
                  <>
                    {t('settings.connected')} <strong>{ciAccount('gitlab')!.login}</strong> · {t('settings.projects_followed', { count: ciAccount('gitlab')!.repos })}
                  </>
                )}
              </p>
            )}
          </>
        )}

        {(draft.ci.github.enabled || draft.ci.gitlab.enabled) && (
          <>
            <div class="field">
              <span>{t('settings.ci_events')}</span>
              <div class="row wrap">
                {CI_EVENTS.map(([event, label]) => (
                  <label key={event} class="check">
                    <input type="checkbox" checked={events.includes(event)} onChange={(e) => toggleEvent(event, e.currentTarget.checked)} /> {t(label)}
                  </label>
                ))}
              </div>
            </div>
            <label class="field">
              <span>{t('settings.ci_branch')}</span>
              <input value={draft.ci.branch} placeholder="main" onInput={(e) => setDraft({ ...draft, ci: { ...draft.ci, branch: e.currentTarget.value } })} />
            </label>
            <label class="check">
              <input
                type="checkbox"
                checked={draft.ci.notify_success}
                onChange={(e) => setDraft({ ...draft, ci: { ...draft.ci, notify_success: e.currentTarget.checked } })}
              />{' '}
              {t('settings.ci_notify_success')}
            </label>
          </>
        )}
      </section>

      <section class="panel">
        <h3>{t('settings.security')}</h3>
        <label class="field">
          <span>{t('settings.pin')} {settings.security.has_pin && <em>{t('settings.pin_active')}</em>}</span>
          <input type="password" inputMode="numeric" placeholder={t('settings.pin_placeholder')} onInput={(e) => set('security', { pin: e.currentTarget.value })} />
        </label>
        {settings.security.has_pin && (
          <label class="check">
            <input type="checkbox" checked={!!draft.security.clear_pin} onChange={(e) => set('security', { clear_pin: e.currentTarget.checked })} /> {t('settings.clear_pin')}
          </label>
        )}
        <small class="hint">{t('settings.pin_hint')}</small>
      </section>

      <div class="actions">
        <button class="primary" onClick={save}>
          {t('settings.save')}
        </button>
      </div>
    </div>
  );
}
