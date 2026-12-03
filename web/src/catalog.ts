// Widget catalog: labels, default sizes and props, and grid helpers.
import type { Layout, Page, Props, ThemeStyle, Widget, WidgetType } from './types';
import { GRID } from './types';
import { t, type TextKey } from './i18n';

/**
 * @description Editor metadata of a widget type.
 */
export interface WidgetInfo {
  /**
   * @description Text key of the type's name, shown with t().
   */
  label: TextKey;
  icon: string;
  w: number;
  h: number;
  /**
   * @description False for types the firmware does not render yet (PC companion, phase 2/3).
   */
  available: boolean;
  defaults: () => Props;
}

export const CATALOG: Record<WidgetType, WidgetInfo> = {
  clock: { label: 'widget.clock', icon: 'clock-outline', w: 4, h: 2, available: true, defaults: () => ({ show_date: true }) },
  weather: { label: 'widget.weather', icon: 'weather-partly-cloudy', w: 2, h: 2, available: true, defaults: () => ({ mode: 'current' }) },
  ha_light: { label: 'widget.ha_light', icon: 'lightbulb', w: 1, h: 1, available: true, defaults: () => ({ entity: '' }) },
  ha_toggle: { label: 'widget.ha_toggle', icon: 'toggle-switch', w: 1, h: 1, available: true, defaults: () => ({ entity: '' }) },
  ha_sensor: { label: 'widget.ha_sensor', icon: 'thermometer', w: 2, h: 1, available: true, defaults: () => ({ entity: '', decimals: 1 }) },
  ha_gauge: { label: 'widget.ha_gauge', icon: 'gauge', w: 2, h: 2, available: true, defaults: () => ({ entity: '', min: 0, max: 100, unit: '%' }) },
  ha_climate: { label: 'widget.ha_climate', icon: 'thermostat', w: 2, h: 2, available: true, defaults: () => ({ entity: '' }) },
  ha_cover: { label: 'widget.ha_cover', icon: 'window-shutter', w: 2, h: 1, available: true, defaults: () => ({ entity: '' }) },
  ha_slider: { label: 'widget.ha_slider', icon: 'tune-variant', w: 2, h: 1, available: true, defaults: () => ({ entity: '' }) },
  ha_select: { label: 'widget.ha_select', icon: 'format-list-bulleted', w: 2, h: 1, available: true, defaults: () => ({ entity: '' }) },
  ha_list: {
    label: 'widget.ha_list',
    icon: 'server',
    w: 4,
    h: 2,
    available: true,
    defaults: () => ({ name: 'Services', mode: 'badges', items: [{ entity: '' }] }),
  },
  ha_history: { label: 'widget.ha_history', icon: 'chart-line', w: 2, h: 2, available: true, defaults: () => ({ entity: '', hours: 24 }) },
  ha_alarm: { label: 'widget.ha_alarm', icon: 'shield-home', w: 2, h: 1, available: true, defaults: () => ({ entity: '' }) },
  shortcut: {
    label: 'widget.shortcut',
    icon: 'rocket-launch',
    w: 1,
    h: 1,
    available: true,
    defaults: () => ({ name: t('widget.shortcut'), icon: 'application', action: { kind: 'launch', target: '' } }),
  },
  pc_metrics: { label: 'widget.pc_metrics', icon: 'desktop-tower', w: 4, h: 2, available: true, defaults: () => ({}) },
  pc_gauge: { label: 'widget.pc_gauge', icon: 'cpu-64-bit', w: 2, h: 2, available: true, defaults: () => ({ metric: 'cpu' }) },
  media: { label: 'widget.media', icon: 'music', w: 4, h: 2, available: true, defaults: () => ({}) },
  claude_sessions: { label: 'widget.claude_sessions', icon: 'creation', w: 4, h: 2, available: true, defaults: () => ({}) },
  claude_usage: { label: 'widget.claude_usage', icon: 'chart-bar', w: 2, h: 2, available: true, defaults: () => ({}) },
  claude_limits: { label: 'widget.claude_limits', icon: 'timer-sand', w: 2, h: 2, available: true, defaults: () => ({}) },
  printer: { label: 'widget.printer', icon: 'printer-3d', w: 2, h: 2, available: true, defaults: () => ({}) },
  ci_pipelines: { label: 'widget.ci_pipelines', icon: 'source-branch', w: 4, h: 2, available: true, defaults: () => ({}) },
};

/**
 * @description Metrics of the PC companion a pc_gauge can show (same list as the firmware), with text keys.
 */
export const PC_METRICS: Record<string, { label: TextKey; unit: string }> = {
  cpu: { label: 'metric.cpu', unit: '%' },
  ram: { label: 'metric.ram', unit: '%' },
  gpu: { label: 'metric.gpu', unit: '%' },
  vram: { label: 'metric.vram', unit: '%' },
  disk: { label: 'metric.disk', unit: '%' },
  cpu_temp: { label: 'metric.cpu_temp', unit: '°C' },
  gpu_temp: { label: 'metric.gpu_temp', unit: '°C' },
};

/**
 * @description Card styles offered in the editor (text keys), fastest first.
 */
export const STYLES: Record<ThemeStyle, TextKey> = {
  flat: 'style.flat',
  frozen: 'style.frozen',
  glass: 'style.glass',
};

/**
 * @description Screen background of the flat style (same gradient as the device).
 */
export const FLAT_BACKGROUND = 'linear-gradient(#151926, #0b0d13)';

/**
 * @description Wallpaper presets (text key) with a CSS approximation of the device rendering.
 */
