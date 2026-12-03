// Interactive 480x480 preview of a page: select, drag to move, drag the corner to resize, click an empty cell to add.
import { useRef, useState } from 'preact/hooks';

import { CATALOG, FLAT_BACKGROUND, PC_METRICS, WALLPAPERS, entityIcon, fits } from '../catalog';
import { t } from '../i18n';
import type { Page, Theme, Widget } from '../types';
import { GRID } from '../types';
import { Icon } from './Icon';

/**
 * @description Ongoing pointer gesture on a widget.
 */
interface Drag {
  id: string;
  mode: 'move' | 'resize';
  startX: number;
  startY: number;
  origin: Widget;
}

interface PreviewProps {
  page: Page;
  pages: Page[];
  current: number;
  onPage: (index: number) => void;
  theme: Theme;
  selected: string | null;
  onSelect: (id: string | null) => void;
  onChange: (widget: Widget) => void;
  onAddAt: (x: number, y: number) => void;
}

/**
 * @description Simplified rendering of a widget, close enough to the device to recognize it.
 */
function WidgetFace({ widget, theme }: { widget: Widget; theme: Theme }) {
  const p = widget.props;
  const big = widget.w >= 2 && widget.h >= 2;
  // Like the screen: one row is too short to stack the bubble over the name, so a wide tile puts them side by side
  const entityFace = widget.w >= 2 && widget.h === 1 ? 'face face-row-start' : 'face face-entity';
  switch (widget.type) {
    case 'clock':
      return (
        <div class="face face-clock">
          <span class={big ? 'clock-big' : 'clock'}>12:34</span>
          {p.show_date !== false && widget.h * widget.w >= 2 && <span class="muted">{t('preview.date')}</span>}
        </div>
      );
    case 'weather':
      return p.mode === 'forecast' ? (
        <div class="face face-row">
          {t('preview.days').split(' ').slice(0, Math.max(1, Math.min(p.days ?? 4, widget.w * 2))).map((d) => (
            <div class="forecast-day" key={d}>
              <span class="muted">{d}</span>
              <Icon name="weather-partly-cloudy" size={22} color="#ffe3a3" />
              <span>14°</span>
            </div>
          ))}
        </div>
      ) : (
        <div class="face face-weather">
          <Icon name="weather-partly-cloudy" size={big ? 56 : 30} color="#ffd166" />
          <span class={big ? 'value-big' : 'value'}>13°</span>
        </div>
      );
    case 'media':
      return (
        <div class={`face face-media ${widget.w >= 3 || widget.h === 1 ? 'face-media-row' : ''}`}>
          <span class="media-cover" style={{ background: `linear-gradient(135deg, ${theme.accent}, ${theme.accent2})` }}>
            <Icon name="music-note" size={widget.h >= 2 && widget.w >= 3 ? 40 : 22} color="#fff" />
          </span>
          <span class="media-text">
            <span class="ellipsis">{t('preview.track')}</span>
            <span class="muted small ellipsis">{t('preview.artist')}</span>
          </span>
          <span class="badge" style={{ background: theme.accent }}>
            <Icon name="play" size={18} color="#0b0d13" />
          </span>
        </div>
      );
    case 'pc_metrics':
      return (
        <div class="face face-metrics">
          <span class="small ellipsis">
            <Icon name="desktop-tower" size={14} color={theme.accent} /> {p.name || t('preview.my_pc')}
          </span>
          {[['CPU', 34], ['RAM', 61], ['GPU', 12]].slice(0, widget.h >= 2 ? 3 : 1).map(([label, value]) => (
            <div class="metric-row" key={label}>
              <span class="muted small">{label}</span>
              <span class="metric-bar">
                <span style={{ width: `${value}%`, background: theme.accent }} />
              </span>
              <span class="small">{t('preview.percent', { value })}</span>
            </div>
          ))}
        </div>
      );
    case 'claude_sessions':
      return (
        <div class="face face-metrics">
          <span class="small ellipsis">
            <Icon name="creation" size={14} color={theme.accent} /> {p.name || 'Claude Code'}
          </span>
          {[
            ['#FBBF24', 'desk-monitor', t('preview.claude_waiting')],
            [theme.accent, 'api-gateway', 'Edit · 6 min'],
            ['#7D86A3', 'website', t('preview.claude_idle')],
          ]
            .slice(0, Math.max(1, widget.h * 2 - 1))
            .map(([color, name, status]) => (
              <div class="claude-row" key={name}>
                <span class="status-dot" style={{ background: color }} />
                <span class="small ellipsis">{name}</span>
                <span class="muted small ellipsis">{status}</span>
              </div>
            ))}
        </div>
      );
    case 'claude_usage':
      return (
        <div class="face face-metrics">
          <span class="small ellipsis">
            <Icon name="chart-bar" size={14} color={theme.accent} /> {p.name || 'Tokens'}
          </span>
          <span class="value">
            {t('preview.tokens')} <span class="muted small">{t('preview.cost')}</span>
          </span>
          {widget.h >= 2 && (
            <div class="usage-bars">
              {[42, 70, 23, 100, 55, 19, 80].map((v, i) => (
                <span key={i} style={{ height: `${v}%`, background: i === 6 ? theme.accent : undefined }} />
              ))}
            </div>
          )}
        </div>
      );
    case 'claude_limits':
      return (
        <div class="face face-row">
          {[[t('preview.window_5h'), 42], [t('preview.window_week'), 78]].map(([label, value]) => (
            <div class="face-gauge" key={label}>
              <svg viewBox="0 0 100 100" class="gauge">
                <path d="M 22 78 A 40 40 0 1 1 78 78" class="gauge-track" />
                <path d={value === 42 ? 'M 22 78 A 40 40 0 0 1 50 10' : 'M 22 78 A 40 40 0 1 1 88 58'} class="gauge-value" style={{ stroke: theme.accent }} />
              </svg>
              <span class="muted small">
                {label} · {t('preview.percent', { value })}
              </span>
            </div>
          ))}
        </div>
      );
    case 'ci_pipelines': {
      const rows = [
        { name: 'mon-app · main', time: '1:35', stages: ['ok', 'run', 'wait'], color: theme.accent },
        { name: 'api · fix/token', time: '4:00', stages: ['ok', 'ok', 'ok'], color: '#4ADE80' },
        { name: 'firmware · !12', time: '10:00', stages: ['ok', 'fail', 'skip'], color: '#F87171' },
      ].slice(0, widget.h);
      const dot = { ok: '#4ADE80', run: theme.accent, wait: '#7D86A3', fail: '#F87171', skip: '#7D86A3' } as Record<string, string>;
      return (
        <div class="face face-metrics">
          {p.name && <span class="small muted ellipsis">{p.name}</span>}
          {rows.map((r) => (
            <span key={r.name} class="small ellipsis">
              <span style={{ color: r.color }}>●</span> {r.name} <span class="muted">{widget.w > 1 ? r.time : ''}</span>
              <br />
              {r.stages.map((s, i) => (
                <span key={i} style={{ color: dot[s] }}>
                  {i ? '–' : ''}●
                </span>
              ))}
            </span>
          ))}
        </div>
      );
    }
    case 'printer':
      return (
        <div class="face face-metrics">
          <span class="small ellipsis">
            <Icon name="printer-3d" size={14} color={theme.accent} /> {p.name || t('widget.printer')}
          </span>
          <span class="value">
            {t('preview.percent', { value: 42 })} <span class="muted small">{t('preview.printer_left')}</span>
          </span>
          <span class="metric-bar">
            <span style={{ width: '42%', background: theme.accent }} />
          </span>
          {widget.h >= 2 && <span class="muted small">{t('preview.printer_temps')}</span>}
        </div>
      );
    case 'pc_gauge':
    case 'ha_gauge':
      return (
        <div class="face face-gauge">
          <svg viewBox="0 0 100 100" class="gauge">
            <path d="M 22 78 A 40 40 0 1 1 78 78" class="gauge-track" />
            <path d="M 22 78 A 40 40 0 1 1 90 45" class="gauge-value" style={{ stroke: theme.accent }} />
          </svg>
          <span class="muted small ellipsis">
            {p.name || (widget.type === 'pc_gauge' ? t(PC_METRICS[p.metric ?? 'cpu']?.label ?? 'metric.cpu') : p.entity) || t('preview.gauge')}
          </span>
        </div>
      );
    case 'shortcut':
      return (
        <div class={`face ${widget.w >= 2 && widget.h === 1 ? 'face-row-start' : 'face-center'}`}>
          <span class="badge" style={{ background: `linear-gradient(${p.color || theme.accent}, ${p.color || theme.accent}99)` }}>
            <Icon name={p.icon || 'application'} size={22} color="#fff" />
          </span>
          <span class="small ellipsis">{p.name || t('widget.shortcut')}</span>
        </div>
      );
    case 'ha_sensor':
      return (
        <div class="face face-sensor">
          <span class="muted small ellipsis">
            <Icon name={p.icon || entityIcon(p.entity || 'sensor.x')} size={14} color={theme.accent} /> {p.name || p.entity || t('preview.sensor')}
          </span>
          {p.format === 'duration' || (p.format !== 'number' && /uptime|fonctionnement|boot/.test(p.entity ?? '')) ? (
            <span class="value">{t('preview.duration')}</span>
          ) : (
            <span class="value">
              {t('preview.number')} <span class="muted small">{p.unit || ''}</span>
            </span>
          )}
        </div>
      );
    case 'ha_climate':
      return (
        <div class={entityFace}>
          <span class="bubble">
            <Icon name={p.icon || entityIcon(p.entity || 'climate.x')} size={big ? 28 : 20} />
          </span>
          <span class="ellipsis">{p.name || p.entity || t(CATALOG[widget.type].label)}</span>
          {widget.w >= 2 && (
            <span class="muted small">
              {widget.w >= 3 || widget.h >= 2 ? `−  ${t('preview.setpoint')}  +` : t('preview.setpoint')}
            </span>
          )}
        </div>
      );
    case 'ha_list':
      return (
        <div class="face face-sensor">
          <span class="muted small ellipsis">{p.name || t(p.mode === 'badges' ? 'preview.status' : 'preview.list')}</span>
          <span class="small ellipsis">
            {((p.items ?? []) as { entity?: string; name?: string }[])
              .map((item) => (p.mode === 'badges' ? '● ' : '') + (item.name || item.entity || '…'))
              .join(p.mode === 'badges' ? '  ' : ' · ')}
          </span>
        </div>
      );
    case 'ha_history':
      return (
        <div class="face face-sensor">
          <span class="small ellipsis">
            <Icon name="chart-line" size={14} color={p.color || theme.accent} /> {p.name || p.entity || t('preview.history')}
          </span>
          <svg viewBox="0 0 100 30" preserveAspectRatio="none" style={{ width: '100%', height: '50%' }}>
            <polyline points="0,22 15,18 30,20 45,10 60,8 75,14 90,12 100,16" fill="none" stroke={p.color || theme.accent} stroke-width="2" />
          </svg>
        </div>
      );
    case 'ha_slider':
      return (
        <div class="face face-sensor">
          <span class="small ellipsis">
            <Icon name={p.icon || entityIcon(p.entity || 'input_number.x')} size={14} color={theme.accent} /> {p.name || p.entity || t('preview.slider')}
          </span>
          <span class="preview-slider">
            <span style={{ width: '45%', background: theme.accent }} />
          </span>
        </div>
      );
    case 'ha_cover':
    case 'ha_select':
    case 'ha_alarm':
      return (
        <div class={entityFace}>
          <span class="bubble">
            <Icon name={p.icon || entityIcon(p.entity || (widget.type === 'ha_cover' ? 'cover.x' : widget.type === 'ha_alarm' ? 'alarm_control_panel.x' : 'select.x'))} size={big ? 28 : 20} />
          </span>
          <span class="ellipsis">{p.name || p.entity || t(CATALOG[widget.type].label)}</span>
          {widget.w >= 2 && widget.type === 'ha_cover' && <span class="muted small">▲  ▼</span>}
        </div>
      );
    case 'ha_light':
    case 'ha_toggle':
      return (
        <div class={entityFace}>
          <span class="bubble">
            <Icon name={p.icon || entityIcon(p.entity || 'light.x')} size={big ? 28 : 20} />
          </span>
          <span class="ellipsis">{p.name || p.entity || t(CATALOG[widget.type].label)}</span>
        </div>
      );
    default:
      // A type this editor does not know (layout written by a newer version)
      return (
        <div class="face face-center muted">
          <Icon name="alert-circle-outline" size={24} />
          <span class="small">{t('preview.unknown')}</span>
        </div>
      );
  }
}

