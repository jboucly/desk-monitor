// Properties panel of the selected widget.
import { CATALOG, PC_METRICS, ENTITY_DOMAINS, entityIcon, fits } from '../catalog';
import { useState } from 'preact/hooks';

import { api } from '../api';
import type { Action, Gesture, HaEntity, ListItem, Page, Props, Widget, WidgetType } from '../types';
import { GRID } from '../types';
import { t, type TextKey } from '../i18n';
import { Field } from './Field';
import { EntityPicker, IconPicker } from './Pickers';
import { ConditionFields, RulesEditor } from './RulesEditor';

/**
 * @description Home Assistant tiles with an icon and display rules.
 */
const HA_TILES: string[] = ['ha_light', 'ha_toggle', 'ha_sensor', 'ha_climate', 'ha_cover', 'ha_slider', 'ha_select', 'ha_history', 'ha_alarm'];

interface InspectorProps {
  widget: Widget;
  page: Page;
  entities: HaEntity[] | null;
  onChange: (widget: Widget) => void;
  onDelete: () => void;
}

/**
 * @description Number input that keeps empty values out of the props.
 */
function NumberInput(props: { value: number | undefined; step?: number; onChange: (v: number | undefined) => void }) {
  return (
    <input
      type="number"
      step={props.step ?? 1}
      value={props.value ?? ''}
      onInput={(e) => {
        const raw = e.currentTarget.value;
        props.onChange(raw === '' ? undefined : Number(raw));
      }}
    />
  );
}

/**
 * @description Labels of the action kinds, PC kinds last.
 */
const ACTION_LABELS: Record<Action['kind'], TextKey> = {
  toggle: 'inspector.action.toggle',
  more_info: 'inspector.action.more_info',
  none: 'inspector.action.none',
  ha: 'inspector.action.ha',
  launch: 'inspector.action.launch',
  url: 'inspector.action.url',
  keys: 'inspector.action.keys',
};

/**
 * @description Editor of an action (kind + its fields + confirmation). Tile gestures also offer toggle,
 * settings popup and nothing, and "default" (no action in the layout) when `defaultLabel` is given.
 */
