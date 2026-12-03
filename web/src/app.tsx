// Editor shell: tabs (Pages / Settings / System), layout loading and saving, toasts, language.
import { useEffect, useState } from 'preact/hooks';

import { ApiError, api, setPin } from './api';
import { CATALOG, EMPTY_LAYOUT, createWidget, fits } from './catalog';
import { askText } from './components/Dialog';
import { Icon } from './components/Icon';
import { Inspector } from './components/Inspector';
import { Preview } from './components/Preview';
import { SettingsView } from './components/SettingsView';
import { Sidebar } from './components/Sidebar';
import { SystemView } from './components/SystemView';
import { onLanguageChange, setLanguage, t } from './i18n';
import type { HaEntity, Layout, Widget, WidgetType } from './types';

type Tab = 'pages' | 'settings' | 'system';

/**
 * @description Root component of the editor.
 */
export function App() {
  const [tab, setTab] = useState<Tab>('pages');
  const [layout, setLayout] = useState<Layout>(EMPTY_LAYOUT);
  const [saved, setSaved] = useState('');
  const [pageIndex, setPageIndex] = useState(0);
  const [selected, setSelected] = useState<string | null>(null);
  const [entities, setEntities] = useState<HaEntity[] | null>(null);
  const [adding, setAdding] = useState<{ x: number; y: number } | null>(null);
  const [toast, setToast] = useState<{ text: string; error: boolean } | null>(null);
  const [loaded, setLoaded] = useState(false);
  // Bumped on every language change, so that the whole editor renders again
  const [, setLanguageVersion] = useState(0);

  const dirty = loaded && JSON.stringify(layout) !== saved;
  const page = layout.pages[Math.min(pageIndex, layout.pages.length - 1)];
  const widget = page.widgets.find((w) => w.id === selected) ?? null;

  const notify = (text: string, error = false) => {
    setToast({ text, error });
    setTimeout(() => setToast(null), 3500);
  };

  // A 401 means a PIN is set: ask for it, then let the user retry
  const fail = async (e: unknown) => {
    if (e instanceof ApiError && e.status === 401) {
      const pin = await askText(t('app.pin_prompt'), { secret: true });
      if (pin !== null) {
        setPin(pin);
        return notify(t('app.pin_saved'));
      }
    }
    notify(e instanceof Error ? e.message : String(e), true);
  };

  useEffect(() => onLanguageChange(() => setLanguageVersion((v) => v + 1)), []);

  useEffect(() => {
    // The screen's language, also used by the editor
    api.getSettings().then((s) => setLanguage(s.display.language), () => {});
    api.getLayout().then(
      (l) => {
        // "id" and "props" are optional in layout.json, the editor relies on both
        l.pages.forEach((p, pi) =>
          p.widgets.forEach((w, i) => {
            w.id ||= `w${pi}-${i}`;
            w.props ??= {};
          }),
        );
        l.theme = { ...EMPTY_LAYOUT.theme, ...l.theme };
        setLayout(l);
        setSaved(JSON.stringify(l));
        setLoaded(true);
      },
      fail,
    );
    api.getEntities().then(setEntities, () => setEntities(null));
  }, []);

  useEffect(() => {
    const warn = (e: BeforeUnloadEvent) => dirty && e.preventDefault();
    window.addEventListener('beforeunload', warn);
    return () => window.removeEventListener('beforeunload', warn);
  }, [dirty]);

  const updatePage = (patch: (widgets: Widget[]) => Widget[]) =>
    setLayout({ ...layout, pages: layout.pages.map((p, i) => (i === pageIndex ? { ...p, widgets: patch(p.widgets) } : p)) });

  const updateWidget = (w: Widget) => updatePage((ws) => ws.map((o) => (o.id === w.id ? w : o)));
  const deleteWidget = (id: string) => {
    updatePage((ws) => ws.filter((o) => o.id !== id));
    setSelected(null);
  };

  const addWidget = (type: WidgetType) => {
    if (!adding) return;
    const info = CATALOG[type];
    let w = createWidget(page, type);
    // Prefer the clicked cell, with the default size when it fits there
    for (const [ww, hh] of [[info.w, info.h], [Math.min(info.w, 2), Math.min(info.h, 2)], [1, 1]]) {
      if (fits(page, adding.x, adding.y, ww, hh)) {
        w = { id: w?.id ?? `w${Date.now()}`, type, x: adding.x, y: adding.y, w: ww, h: hh, props: info.defaults() };
        break;
      }
    }
    setAdding(null);
    if (!w) return notify(t('app.page_full'), true);
    updatePage((ws) => [...ws, w!]);
    setSelected(w.id);
  };

  const save = async () => {
    try {
      await api.putLayout(layout);
      setSaved(JSON.stringify(layout));
      notify(t('app.layout_sent'));
    } catch (e) {
      fail(e);
    }
  };

  return (
    <div class="app">
      <header class="topbar">
        <div class="brand">
          <Icon name="monitor" size={22} color="var(--accent)" />
          Desk Monitor
        </div>
        <nav class="tabs">
          {(
            [
              ['pages', t('app.tab_pages')],
              ['settings', t('app.tab_settings')],
              ['system', t('app.tab_system')],
            ] as [Tab, string][]
          ).map(([key, label]) => (
            <button key={key} class={tab === key ? 'active' : ''} onClick={() => setTab(key)}>
              {label}
            </button>
          ))}
        </nav>
        {tab === 'pages' && (
          <div class="save">
            {dirty && <span class="muted">{t('app.unsent')}</span>}
            <button class="ghost" disabled={!dirty} onClick={() => setLayout(JSON.parse(saved))}>
              {t('common.cancel')}
            </button>
            <button class="primary" disabled={!dirty} onClick={save}>
              {t('app.send')}
            </button>
          </div>
        )}
      </header>

      {tab === 'pages' && (
        <main class="editor">
          <Sidebar
            layout={layout}
            current={pageIndex}
            onSelect={(i) => (setPageIndex(i), setSelected(null))}
            onChange={setLayout}
          />
          <section class="stage">
            <Preview
              page={page}
              pages={layout.pages}
              current={Math.min(pageIndex, layout.pages.length - 1)}
              onPage={(i) => (setPageIndex(i), setSelected(null))}
              theme={layout.theme}
              selected={selected}
              onSelect={setSelected}
              onChange={updateWidget}
              onAddAt={(x, y) => setAdding({ x, y })}
            />
            <p class="muted small">{t('app.stage_hint')}</p>
          </section>
          <aside class="side">
            {widget ? (
              <Inspector widget={widget} page={page} entities={entities} onChange={updateWidget} onDelete={() => deleteWidget(widget.id)} />
            ) : (
              <p class="muted">{t('app.select_hint')}</p>
            )}
          </aside>
        </main>
      )}
      {tab === 'settings' && <SettingsView onError={fail} onSaved={notify} />}
      {tab === 'system' && <SystemView onError={fail} onSaved={notify} />}

      {adding && (
        <div class="modal" onClick={() => setAdding(null)}>
          <div class="modal-body" onClick={(e) => e.stopPropagation()}>
            <h3>{t('app.add_widget')}</h3>
            <div class="catalog">
              {(Object.keys(CATALOG) as WidgetType[]).map((type) => (
                <button key={type} disabled={!CATALOG[type].available} onClick={() => addWidget(type)}>
                  <Icon name={CATALOG[type].icon} size={28} />
                  <span>{t(CATALOG[type].label)}</span>
                  {!CATALOG[type].available && <small>{t('app.soon')}</small>}
                </button>
              ))}
            </div>
          </div>
        </div>
      )}

      {toast && <div class={`toast ${toast.error ? 'error' : ''}`}>{toast.text}</div>}
    </div>
  );
}
