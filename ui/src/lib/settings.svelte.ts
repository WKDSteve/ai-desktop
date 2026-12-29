// The two settings of the jobs, and the notice when the defaults are in force instead of the person's settings.
import { t } from './i18n.ts';
import { jobs } from './jobs.svelte.ts';
import { note, type Note } from './note.ts';
import { call, errorText } from './session.svelte.ts';

interface Setting {
  value: string;
  locked?: boolean;
}
interface Answer {
  settings?: Record<string, Setting | undefined>;
  trouble?: { state: 'ok' | 'unreadable' | 'reset'; detail?: string } | null;
}
const troubleOf = ({ trouble }: Answer) => (trouble && trouble.state !== 'ok' ? trouble : null);

class Settings {
  trouble = $state.raw<ReturnType<typeof troubleOf>>(null);
  accept = $state(true);
  areas = $state('');
  /** An environment variable locks a setting; nothing is saved into a file that cannot be read. */
  acceptLocked = $state(false);
  areasLocked = $state(false);
  status = $state.raw<Note>(note(''));
  /** What the person changes before the settings arrive is not overwritten by them. */
  #touched = { accept: false, areas: false };

  touch(which: 'accept' | 'areas'): void {
    this.#touched[which] = true;
  }

  async load(): Promise<void> {
    try {
      const answer = await call<Answer>('GET', '/settings');
      const { settings: s = {} } = answer;
      this.trouble = troubleOf(answer);
      const unreadable = this.trouble?.state === 'unreadable';
      // The model of a job that names none: jobs_model (claude-code: Claude Code with the brief), else default_model.
      jobs.defaultModel = s['jobs_model']?.value || s['default_model']?.value || '';
      if (!this.#touched.accept) this.accept = s['jobs'] ? s['jobs'].value === 'on' : true;
      this.acceptLocked = unreadable || !!s['jobs']?.locked;
      if (!this.#touched.areas) this.areas = s['private_areas']?.value ?? '';
      this.areasLocked = unreadable || !!s['private_areas']?.locked;
    } catch {
      // the fields keep their defaults
    }
  }

  /**
   * Only the setting that changed: the field of the other may still show the page's default. "confirm" saves both after
   * a reset: a person without private areas has nothing to type.
   */
  async save(which: 'jobs' | 'private_areas' | 'confirm'): Promise<void> {
    const patch: Record<string, unknown> = {};
    const confirmed = which === 'confirm';
    if (confirmed) patch['confirm_reset'] = true;
    if ((confirmed || which === 'jobs') && !this.acceptLocked) patch['jobs'] = this.accept ? 'on' : 'off';
    if ((confirmed || which === 'private_areas') && !this.areasLocked) patch['private_areas'] = this.areas;
    if (Object.keys(patch).length === 0) return;
    try {
      const data = await call<Answer>('PUT', '/settings', patch);
      if ('private_areas' in patch) this.areas = data.settings?.['private_areas']?.value ?? '';
      this.trouble = troubleOf(data);
      this.status = note(t('job_settings_saved'));
    } catch (err) {
      this.status = note(t('error') + errorText(err), 'bad');
    }
  }
}
export const settings = new Settings();