function ActionEditor(props: {
  action: Action | undefined;
  entities: HaEntity[] | null;
  onChange: (a: Action | undefined) => void;
  tile?: boolean;
  label?: string;
  defaultLabel?: string;
}) {
  const { action, entities, onChange } = props;
  const setKind = (kind: Action['kind'] | 'default') => {
    const confirm = action?.confirm;
    if (kind === 'default') return onChange(undefined);
    if (kind === 'ha') onChange({ kind, domain: 'light', service: 'toggle', entity_id: '', confirm });
    if (kind === 'keys') onChange({ kind, keys: '', confirm });
    if (kind === 'launch') onChange({ kind, target: '', confirm });
    if (kind === 'url') onChange({ kind, url: '', confirm });
    if (kind === 'toggle' || kind === 'more_info') onChange({ kind, confirm });
    if (kind === 'none') onChange({ kind });
  };
  const kinds = (Object.keys(ACTION_LABELS) as Action['kind'][]).filter(
    (k) => props.tile || !['toggle', 'more_info', 'none'].includes(k),
  );
  return (
    <>
      <Field label={props.label ?? t('inspector.action')}>
        <select value={action?.kind ?? 'default'} onChange={(e) => setKind(e.currentTarget.value as Action['kind'] | 'default')}>
          {props.defaultLabel && <option value="default">{t('inspector.default', { label: props.defaultLabel })}</option>}
          {kinds.map((k) => (
            <option key={k} value={k}>
              {t(ACTION_LABELS[k])}
            </option>
          ))}
        </select>
      </Field>
      {action && (action.kind === 'toggle' || action.kind === 'more_info') && (
        <Field label={t('inspector.other_entity')}>
          <EntityPicker value={action.entity_id ?? ''} entities={entities} onChange={(v) => onChange({ ...action, entity_id: v || undefined })} />
        </Field>
      )}
      {action?.kind === 'launch' && (
        <Field label={t('inspector.application')}>
          <input value={action.target} placeholder="Spotify" onInput={(e) => onChange({ ...action, target: e.currentTarget.value })} />
        </Field>
      )}
      {action?.kind === 'url' && (
        <Field label={t('inspector.url')}>
          <input value={action.url} placeholder="https://…" onInput={(e) => onChange({ ...action, url: e.currentTarget.value })} />
        </Field>
      )}
      {action?.kind === 'keys' && (
        <Field label={t('inspector.keys')}>
          <input
            value={action.keys}
            placeholder="cmd+shift+4"
            spellcheck={false}
            onInput={(e) => onChange({ ...action, keys: e.currentTarget.value })}
          />
          <small class="hint">{t('inspector.keys_hint')}</small>
        </Field>
      )}
      {action?.kind === 'ha' && (
        <>
          <div class="row">
            <Field label={t('inspector.domain')}>
              <input value={action.domain} onInput={(e) => onChange({ ...action, domain: e.currentTarget.value.trim() })} />
            </Field>
            <Field label={t('inspector.service')}>
              <input value={action.service} onInput={(e) => onChange({ ...action, service: e.currentTarget.value.trim() })} />
            </Field>
          </div>
          <Field label={t('inspector.entity_optional')}>
            <EntityPicker value={action.entity_id ?? ''} entities={entities} onChange={(v) => onChange({ ...action, entity_id: v })} />
          </Field>
          <Field label={t('inspector.data')}>
            <textarea
              rows={3}
              spellcheck={false}
              placeholder='{"brightness_pct": 50}'
              value={action.data ? JSON.stringify(action.data) : ''}
              onChange={(e) => {
                const raw = e.currentTarget.value.trim();
                try {
                  onChange({ ...action, data: raw ? JSON.parse(raw) : undefined });
                } catch {
                  // Invalid JSON: keep the previous data until it parses
                }
              }}
            />
          </Field>
        </>
      )}
      {action && ['keys', 'launch', 'url'].includes(action.kind) && (
        <small class="hint">{t('inspector.pc_action_hint')}</small>
      )}
      {action && action.kind !== 'none' && (
        <>
          <label class="check">
            <input
              type="checkbox"
              checked={!!action.confirm}
              onChange={(e) => onChange({ ...action, confirm: e.currentTarget.checked ? true : undefined })}
            />{' '}
            {t('inspector.confirm')}
          </label>
          {action.confirm && (
            <Field label={t('inspector.question')}>
              <input
                value={typeof action.confirm === 'string' ? action.confirm : ''}
                placeholder={t('inspector.question_placeholder')}
                onInput={(e) => onChange({ ...action, confirm: e.currentTarget.value || true })}
              />
            </Field>
          )}
        </>
      )}
    </>
  );
}

/**
 * @description What a tap and a long press do by default, per Home Assistant tile type.
 */
const GESTURE_DEFAULTS: Partial<Record<WidgetType, Record<Gesture, TextKey>>> = {
  ha_toggle: { tap_action: 'inspector.default.toggle', hold_action: 'inspector.default.settings' },
  ha_light: { tap_action: 'inspector.default.toggle', hold_action: 'inspector.default.settings' },
  ha_sensor: { tap_action: 'inspector.default.nothing', hold_action: 'inspector.default.nothing' },
  ha_climate: { tap_action: 'inspector.default.settings', hold_action: 'inspector.default.settings' },
  ha_cover: { tap_action: 'inspector.default.settings', hold_action: 'inspector.default.settings' },
  ha_slider: { tap_action: 'inspector.default.settings', hold_action: 'inspector.default.settings' },
  ha_select: { tap_action: 'inspector.default.settings', hold_action: 'inspector.default.settings' },
  ha_alarm: { tap_action: 'inspector.default.keypad', hold_action: 'inspector.default.keypad' },
};

/**
 * @description Template field of a sensor, with a button that renders it once on Home Assistant.
 */
