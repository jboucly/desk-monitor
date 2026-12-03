// Left column of the editor: pages (add, rename, choose the dock icon, reorder, delete) and theme.
import { STYLES, WALLPAPERS, newId } from '../catalog';
import { t } from '../i18n';
import type { Layout, Page, Theme, ThemeStyle, Wallpaper } from '../types';
import { ask } from './Dialog';
import { Icon } from './Icon';
import { IconPicker } from './Pickers';

interface SidebarProps {
  layout: Layout;
  current: number;
  onSelect: (index: number) => void;
  onChange: (layout: Layout) => void;
}

/**
 * @description Copy of `page` with its dock icon set, or removed when `icon` is empty (the screen then
 * shows the first letter of the title).
 */
function withIcon(page: Page, icon: string): Page {
  const { icon: _old, ...rest } = page;
  return icon ? { ...rest, icon } : rest;
}

/**
 * @description Page list and theme controls.
 */
export function Sidebar({ layout, current, onSelect, onChange }: SidebarProps) {
  const setPages = (pages: Page[]) => onChange({ ...layout, pages });
  const setTheme = (patch: Partial<Theme>) => onChange({ ...layout, theme: { ...layout.theme, ...patch } });

  const move = (index: number, delta: number) => {
    const pages = [...layout.pages];
    const [page] = pages.splice(index, 1);
    pages.splice(index + delta, 0, page);
    setPages(pages);
    onSelect(index + delta);
  };

  const add = () => {
    if (layout.pages.length >= 12) return;
    setPages([...layout.pages, { id: newId('p'), title: t('sidebar.new_page'), widgets: [] }]);
    onSelect(layout.pages.length);
  };

  const remove = async (index: number) => {
    if (layout.pages.length <= 1) return;
    if (!(await ask(t('sidebar.delete_ask', { title: layout.pages[index].title }), { confirmLabel: t('common.delete'), danger: true }))) return;
    setPages(layout.pages.filter((_, i) => i !== index));
    onSelect(Math.max(0, index - 1));
  };

  return (
    <aside class="sidebar">
      <h3>{t('app.tab_pages')}</h3>
      <ul class="pages">
        {layout.pages.map((page, i) => (
          <li key={page.id} class={i === current ? 'active' : ''} onClick={() => onSelect(i)}>
            <IconPicker
              compact
              value={page.icon ?? ''}
              placeholder=""
              fallback={[...page.title][0] ?? '?'}
              onChange={(icon) => setPages(layout.pages.map((p, j) => (j === i ? withIcon(p, icon) : p)))}
            />
            <input
              value={page.title}
              maxLength={32}
              onInput={(e) => setPages(layout.pages.map((p, j) => (j === i ? { ...p, title: e.currentTarget.value } : p)))}
            />
            <span class="page-actions">
              <button title={t('common.move_up')} disabled={i === 0} onClick={(e) => (e.stopPropagation(), move(i, -1))}>
                <Icon name="chevron-up" size={16} />
              </button>
              <button title={t('common.move_down')} disabled={i === layout.pages.length - 1} onClick={(e) => (e.stopPropagation(), move(i, 1))}>
                <Icon name="chevron-down" size={16} />
              </button>
              <button title={t('common.delete')} disabled={layout.pages.length <= 1} onClick={(e) => (e.stopPropagation(), remove(i))}>
                <Icon name="close" size={16} />
              </button>
            </span>
          </li>
        ))}
      </ul>
      <button class="ghost" disabled={layout.pages.length >= 12} onClick={add}>
        <Icon name="plus" size={16} /> {t('sidebar.add_page')}
      </button>

      <h3>{t('sidebar.theme')}</h3>
      <label class="field">
        <span>{t('sidebar.style')}</span>
        <select value={layout.theme.style} onChange={(e) => setTheme({ style: e.currentTarget.value as ThemeStyle })}>
          {Object.entries(STYLES).map(([key, label]) => (
            <option key={key} value={key}>
              {t(label)}
            </option>
          ))}
        </select>
      </label>
      {layout.theme.style !== 'flat' && (
        <label class="field">
          <span>{t('sidebar.wallpaper')}</span>
          <select value={layout.theme.wallpaper} onChange={(e) => setTheme({ wallpaper: e.currentTarget.value as Wallpaper })}>
            {Object.entries(WALLPAPERS).map(([key, w]) => (
              <option key={key} value={key}>
                {t(w.label)}
              </option>
            ))}
          </select>
        </label>
      )}
      <div class="row">
        <label class="field">
          <span>Accent</span>
          <input type="color" value={layout.theme.accent} onInput={(e) => setTheme({ accent: e.currentTarget.value.toUpperCase() })} />
        </label>
        <label class="field">
          <span>Accent 2</span>
          <input type="color" value={layout.theme.accent2} onInput={(e) => setTheme({ accent2: e.currentTarget.value.toUpperCase() })} />
        </label>
      </div>
    </aside>
  );
}
