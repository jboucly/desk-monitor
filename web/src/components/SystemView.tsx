// Device status, firmware update (OTA upload) and reboot.
import { useEffect, useState } from 'preact/hooks';

import { api } from '../api';
import { language, t, tx } from '../i18n';
import type { Status } from '../types';
import { ask } from './Dialog';

/**
 * @description "2 j 03 h 12 min" ("2 d 03 h 12 min") from a number of seconds.
 */
function formatUptime(seconds: number): string {
  const d = Math.floor(seconds / 86400);
  const h = Math.floor((seconds % 86400) / 3600);
  const m = Math.floor((seconds % 3600) / 60);
  return `${d ? `${d} ${t('system.day_short')} ` : ''}${String(h).padStart(2, '0')} h ${String(m).padStart(2, '0')} min`;
}

/**
 * @description Status table, firmware upload with progress, reboot button.
 */
export function SystemView({ onError, onSaved }: { onError: (error: unknown) => void; onSaved: (message: string) => void }) {
  const [status, setStatus] = useState<Status | null>(null);
  const [progress, setProgress] = useState<number | null>(null);

  useEffect(() => {
    const load = () => api.getStatus().then(setStatus, () => setStatus(null));
    load();
    const timer = setInterval(load, 5000);
    return () => clearInterval(timer);
  }, []);

  const upload = async (file: File) => {
    const size = (file.size / 1024 / 1024).toLocaleString(language(), { minimumFractionDigits: 2, maximumFractionDigits: 2 });
    if (!(await ask(t('system.install_ask', { name: file.name, size }), { confirmLabel: t('system.install') }))) return;
    try {
      setProgress(0);
      await api.uploadFirmware(file, setProgress);
      onSaved(t('system.installed'));
    } catch (e) {
      onError(e);
    } finally {
      setProgress(null);
    }
  };

  const kib = (bytes?: number) => (bytes === undefined ? '—' : `${Math.round(bytes / 1024)} ${t('system.kib')}`);

  return (
    <div class="settings">
      <section class="panel">
        <h3>{t('system.status')}</h3>
        {status ? (
          <table class="status">
            <tbody>
              <tr><td>{t('system.firmware')}</td><td>{status.version}</td></tr>
              <tr><td>{t('system.platform')}</td><td>{status.platform}</td></tr>
              <tr><td>{t('system.ip')}</td><td>{status.ip || '—'}</td></tr>
              {status.rssi !== undefined && <tr><td>{t('system.rssi')}</td><td>{status.rssi} dBm</td></tr>}
              <tr><td>{t('system.uptime')}</td><td>{formatUptime(status.uptime)}</td></tr>
              {status.reset_reason && <tr><td>{t('system.reset_reason')}</td><td>{status.reset_reason}</td></tr>}
              <tr><td>{t('system.heap_internal')}</td><td>{kib(status.heap_internal)}</td></tr>
              <tr><td>{t('system.heap_psram')}</td><td>{kib(status.heap_psram)}</td></tr>
            </tbody>
          </table>
        ) : (
          <p class="muted">{t('system.unreachable')}</p>
        )}
      </section>

      <section class="panel">
        <h3>{t('system.update')}</h3>
        <p class="muted">
          {tx('system.update_hint', { file: <code>firmware/build/desk_monitor.bin</code>, command: <code>idf.py build</code> })}
        </p>
        <input type="file" accept=".bin" disabled={progress !== null} onChange={(e) => e.currentTarget.files?.[0] && upload(e.currentTarget.files[0])} />
        {progress !== null && <progress max={1} value={progress} />}
      </section>

      <section class="panel">
        <h3>{t('system.reboot_title')}</h3>
        <button
          class="ghost"
          onClick={async () =>
            (await ask(t('system.reboot_ask'), { confirmLabel: t('system.reboot') })) && api.reboot().then(() => onSaved(t('system.rebooting')), onError)
          }
        >
          {t('system.reboot_screen')}
        </button>
      </section>
    </div>
  );
}