function TemplateField({ value, onChange }: { value: string; onChange: (v: string | undefined) => void }) {
  const [preview, setPreview] = useState<{ ok: boolean; text: string } | null>(null);
  const test = async () => {
    try {
      const { result } = await api.renderTemplate(value);
      setPreview({ ok: true, text: result });
    } catch (e) {
      setPreview({ ok: false, text: e instanceof Error ? e.message : String(e) });
    }
  };
  return (
    <Field label={t('inspector.template')}>
      <textarea
        rows={3}
        spellcheck={false}
        placeholder="{{ states('sensor.salon') | float | round(1) }}"
        value={value}
        onInput={(e) => {
          setPreview(null);
          onChange(e.currentTarget.value || undefined);
        }}
      />
      <div class="row template-test">
        <button type="button" disabled={!value.trim()} onClick={test}>
          {t('settings.test')}
        </button>
        {preview && <span class={preview.ok ? 'small' : 'small error'}>{preview.text || t('inspector.empty')}</span>}
      </div>
      <small class="hint">{t('inspector.template_hint')}</small>
    </Field>
  );
}

/**
 * @description Collapsible block whose open state belongs to the caller. Driving it from the data (e.g.
 * "open while the item has no entity") would fold it at the first letter typed.
 * Buttons in the summary must call preventDefault(), or the click also folds the block.
 */
function Collapsible(props: {
  open: boolean;
  onToggle: (open: boolean) => void;
  summary: preact.ComponentChildren;
  children: preact.ComponentChildren;
}) {
  return (
    <details class="rule" open={props.open} onToggle={(e) => props.onToggle((e.currentTarget as HTMLDetailsElement).open)}>
      <summary class="rule-head">{props.summary}</summary>
      {props.children}
    </details>
  );
}

/**
 * @description Items of an ha_list: each one an entity or a template, with its name, icon, rules and actions.
 */
function ListItemsEditor({ items, entities, onChange }: { items: ListItem[]; entities: HaEntity[] | null; onChange: (items: ListItem[]) => void }) {
  const update = (index: number, patch: Partial<ListItem>) => {
    const next = { ...items[index], ...patch };
    for (const key of Object.keys(patch) as (keyof ListItem)[]) if (next[key] === undefined || next[key] === '') delete next[key];
    onChange(items.map((item, i) => (i === index ? next : item)));
  };
  // Which blocks are unfolded: new or empty items start open; the flags move with their items
  const [opened, setOpened] = useState<boolean[]>(() => items.map((item) => !item.entity && !item.template));
  const move = (index: number, delta: number) => {
    const reorder = <T,>(list: T[]) => {
      const next = [...list];
      const [moved] = next.splice(index, 1);
      next.splice(index + delta, 0, moved);
      return next;
    };
    setOpened(reorder(opened));
    onChange(reorder(items));
  };
  const remove = (index: number) => {
    setOpened(opened.filter((_, j) => j !== index));
    onChange(items.filter((_, j) => j !== index));
  };
  const add = () => {
    setOpened([...opened, true]);
    onChange([...items, { entity: '' }]);
  };
  return (
    <div class="rules">
      <h3>{t('inspector.items')}</h3>
      {items.map((item, i) => (
        <Collapsible
          key={i}
          open={opened[i] ?? false}
          onToggle={(open) => open !== opened[i] && setOpened(opened.map((o, j) => (j === i ? open : o)))}
          summary={
            <>
              <span class="ellipsis">{item.name || item.entity || (item.template ? 'Template' : t('inspector.item', { index: i + 1 }))}</span>
              <button type="button" class="ghost" title={t('common.move_up')} disabled={i === 0} onClick={(e) => (e.preventDefault(), move(i, -1))}>
                ↑
              </button>
              <button
                type="button"
                class="ghost"
                title={t('common.move_down')}
                disabled={i === items.length - 1}
                onClick={(e) => (e.preventDefault(), move(i, 1))}
              >
                ↓
              </button>
              <button
                type="button"
                class="ghost"
                title={t('common.delete')}
                disabled={items.length === 1}
                onClick={(e) => (e.preventDefault(), remove(i))}
              >
                ✕
              </button>
            </>
          }
        >
          <Field label={t('inspector.entity_or_template')}>
            <EntityPicker value={item.entity ?? ''} entities={entities} onChange={(v) => update(i, { entity: v })} />
          </Field>
          <TemplateField value={item.template ?? ''} onChange={(template) => update(i, { template })} />
          <div class="row">
            <Field label={t('inspector.name_ha')}>
              <input value={item.name ?? ''} onInput={(e) => update(i, { name: e.currentTarget.value })} />
            </Field>
            <Field label={t('rules.icon')}>
              <IconPicker value={item.icon ?? ''} placeholder={entityIcon(item.entity ?? '')} onChange={(v) => update(i, { icon: v || undefined })} />
            </Field>
          </div>
          <RulesEditor rules={item.rules} entities={entities} onChange={(rules) => update(i, { rules })} />
          {(['tap_action', 'hold_action'] as Gesture[]).map((gesture) => (
            <ActionEditor
              key={gesture}
              tile
              label={t(gesture === 'tap_action' ? 'inspector.tap' : 'inspector.hold')}
              defaultLabel={t(gesture === 'tap_action' ? 'inspector.default.entity' : 'inspector.default.settings')}
              action={item[gesture]}
              entities={entities}
              onChange={(action) => update(i, { [gesture]: action })}
            />
          ))}
        </Collapsible>
      ))}
      <button type="button" disabled={items.length >= 12} onClick={add}>
        + {t('inspector.add_entity')}
      </button>
      <small class="hint">{t('inspector.list_hint')}</small>
    </div>
  );
}