export const WALLPAPERS: Record<string, { label: TextKey; css: (accent: string, accent2: string) => string }> = {
  aurora: {
    label: 'wallpaper.aurora',
    css: (a, b) =>
      `radial-gradient(75% 75% at 10% 5%, ${a}8c, transparent 70%), radial-gradient(70% 70% at 100% 50%, ${b}73, transparent 70%), radial-gradient(65% 65% at 25% 105%, #2dd4bf66, transparent 70%), #070a14`,
  },
  nebula: {
    label: 'wallpaper.nebula',
    css: (a, b) =>
      `radial-gradient(70% 70% at 85% 5%, #e879f98c, transparent 70%), radial-gradient(70% 70% at 5% 55%, ${b}73, transparent 70%), radial-gradient(65% 65% at 70% 105%, ${a}66, transparent 70%), #0a0614`,
  },
  ocean: {
    label: 'wallpaper.ocean',
    css: () =>
      `radial-gradient(75% 75% at 15% 0%, #22d3ee80, transparent 70%), radial-gradient(70% 70% at 95% 60%, #3b82f673, transparent 70%), radial-gradient(60% 60% at 20% 105%, #14b8a659, transparent 70%), #030e18`,
  },
  sunset: {
    label: 'wallpaper.sunset',
    css: (_a, b) =>
      `radial-gradient(75% 75% at 0% 10%, #fb923c80, transparent 70%), radial-gradient(70% 70% at 100% 35%, #f472b673, transparent 70%), radial-gradient(70% 70% at 50% 110%, ${b}66, transparent 70%), #120709`,
  },
  midnight: {
    label: 'wallpaper.midnight',
    css: (a, b) => `radial-gradient(80% 80% at 20% 0%, ${a}47, transparent 70%), radial-gradient(80% 80% at 95% 100%, ${b}38, transparent 70%), #05070d`,
  },
};

/**
 * @description Default icon of an entity, chosen from its domain (same rules as the firmware).
 */
export function entityIcon(entity: string): string {
  const domain = entity.split('.')[0];
  const icons: Record<string, string> = {
    light: 'lightbulb',
    switch: 'power-socket-eu',
    fan: 'fan',
    climate: 'thermostat',
    water_heater: 'water-boiler',
    cover: 'blinds',
    input_number: 'tune-variant',
    number: 'tune-variant',
    input_select: 'format-list-bulleted',
    select: 'format-list-bulleted',
    lock: 'lock',
    alarm_control_panel: 'shield-home',
    media_player: 'speaker',
    scene: 'palette',
    script: 'rocket-launch',
    automation: 'rocket-launch',
    input_boolean: 'toggle-switch',
    sensor: 'gauge',
  };
  return icons[domain] ?? 'home-assistant';
}

/**
 * @description Entity domains a widget type accepts in its picker.
 */
export const ENTITY_DOMAINS: Partial<Record<WidgetType, string[]>> = {
  ha_light: ['light'],
  ha_toggle: ['switch', 'light', 'fan', 'input_boolean', 'cover', 'lock', 'scene', 'script', 'automation', 'media_player', 'climate', 'binary_sensor'],
  ha_sensor: ['sensor', 'binary_sensor', 'input_number', 'number'],
  ha_gauge: ['sensor', 'input_number', 'number'],
  ha_climate: ['climate', 'water_heater'],
  ha_cover: ['cover'],
  ha_slider: ['input_number', 'number', 'light', 'fan', 'media_player', 'cover'],
  ha_select: ['input_select', 'select', 'fan'],
  ha_history: ['sensor', 'input_number', 'number'],
  ha_alarm: ['alarm_control_panel', 'lock'],
};

/**
 * @description True when the rectangle fits the grid and does not overlap other widgets (except `ignore`).
 */
export function fits(page: Page, x: number, y: number, w: number, h: number, ignore?: string): boolean {
  if (x < 0 || y < 0 || w < 1 || h < 1 || x + w > GRID || y + h > GRID) return false;
  return page.widgets.every((o) => o.id === ignore || x + w <= o.x || o.x + o.w <= x || y + h <= o.y || o.y + o.h <= y);
}

/**
 * @description First free spot for a widget of the given size, or null when the page is full.
 */
export function findSpot(page: Page, w: number, h: number): { x: number; y: number } | null {
  for (let y = 0; y < GRID; y++) for (let x = 0; x < GRID; x++) if (fits(page, x, y, w, h)) return { x, y };
  return null;
}

/**
 * @description Short unique id for a new widget or page.
 */
export function newId(prefix: string): string {
  return `${prefix}${Math.random().toString(36).slice(2, 7)}`;
}

/**
 * @description Creates a widget of a type at the first free spot (shrunk to 1x1 when needed).
 */
export function createWidget(page: Page, type: WidgetType): Widget | null {
  const info = CATALOG[type];
  for (const [w, h] of [[info.w, info.h], [Math.min(info.w, 2), Math.min(info.h, 2)], [1, 1]]) {
    const spot = findSpot(page, w, h);
    if (spot) return { id: newId('w'), type, ...spot, w, h, props: info.defaults() };
  }
  return null;
}

/**
 * @description Empty layout used before the first load.
 */
export const EMPTY_LAYOUT: Layout = {
  version: 1,
  theme: { accent: '#7C9CFF', accent2: '#C084FC', wallpaper: 'aurora', style: 'flat' },
  pages: [{ id: 'home', title: 'Accueil', widgets: [] }],
};
