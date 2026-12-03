// Language of the editor: the screen's one (settings display.language), the browser's until it is known.
import type { ComponentChild } from 'preact';

import { en } from './en';
import { fr } from './fr';

/**
 * @description Key of a text of the editor.
 */
export type TextKey = keyof typeof fr;

/**
 * @description Languages of the screen and of the editor.
 */
export type Language = 'fr' | 'en';

/**
 * @description Languages offered in the settings, with their own names.
 */
export const LANGUAGES: Record<Language, string> = { fr: 'Français', en: 'English' };

const TEXTS: Record<Language, Record<TextKey, string>> = { fr, en };

let current: Language = navigator.language.toLowerCase().startsWith('fr') ? 'fr' : 'en';
const listeners = new Set<() => void>();

/**
 * @description Text of a key in the current language, with {name} placeholders filled from `vars`.
 * @param key Key of fr.ts.
 * @param vars Values of the placeholders.
 * @returns The translated text.
 */
export function t(key: TextKey, vars?: Record<string, string | number>): string {
  const text = TEXTS[current][key];
  return vars ? text.replace(/\{(\w+)\}/g, (_, name: string) => String(vars[name] ?? '')) : text;
}

/**
 * @description Text of a key whose {name} placeholders are elements (code, links…), for JSX.
 * @param key Key of fr.ts.
 * @param parts Element of each placeholder.
 * @returns The text split around the elements.
 * @example <p>{tx('system.update_hint', { file: <code>desk_monitor.bin</code>, command: <code>idf.py build</code> })}</p>
 */
export function tx(key: TextKey, parts: Record<string, ComponentChild>): ComponentChild[] {
  return TEXTS[current][key].split(/\{(\w+)\}/).map((piece, i) => (i % 2 ? parts[piece] : piece));
}

/**
 * @description Current language.
 */
export function language(): Language {
  return current;
}

/**
 * @description Switches the language and tells the listeners (the App re-renders everything).
 * @param code Language code from the screen; unknown codes are ignored.
 */
export function setLanguage(code: string | undefined): void {
  if (code !== 'fr' && code !== 'en') return;
  document.documentElement.lang = code;
  if (code === current) return;
  current = code;
  listeners.forEach((listener) => listener());
}

/**
 * @description Calls `listener` after every language change.
 * @returns A function that removes the listener.
 */
export function onLanguageChange(listener: () => void): () => void {
  listeners.add(listener);
  return () => listeners.delete(listener);
}
