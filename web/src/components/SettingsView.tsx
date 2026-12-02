// Device settings: Wi-Fi, Home Assistant, weather location, time zone, display, PIN, paired PC, 3D printer, CI pipelines.
import { useEffect, useState } from 'preact/hooks';

import { api, searchPlace, type Place } from '../api';
import { PRINTER_DRIVERS, PRINTER_MODELS } from '../generated/printers';
import type { CiState, PrinterState, Settings } from '../types';
import { ask } from './Dialog';

// French text of the printer states shown under the form
const PRINTER_STATES: Record<PrinterState['state'], string> = {
  off: 'non configurée',
  connecting: 'connexion…',
  offline: 'injoignable',
  idle: 'connectée, prête',
  printing: 'connectée, impression en cours',
  paused: 'connectée, en pause',
  finished: 'connectée, impression terminée',
  stopped: 'connectée, impression arrêtée',
  error: 'connectée, en erreur',
};

// Pipeline events the screen can keep (comma-separated in the settings, none = all)
const CI_EVENTS: [string, string][] = [
  ['push', 'Push'],
  ['pull_request', 'PR / MR'],
  ['schedule', 'Planifié'],
  ['manual', 'Manuel (bouton, API)'],
  ['other', 'Autres'],
];

// Models grouped by brand, for the <optgroup>s of the picker
const PRINTER_BRANDS = [...new Set(PRINTER_MODELS.map((m) => m.brand))];

// POSIX time zones (the ESP32 has no tz database)
const TIMEZONES: [string, string][] = [
  ['Europe centrale (Paris, Bruxelles, Berlin…)', 'CET-1CEST,M3.5.0,M10.5.0/3'],
  ['Royaume-Uni, Portugal', 'GMT0BST,M3.5.0/1,M10.5.0'],
  ['Europe de l’Est (Athènes, Helsinki…)', 'EET-2EEST,M3.5.0/3,M10.5.0/4'],
  ['UTC', 'UTC0'],
  ['Québec, New York (Est)', 'EST5EDT,M3.2.0,M11.1.0'],
  ['Los Angeles (Pacifique)', 'PST8PDT,M3.2.0,M11.1.0'],
  ['La Réunion', '<+04>-4'],
  ['Martinique, Guadeloupe', 'AST4'],
  ['Nouvelle-Calédonie', '<+11>-11'],
  ['Tokyo', 'JST-9'],
];

/**
 * @description Settings form. Secrets are write-only: an empty field keeps the stored value.
 */