/**
 * @description The page as it will look on the screen, at 1:1 scale on wide windows.
 */
export function Preview({ page, pages, current, onPage, theme, selected, onSelect, onChange, onAddAt }: PreviewProps) {
  const gridRef = useRef<HTMLDivElement>(null);
  const [drag, setDrag] = useState<Drag | null>(null);
  const [ghost, setGhost] = useState<Widget | null>(null);

  // Size of one grid step in screen pixels (cell + gap), measured live because the preview scales
  const step = () => {
    const rect = gridRef.current!.getBoundingClientRect();
    return { x: rect.width / GRID, y: rect.height / GRID };
  };

  const onPointerDown = (e: PointerEvent, widget: Widget, mode: Drag['mode']) => {
    e.stopPropagation();
    (e.currentTarget as Element).setPointerCapture(e.pointerId);
    onSelect(widget.id);
    setDrag({ id: widget.id, mode, startX: e.clientX, startY: e.clientY, origin: widget });
  };

  const onPointerMove = (e: PointerEvent) => {
    if (!drag) return;
    const s = step();
    const dx = Math.round((e.clientX - drag.startX) / s.x);
    const dy = Math.round((e.clientY - drag.startY) / s.y);
    const o = drag.origin;
    const next =
      drag.mode === 'move'
        ? { ...o, x: o.x + dx, y: o.y + dy }
        : { ...o, w: Math.max(1, o.w + dx), h: Math.max(1, o.h + dy) };
    setGhost(fits(page, next.x, next.y, next.w, next.h, o.id) ? next : null);
  };

  const onPointerUp = () => {
    if (drag && ghost) onChange(ghost);
    setDrag(null);
    setGhost(null);
  };

  // Cells not covered by any widget get an "add" button
  const free: { x: number; y: number }[] = [];
  for (let y = 0; y < GRID; y++) for (let x = 0; x < GRID; x++) if (fits(page, x, y, 1, 1)) free.push({ x, y });

  return (
    <div
      class={`screen screen-${theme.style}`}
      style={{ background: theme.style === 'flat' ? FLAT_BACKGROUND : WALLPAPERS[theme.wallpaper]?.css(theme.accent, theme.accent2) }}
    >
      <div class="screen-header">
        <span>{page.title}</span>
        <span class="screen-status">
          <Icon name="laptop" size={16} color="#7d86a3" />
          <Icon name="home-assistant" size={16} color="#b4bcd6" />
          <Icon name="wifi-strength-4" size={16} color="#b4bcd6" />
          12:34
        </span>
      </div>
      <div class="grid" ref={gridRef} onPointerMove={onPointerMove} onPointerUp={onPointerUp} onClick={() => onSelect(null)}>
        {free.map(({ x, y }) => (
          <button
            key={`${x}-${y}`}
            class="cell-add"
            style={{ gridColumn: x + 1, gridRow: y + 1 }}
            title={t('app.add_widget')}
            onClick={(e) => {
              e.stopPropagation();
              onAddAt(x, y);
            }}
          >
            <Icon name="plus" size={18} />
          </button>
        ))}
        {page.widgets.map((w) => {
          const shown = ghost && ghost.id === w.id ? ghost : w;
          const transparent = w.type === 'clock' && !w.props.card;
          return (
            <div
              key={w.id}
              class={`card ${transparent ? 'card-bare' : ''} ${selected === w.id ? 'selected' : ''} ${drag?.id === w.id ? 'dragging' : ''}`}
              style={{ gridColumn: `${shown.x + 1} / span ${shown.w}`, gridRow: `${shown.y + 1} / span ${shown.h}` }}
              onPointerDown={(e) => onPointerDown(e, w, 'move')}
              onClick={(e) => e.stopPropagation()}
            >
              <WidgetFace widget={w} theme={theme} />
              {selected === w.id && <span class="resize" onPointerDown={(e) => onPointerDown(e, w, 'resize')} />}
            </div>
          );
        })}
      </div>
      <div class="screen-footer">
        {pages.length > 1 && (
          <div class="dock">
            {pages.map((p, i) => (
              <button
                key={p.id}
                class={i === current ? 'active' : ''}
                title={p.title}
                style={{
                  // Past 8 pages the buttons shrink, like on the screen, so that 12 still fit
                  width: pages.length > 8 ? `${Math.floor((448 - (pages.length - 1) * 4) / pages.length)}px` : undefined,
                  background: i === current ? theme.accent : undefined,
                }}
                onClick={() => onPage(i)}
              >
                {p.icon ? <Icon name={p.icon} size={22} /> : <span>{[...p.title][0] ?? '?'}</span>}
              </button>
            ))}
          </div>
        )}
      </div>
    </div>
  );
}