/**
 * @description Form of the selected widget: size, then the props of its type.
 */
export function Inspector({ widget, page, entities, onChange, onDelete }: InspectorProps) {
  const info = CATALOG[widget.type];
  const p = widget.props;
  const set = (patch: Props) => onChange({ ...widget, props: { ...p, ...patch } });
  const resize = (w: number, h: number) => fits(page, widget.x, widget.y, w, h, widget.id) && onChange({ ...widget, w, h });
  const sizes = [1, 2, 3, 4];

  return (
    <div class="inspector">
      <h3>{t(info.label)}</h3>
      {(widget.type === 'pc_metrics' || widget.type === 'pc_gauge') && (
        <p class="hint">{t('inspector.pc_hint')}</p>
      )}
      {widget.type === 'printer' && (
        <p class="hint">{t('inspector.printer_hint')}</p>
      )}
      {widget.type === 'ci_pipelines' && (
        <p class="hint">{t('inspector.ci_hint')}</p>
      )}
      {widget.type.startsWith('claude_') && (
        <p class="hint">{t('inspector.claude_hint')}</p>
      )}

      <div class="row">
        <Field label={t('inspector.width')}>
          <select value={widget.w} onChange={(e) => resize(Number(e.currentTarget.value), widget.h)}>
            {sizes.filter((s) => widget.x + s <= GRID).map((s) => (
              <option key={s} value={s}>
                {s}
              </option>
            ))}
          </select>
        </Field>
        <Field label={t('inspector.height')}>
          <select value={widget.h} onChange={(e) => resize(widget.w, Number(e.currentTarget.value))}>
            {sizes.filter((s) => widget.y + s <= GRID).map((s) => (
              <option key={s} value={s}>
                {s}
              </option>
            ))}
          </select>
        </Field>
      </div>

      {ENTITY_DOMAINS[widget.type] && (
        <>
          <Field label={t(widget.type === 'ha_sensor' ? 'inspector.entity_or_template' : 'inspector.entity')}>
            <EntityPicker value={p.entity ?? ''} entities={entities} domains={ENTITY_DOMAINS[widget.type]} onChange={(v) => set({ entity: v })} />
          </Field>
          {widget.type === 'ha_sensor' && <TemplateField value={p.template ?? ''} onChange={(template) => set({ template })} />}
          <Field label={t('inspector.name_ha')}>
            <input value={p.name ?? ''} onInput={(e) => set({ name: e.currentTarget.value || undefined })} />
          </Field>
        </>
      )}

      {HA_TILES.includes(widget.type) && (
        <Field label={t('rules.icon')}>
          <IconPicker value={p.icon ?? ''} placeholder={entityIcon(p.entity ?? '')} onChange={(v) => set({ icon: v || undefined })} />
        </Field>
      )}

      {widget.type === 'ha_sensor' && (
        <>
          <Field label={t('inspector.display')}>
            <select value={p.format ?? 'auto'} onChange={(e) => set({ format: e.currentTarget.value === 'auto' ? undefined : e.currentTarget.value })}>
              <option value="auto">{t('pickers.automatic')}</option>
              <option value="number">{t('inspector.format.number')}</option>
              <option value="duration">{t('inspector.format.duration')}</option>
            </select>
          </Field>
          <small class="hint">{t('inspector.format_hint')}</small>
        </>
      )}

      {(widget.type === 'ha_gauge' || (widget.type === 'ha_sensor' && p.format !== 'duration')) && (
        <div class="row">
          <Field label={t('inspector.unit')}>
            <input value={p.unit ?? ''} onInput={(e) => set({ unit: e.currentTarget.value || undefined })} />
          </Field>
          <Field label={t('inspector.decimals')}>
            <NumberInput value={p.decimals} onChange={(v) => set({ decimals: v })} />
          </Field>
        </div>
      )}

      {HA_TILES.includes(widget.type) && widget.type !== 'ha_history' && (
        <RulesEditor rules={p.rules} entities={entities} onChange={(rules) => set({ rules })} />
      )}

      {GESTURE_DEFAULTS[widget.type] && (
        <div class="rules">
          <h3>{t('inspector.actions')}</h3>
          {(['tap_action', 'hold_action'] as Gesture[]).map((gesture) => (
            <ActionEditor
              key={gesture}
              tile
              label={t(gesture === 'tap_action' ? 'inspector.tap' : 'inspector.hold')}
              defaultLabel={t(GESTURE_DEFAULTS[widget.type]![gesture])}
              action={p[gesture] as Action | undefined}
              entities={entities}
              onChange={(action) => set({ [gesture]: action })}
            />
          ))}
        </div>
      )}

      {widget.type === 'ha_gauge' && (
        <>
          <div class="row">
            <Field label={t('inspector.minimum')}>
              <NumberInput value={p.min} onChange={(v) => set({ min: v })} />
            </Field>
            <Field label={t('inspector.maximum')}>
              <NumberInput value={p.max} onChange={(v) => set({ max: v })} />
            </Field>
          </div>
          <div class="row">
            <Field label={t('inspector.warn')}>
              <NumberInput value={p.warn} onChange={(v) => set({ warn: v })} />
            </Field>
            <Field label={t('inspector.crit')}>
              <NumberInput value={p.crit} onChange={(v) => set({ crit: v })} />
            </Field>
          </div>
        </>
      )}

      {widget.type === 'ha_climate' && (
        <small class="hint">{t('inspector.climate_hint')}</small>
      )}

      {widget.type === 'ha_alarm' && (
        <small class="hint">{t('inspector.alarm_hint')}</small>
      )}
      {widget.type === 'ha_sensor' && (
        <label class="check">
          <input type="checkbox" checked={!!p.show_age} onChange={(e) => set({ show_age: e.currentTarget.checked || undefined })} />{' '}
          {t('inspector.show_age')}
        </label>
      )}

      {widget.type === 'ha_cover' && (
        <small class="hint">{t('inspector.cover_hint')}</small>
      )}
      {widget.type === 'ha_slider' && (
        <small class="hint">{t('inspector.slider_hint')}</small>
      )}
      {widget.type === 'ha_select' && (
        <small class="hint">{t('inspector.select_hint')}</small>
      )}
      {(widget.type === 'ha_toggle' || widget.type === 'ha_light') && (
        <small class="hint">{t('inspector.toggle_hint')}</small>
      )}

      {widget.type === 'ha_list' && (
        <>
          <Field label={t('inspector.title')}>
            <input value={p.name ?? ''} placeholder={t('preview.status')} onInput={(e) => set({ name: e.currentTarget.value || undefined })} />
          </Field>
          <Field label={t('inspector.display')}>
            <select value={p.mode ?? 'rows'} onChange={(e) => set({ mode: e.currentTarget.value })}>
              <option value="rows">{t('inspector.list_rows')}</option>
              <option value="badges">{t('inspector.list_badges')}</option>
            </select>
          </Field>
          <ListItemsEditor key={widget.id} items={(p.items as ListItem[]) ?? []} entities={entities} onChange={(items) => set({ items })} />
        </>
      )}

      {widget.type === 'ha_history' && (
        <>
          <div class="row">
            <Field label={t('inspector.hours')}>
              <NumberInput value={p.hours ?? 24} onChange={(v) => set({ hours: Math.max(1, Math.min(168, v ?? 24)) })} />
            </Field>
            <Field label={t('rules.color')}>
              <input type="color" value={p.color ?? '#7C9CFF'} onInput={(e) => set({ color: e.currentTarget.value.toUpperCase() })} />
            </Field>
          </div>
          <div class="row">
            <Field label={t('inspector.unit')}>
              <input value={p.unit ?? ''} onInput={(e) => set({ unit: e.currentTarget.value || undefined })} />
            </Field>
            <Field label={t('inspector.decimals')}>
              <NumberInput value={p.decimals} onChange={(v) => set({ decimals: v })} />
            </Field>
          </div>
          <div class="row">
            <Field label={t('inspector.axis_min')}>
              <NumberInput value={p.min} onChange={(v) => set({ min: v })} />
            </Field>
            <Field label={t('inspector.axis_max')}>
              <NumberInput value={p.max} onChange={(v) => set({ max: v })} />
            </Field>
          </div>
          <small class="hint">{t('inspector.history_hint')}</small>
        </>
      )}

      {widget.type === 'media' && (
        <>
          <Field label={t('inspector.media_player')}>
            <EntityPicker value={p.entity ?? ''} entities={entities} domains={['media_player']} onChange={(v) => set({ entity: v || undefined })} />
          </Field>
          <small class="hint">{t('inspector.media_hint')}</small>
        </>
      )}

      {widget.type === 'pc_metrics' && (
        <Field label={t('inspector.title_pc')}>
          <input value={p.name ?? ''} onInput={(e) => set({ name: e.currentTarget.value || undefined })} />
        </Field>
      )}

      {widget.type === 'ci_pipelines' && (
        <>
          <Field label={t('inspector.title_ci')}>
            <input value={p.name ?? ''} placeholder="GitLab pro" onInput={(e) => set({ name: e.currentTarget.value || undefined })} />
          </Field>
          <Field label={t('inspector.forge')}>
            <select value={p.provider ?? 'all'} onChange={(e) => set({ provider: e.currentTarget.value === 'all' ? undefined : e.currentTarget.value })}>
              <option value="all">{t('inspector.forge_all')}</option>
              <option value="github">{t('inspector.forge_github')}</option>
              <option value="gitlab">{t('inspector.forge_gitlab')}</option>
            </select>
          </Field>
          <Field label={t('inspector.repo')}>
            <input value={p.repo ?? ''} placeholder={t('inspector.repo_placeholder')} onInput={(e) => set({ repo: e.currentTarget.value || undefined })} />
          </Field>
          <Field label={t('inspector.ci_count')}>
            <input
              type="number"
              min={1}
              max={10}
              value={p.count ?? ''}
              onInput={(e) => set({ count: Number(e.currentTarget.value) || undefined })}
            />
          </Field>
        </>
      )}

      {widget.type === 'printer' && (
        <Field label={t('inspector.title_printer')}>
          <input value={p.name ?? ''} onInput={(e) => set({ name: e.currentTarget.value || undefined })} />
        </Field>
      )}

      {widget.type.startsWith('claude_') && (
        <Field label={t('inspector.title')}>
          <input
            value={p.name ?? ''}
            placeholder={{ claude_sessions: 'Claude Code', claude_usage: 'Tokens' }[widget.type as string] ?? t('inspector.limits')}
            onInput={(e) => set({ name: e.currentTarget.value || undefined })}
          />
        </Field>
      )}

      {widget.type === 'pc_gauge' && (
        <>
          <Field label={t('inspector.metric')}>
            <select value={p.metric ?? 'cpu'} onChange={(e) => set({ metric: e.currentTarget.value })}>
              {Object.entries(PC_METRICS).map(([key, m]) => (
                <option key={key} value={key}>
                  {t(m.label)} ({m.unit})
                </option>
              ))}
            </select>
          </Field>
          <Field label={t('inspector.name_metric')}>
            <input value={p.name ?? ''} onInput={(e) => set({ name: e.currentTarget.value || undefined })} />
          </Field>
          <div class="row">
            <Field label={t('inspector.warn')}>
              <NumberInput value={p.warn} onChange={(v) => set({ warn: v })} />
            </Field>
            <Field label={t('inspector.crit')}>
              <NumberInput value={p.crit} onChange={(v) => set({ crit: v })} />
            </Field>
          </div>
          <small class="hint">{t('inspector.thresholds_hint')}</small>
        </>
      )}

      {widget.type === 'clock' && (
        <>
          <label class="check">
            <input type="checkbox" checked={p.show_date !== false} onChange={(e) => set({ show_date: e.currentTarget.checked })} /> {t('inspector.show_date')}
          </label>
          <label class="check">
            <input type="checkbox" checked={!!p.show_seconds} onChange={(e) => set({ show_seconds: e.currentTarget.checked })} /> {t('inspector.show_seconds')}
          </label>
          <label class="check">
            <input type="checkbox" checked={!!p.card} onChange={(e) => set({ card: e.currentTarget.checked })} /> {t('inspector.card')}
          </label>
        </>
      )}

      {widget.type === 'weather' && (
        <>
          <Field label={t('inspector.display')}>
            <select value={p.mode ?? 'current'} onChange={(e) => set({ mode: e.currentTarget.value })}>
              <option value="current">{t('inspector.weather_current')}</option>
              <option value="forecast">{t('inspector.weather_forecast')}</option>
            </select>
          </Field>
          {p.mode === 'forecast' && (
            <Field label={t('inspector.days')}>
              <NumberInput value={p.days ?? 4} onChange={(v) => set({ days: Math.max(1, Math.min(7, v ?? 4)) })} />
            </Field>
          )}
          <small class="hint">{t('inspector.weather_hint')}</small>
        </>
      )}

      {widget.type === 'shortcut' && (
        <>
          <Field label={t('inspector.name')}>
            <input value={p.name ?? ''} onInput={(e) => set({ name: e.currentTarget.value })} />
          </Field>
          <div class="row">
            <Field label={t('rules.icon')}>
              <IconPicker value={p.icon ?? ''} onChange={(v) => set({ icon: v })} />
            </Field>
            <Field label={t('rules.color')}>
              <input type="color" value={p.color ?? '#7C9CFF'} onInput={(e) => set({ color: e.currentTarget.value.toUpperCase() })} />
            </Field>
          </div>
          <ActionEditor action={p.action as Action} entities={entities} onChange={(action) => action && set({ action })} />
        </>
      )}

      <div class="rules">
        <h3>{t('inspector.visibility')}</h3>
        <label class="check">
          <input
            type="checkbox"
            checked={!!p.visible_if}
            onChange={(e) => set({ visible_if: e.currentTarget.checked ? { entity: p.entity || undefined, is: 'on' } : undefined })}
          />{' '}
          {t('inspector.visible_if')}
        </label>
        {p.visible_if && (
          <>
            <ConditionFields
              when={p.visible_if}
              entities={entities}
              entityLabel={t(p.entity ? 'rules.tested_entity' : 'inspector.tested_entity')}
              onChange={(visible_if) => set({ visible_if: visible_if ?? {} })}
            />
            <small class="hint">{t('inspector.visible_hint')}</small>
          </>
        )}
      </div>

      <button class="danger" onClick={onDelete}>
        {t('inspector.delete')}
      </button>
    </div>
  );
}