export function SettingsView({ onError, onSaved }: { onError: (message: string) => void; onSaved: (message: string) => void }) {
  const [settings, setSettings] = useState<Settings | null>(null);
  const [draft, setDraft] = useState<Settings | null>(null);
  const [query, setQuery] = useState('');
  const [places, setPlaces] = useState<Place[]>([]);
  const [printer, setPrinter] = useState<PrinterState | null>(null);
  const [ci, setCi] = useState<CiState | null>(null);
  const [ciTest, setCiTest] = useState<Record<string, string>>({});

  useEffect(() => {
    api.getSettings().then((s) => (setSettings(s), setDraft(structuredClone(s))), (e) => onError(e.message));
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

  if (!draft || !settings) return <div class="panel">Chargement…</div>;

  const set = <K extends keyof Settings>(key: K, patch: Partial<Settings[K]>) => setDraft({ ...draft, [key]: { ...draft[key], ...patch } });

  const save = async () => {
    try {
      const saved = await api.putSettings(draft);
      setSettings(saved);
      setDraft(structuredClone(saved));
      onSaved('Réglages enregistrés');
    } catch (e) {
      onError((e as Error).message);
    }
  };

  const forgetPc = async () => {
    const message = `Oublier « ${settings.pc.name || 'ce PC'} » ? Il faudra l’appairer à nouveau.`;
    if (!(await ask(message, { confirmLabel: 'Oublier', danger: true }))) return;
    try {
      const saved = await api.putSettings({ pc: { name: '', forget: true } });
      setSettings(saved);
      setDraft(structuredClone(saved));
      onSaved('PC oublié');
    } catch (e) {
      onError((e as Error).message);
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
    setCiTest({ ...ciTest, [provider]: 'Vérification…' });
    try {
      const token = draft.ci[provider].token ?? '';
      const { result } = await api.testCi(provider, token, provider === 'gitlab' ? draft.ci.gitlab.url : '');
      setCiTest((t) => ({ ...t, [provider]: `✓ ${result}` }));
    } catch (e) {
      setCiTest((t) => ({ ...t, [provider]: `✗ ${(e as Error).message}` }));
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
          <span>Réseau (SSID)</span>
          <input value={draft.wifi.ssid} onInput={(e) => set('wifi', { ssid: e.currentTarget.value })} />
        </label>
        <label class="field">
          <span>Mot de passe {settings.wifi.has_password && <em>(enregistré)</em>}</span>
          <input type="password" placeholder={settings.wifi.has_password ? '••••••••' : ''} onInput={(e) => set('wifi', { password: e.currentTarget.value })} />
        </label>
        <small class="hint">L’écran se reconnecte dès l’enregistrement. Vérifie le nom du réseau : en cas d’erreur, il rouvre le Wi-Fi « DeskMonitor-setup ».</small>
      </section>

      <section class="panel">
        <h3>Home Assistant</h3>
        <label class="field">
          <span>Adresse</span>
          <input value={draft.ha.url} placeholder="http://homeassistant.local:8123" onInput={(e) => set('ha', { url: e.currentTarget.value })} />
        </label>
        <label class="field">
          <span>Jeton d’accès longue durée {settings.ha.has_token && <em>(enregistré)</em>}</span>
          <input type="password" placeholder={settings.ha.has_token ? '••••••••' : 'Profil HA → Sécurité → Jetons'} onInput={(e) => set('ha', { token: e.currentTarget.value })} />
        </label>
      </section>

      <section class="panel">
        <h3>Météo</h3>
        <p>
          Lieu actuel : <strong>{draft.weather.name}</strong>{' '}
          <span class="muted">
            ({draft.weather.lat.toFixed(3)}, {draft.weather.lon.toFixed(3)})
          </span>
        </p>
        <div class="row">
          <input placeholder="Rechercher une ville…" value={query} onInput={(e) => setQuery(e.currentTarget.value)} onKeyDown={(e) => e.key === 'Enter' && search()} />
          <button class="ghost" onClick={search}>
            Chercher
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
          <span>Fuseau horaire</span>
          <select value={custom ? 'custom' : draft.time.timezone} onChange={(e) => e.currentTarget.value !== 'custom' && set('time', { timezone: e.currentTarget.value })}>
            {TIMEZONES.map(([label, tz]) => (
              <option key={tz} value={tz}>
                {label}
              </option>
            ))}
            <option value="custom">Personnalisé (POSIX)</option>
          </select>
        </label>
        {custom && <input value={draft.time.timezone} onInput={(e) => set('time', { timezone: e.currentTarget.value })} />}
      </section>

      <section class="panel">
        <h3>Écran</h3>
        <label class="field">
          <span>Luminosité : {draft.display.brightness} %</span>
          <input type="range" min={5} max={100} value={draft.display.brightness} onInput={(e) => set('display', { brightness: Number(e.currentTarget.value) })} />
        </label>
        <label class="field">
          <span>Mise en veille après (minutes, 0 = jamais)</span>
          <input type="number" min={0} max={240} value={draft.display.sleep_minutes} onInput={(e) => set('display', { sleep_minutes: Number(e.currentTarget.value) })} />
        </label>
      </section>

      <section class="panel">
        <h3>Ordinateur</h3>
        {settings.pc?.paired ? (
          <div class="row">
            <span>
              Appairé avec <strong>{settings.pc.name || 'un PC'}</strong>
            </span>
            <button class="ghost" onClick={forgetPc}>
              Oublier ce PC
            </button>
          </div>
        ) : (
          <small class="hint">
            Aucun PC appairé. Lance l’app Desk Monitor sur l’ordinateur : elle trouve l’écran sur le réseau, puis tu saisis le code
            affiché sur l’écran.
          </small>
        )}
      </section>

      <section class="panel">
        <h3>Imprimante 3D</h3>
        <label class="field">
          <span>Modèle</span>
          <select value={draft.printer.model} onChange={(e) => set('printer', { model: e.currentTarget.value })}>
            <option value="">Aucune imprimante</option>
            {PRINTER_BRANDS.map((brand) => (
              <optgroup key={brand} label={brand}>
                {PRINTER_MODELS.filter((m) => m.brand === brand).map((m) => (
                  <option key={m.id} value={m.id}>
                    {m.name}
                    {m.tested ? '' : ' (non testée)'}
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
                <span>Adresse IP de l’imprimante</span>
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
              {PRINTER_DRIVERS[PRINTER_MODELS.find((m) => m.id === draft.printer.model)?.driver ?? '']?.label}. L’adresse est
              affichée dans le menu réseau de l’imprimante ; fixe-la dans ta box pour qu’elle ne change pas.
            </small>
          </>
        )}
        {settings.printer.model && printer && (
          <p>
            État : <strong>{PRINTER_STATES[printer.state] ?? printer.state}</strong>
            {printer.name && printer.state !== 'off' && <span class="muted"> · {printer.name}</span>}
          </p>
        )}
      </section>

      <section class="panel">
        <h3>Pipelines CI</h3>
        <small class="hint">
          L’écran affiche les pipelines que tu as lancés (push, PR/MR…) et les suit en direct. Sans liste de dépôts, il suit
          ceux où tu as été actif ces 7 derniers jours (push, PR/MR, commentaire…).
        </small>

        <label class="check">
          <input type="checkbox" checked={draft.ci.github.enabled} onChange={(e) => setCiPart('github', { enabled: e.currentTarget.checked })} /> GitHub
          Actions
        </label>
        {draft.ci.github.enabled && (
          <>
            <label class="field">
              <span>Token {settings.ci.github.has_token && <em>(enregistré)</em>}</span>
              <div class="row">
                <input
                  type="password"
                  placeholder={settings.ci.github.has_token ? '••••••••' : 'github_pat_… (Actions : lecture, Metadata : lecture)'}
                  onInput={(e) => setCiPart('github', { token: e.currentTarget.value })}
                />
                <button class="ghost" onClick={() => testCi('github')}>
                  Tester
                </button>
              </div>
            </label>
            {ciTest.github && <small class="hint">{ciTest.github}</small>}
            <label class="field">
              <span>Dépôts (vide = découverte automatique)</span>
              <input value={draft.ci.github.repos} placeholder="moi/mon-app, mon-orga/api" onInput={(e) => setCiPart('github', { repos: e.currentTarget.value })} />
            </label>
            {settings.ci.github.has_token && (
              <label class="check">
                <input type="checkbox" checked={!!draft.ci.github.clear_token} onChange={(e) => setCiPart('github', { clear_token: e.currentTarget.checked })} />{' '}
                Supprimer le token
              </label>
            )}
            {ciAccount('github') && (
              <p class="small">
                {ciAccount('github')!.error ? (
                  <span class="error">{ciAccount('github')!.error}</span>
                ) : (
                  <>
                    Connecté : <strong>{ciAccount('github')!.login}</strong> · {ciAccount('github')!.repos} dépôt(s) suivi(s)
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
              <span>Instance</span>
              <input value={draft.ci.gitlab.url} placeholder="https://gitlab.com" onInput={(e) => setCiPart('gitlab', { url: e.currentTarget.value.trim() })} />
            </label>
            <label class="field">
              <span>Token {settings.ci.gitlab.has_token && <em>(enregistré)</em>}</span>
              <div class="row">
                <input
                  type="password"
                  placeholder={settings.ci.gitlab.has_token ? '••••••••' : 'glpat-… (portée read_api)'}
                  onInput={(e) => setCiPart('gitlab', { token: e.currentTarget.value })}
                />
                <button class="ghost" onClick={() => testCi('gitlab')}>
                  Tester
                </button>
              </div>
            </label>
            {ciTest.gitlab && <small class="hint">{ciTest.gitlab}</small>}
            <label class="field">
              <span>Projets (vide = découverte automatique)</span>
              <input value={draft.ci.gitlab.projects} placeholder="mon-groupe/mon-projet" onInput={(e) => setCiPart('gitlab', { projects: e.currentTarget.value })} />
            </label>
            {settings.ci.gitlab.has_token && (
              <label class="check">
                <input type="checkbox" checked={!!draft.ci.gitlab.clear_token} onChange={(e) => setCiPart('gitlab', { clear_token: e.currentTarget.checked })} />{' '}
                Supprimer le token
              </label>
            )}
            {ciAccount('gitlab') && (
              <p class="small">
                {ciAccount('gitlab')!.error ? (
                  <span class="error">{ciAccount('gitlab')!.error}</span>
                ) : (
                  <>
                    Connecté : <strong>{ciAccount('gitlab')!.login}</strong> · {ciAccount('gitlab')!.repos} projet(s) suivi(s)
                  </>
                )}
              </p>
            )}
          </>
        )}

        {(draft.ci.github.enabled || draft.ci.gitlab.enabled) && (
          <>
            <div class="field">
              <span>Déclencheurs affichés (aucun coché = tous)</span>
              <div class="row wrap">
                {CI_EVENTS.map(([event, label]) => (
                  <label key={event} class="check">
                    <input type="checkbox" checked={events.includes(event)} onChange={(e) => toggleEvent(event, e.currentTarget.checked)} /> {label}
                  </label>
                ))}
              </div>
            </div>
            <label class="field">
              <span>Branche (vide = toutes)</span>
              <input value={draft.ci.branch} placeholder="main" onInput={(e) => setDraft({ ...draft, ci: { ...draft.ci, branch: e.currentTarget.value } })} />
            </label>
            <label class="check">
              <input
                type="checkbox"
                checked={draft.ci.notify_success}
                onChange={(e) => setDraft({ ...draft, ci: { ...draft.ci, notify_success: e.currentTarget.checked } })}
              />{' '}
              Prévenir aussi quand un pipeline réussit (un échec réveille toujours l’écran)
            </label>
          </>
        )}
      </section>

      <section class="panel">
        <h3>Sécurité</h3>
        <label class="field">
          <span>Code PIN de l’éditeur {settings.security.has_pin && <em>(actif)</em>}</span>
          <input type="password" inputMode="numeric" placeholder="Laisser vide pour ne pas changer" onInput={(e) => set('security', { pin: e.currentTarget.value })} />
        </label>
        {settings.security.has_pin && (
          <label class="check">
            <input type="checkbox" checked={!!draft.security.clear_pin} onChange={(e) => set('security', { clear_pin: e.currentTarget.checked })} /> Supprimer le PIN
          </label>
        )}
        <small class="hint">Le PIN est demandé pour toute modification (layout, réglages, mise à jour).</small>
      </section>

      <div class="actions">
        <button class="primary" onClick={save}>
          Enregistrer les réglages
        </button>
      </div>
    </div>
  );
}
