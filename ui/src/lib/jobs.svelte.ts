// Jobs: tasks handed over by the apps of the family (docs/JOBS.md). Their text and output are foreign: text only.
import { whenVisible } from 'appkit-ui/visible';
import { againstRule } from './rule.svelte.ts';
import { note, type Note } from './note.ts';
import { api, call, CallError, errorText } from './session.svelte.ts';
import { word, t } from './i18n.ts';
import { isJobId } from './place.svelte.ts';

export interface JobImage {
  state: string;
  file?: string;
  media_type?: string;
  bytes?: number;
}
export interface Job {
  id: string;
  source: string;
  task_id: string;
  title: string;
  area: string;
  kind: string;
  private: boolean;
  status: string;
  model: string;
  created?: string;
  error?: string;
  runner?: string;
  note?: string;
  brief?: { brief_version: string; contract_schema: string; engine_version?: string } | null;
  image?: JobImage;
  image_error?: string;
  markdown?: string;
  output?: string;
  output_truncated?: boolean;
}

/** While a job runs its output comes only by reading it again: the event queue carries no deltas. */
const POLL_MS = 700;
const IMAGE_LIMITS: Record<string, number> = { 'image/svg+xml': 64 * 1024, 'image/png': 8 * 1024 * 1024 };

/** A job that was opened: what the server says of it, and what the person typed. Kept while the page is open. */
export class OpenJob {
  data = $state.raw<Job | null>(null);
  /** The answer to the last click, in the place of what the server says until that changes. */
  #asked = $state.raw<Job | null>(null);
  #failed = $state.raw<Note | null>(null);
  text = $state('');
  model = $state('');
  submitting = $state(false);
  missing = $state(false);
  #shown = false;
  #timer: ReturnType<typeof setTimeout> | undefined;
  /** Job and model the person wants against the rule. */
  #ruleYes = '';

  constructor(readonly id: string) {}

  /** What the page shows: with the question of a private area, when the last click brought one. */
  readonly now = $derived(this.#asked ?? this.data);
  readonly busy = $derived(this.now?.status === 'running');
  /** The edit exists only in the field: a reload asks first. The text of a running job is read-only. */
  readonly edited = $derived(this.data !== null && !this.busy && this.text !== (this.data.markdown ?? ''));
  readonly status: Note = $derived.by(() => {
    if (this.missing) return note(t('job_lost'), 'bad');
    if (this.#failed) return this.#failed;
    const job = this.now;
    if (!job) return note('');
    return note(
      word('job_status_', job.status) + (job.status === 'failed' ? (job.error ?? '') : ''),
      job.status === 'failed' ? 'bad' : job.status === 'done' ? 'ok' : 'muted',
    );
  });

  get shown(): boolean {
    return this.#shown;
  }
  /** The job is on the page: read it, and again and again while it runs. Returns what ends that. */
  show(): () => void {
    this.#shown = true;
    void this.refresh();
    return () => {
      this.#shown = false;
      clearTimeout(this.#timer);
      this.#dropImage();
    };
  }

  async refresh(): Promise<void> {
    let res: Response;
    try {
      res = await api(`/jobs/${this.id}`);
    } catch {
      return;
    }
    if (!res.ok) {
      this.missing = res.status === 404;
      return;
    }
    const job = (await res.json()) as Job;
    const before = this.data;
    // A late event of an unchanged job keeps the answer to the last click.
    if (JSON.stringify(job) !== JSON.stringify(before)) {
      this.#asked = this.#failed = null;
    }
    // What the person typed stays in the fields; what nobody touched follows the server.
    if (before === null || this.text === (before.markdown ?? '')) this.text = job.markdown ?? '';
    if (before === null) this.model = job.model || '';
    this.missing = false;
    this.data = job;
    if (!this.#shown) return;
    void this.#showImage(job);
    clearTimeout(this.#timer);
    if (job.status === 'running') {
      this.#timer = setTimeout(async () => {
        await whenVisible();
        if (this.#shown) void this.refresh();
      }, POLL_MS);
    } else if (before?.status === 'running') {
      void jobs.load(); // the run ended: its state in the list
    }
  }

  /** Resolves to whether the server asks first (a private area). Disabled until then: a second click would post twice. */
  async run(confirmPrivate = false): Promise<boolean> {
    if (this.submitting) return false;
    if (!confirmPrivate) this.#ruleYes = '';
    this.submitting = true;
    try {
      return await this.#post(confirmPrivate);
    } finally {
      this.submitting = false;
    }
  }
  async #post(confirmPrivate: boolean): Promise<boolean> {
    const model = this.model.trim();
    const wanted = `${this.id} ${model}`;
    const confirmed = this.#ruleYes === wanted;
    try {
      const data = await call<Partial<Job>>('POST', `/jobs/${this.id}/run`, {
        markdown: this.text,
        ...(model && { model }),
        ...(confirmPrivate && { confirm_private: true }),
        ...(confirmed && { confirm_rule: true }),
      });
      if (data.status === 'needs_confirmation' && this.data) {
        this.#failed = null;
        this.#asked = { ...this.data, ...data };
        return true;
      }
    } catch (err) {
      if (err instanceof CallError && err.rule && !confirmed && againstRule(err.rule)) {
        this.#ruleYes = wanted;
        return this.#post(confirmPrivate);
      }
      this.#failed = note(t('error') + errorText(err), 'bad');
      return false;
    }
    await this.refresh();
    void jobs.load();
    return false;
  }

  async stop(): Promise<void> {
    await call('POST', `/jobs/${this.id}/cancel`).catch(() => {});
    await this.refresh();
  }
  async dismiss(): Promise<void> {
    await call('DELETE', `/jobs/${this.id}`).catch(() => {});
    clearTimeout(this.#timer);
    this.#dropImage();
    jobs.forget(this.id);
    await jobs.load();
  }

  // ── the picture of an image job ────────────────────────────────────────────────────────────────────────────────
  // Only ever an <img>, never a link to the blob: opened as a document, it would have the origin of this page.

  /** What is on show, so that the many reads of a job load it once. */
  #imageKey = '';
  #blob: Blob | null = null;
  imageUrl = $state('');
  imageNote = $state.raw<Note>(note(''));
  answering = $state(false);

  #dropImage(): void {
    if (this.imageUrl) URL.revokeObjectURL(this.imageUrl);
    this.imageUrl = this.#imageKey = '';
    this.#blob = null;
  }

  async #showImage({ image, image_error: error }: Job): Promise<void> {
    const ready = image?.state === 'ready';
    const key = image || error ? `${ready ? image.file : error || image?.state}` : '';
    if (key === this.#imageKey) return;
    this.#dropImage();
    this.#imageKey = key;
    this.imageNote = error ? note(t('image_none') + error, 'bad') : note(image && !ready ? word('image_', image.state) : '');
    if (!ready) return;
    let url = '';
    try {
      const res = await api(`/jobs/${this.id}/image`);
      if (!res.ok) throw new Error('HTTP ' + res.status);
      const blob = await res.blob();
      if (key !== this.#imageKey) return;
      if (blob.type !== image.media_type || blob.size !== image.bytes || !(blob.size <= (IMAGE_LIMITS[blob.type] ?? 0))) {
        throw new Error(t('image_mismatch'));
      }
      url = URL.createObjectURL(blob);
      const probe = new Image();
      probe.src = url;
      await probe.decode();
      if (key !== this.#imageKey) return URL.revokeObjectURL(url);
      this.#blob = blob;
      this.imageUrl = url;
    } catch (err) {
      if (url) URL.revokeObjectURL(url);
      if (key !== this.#imageKey) return;
      this.#imageKey = ''; // the next read of the job tries again
      this.imageNote = note(t('image_unreadable') + errorText(err), 'bad');
    }
  }

  /** Accepting ends the picture on the server, so it is saved first, from the bytes this page holds. */
  async answerImage(answer: 'accept' | 'reject'): Promise<void> {
    if (!this.#blob || this.answering) return;
    this.answering = true;
    if (answer === 'accept') {
      const link = document.createElement('a');
      link.href = URL.createObjectURL(this.#blob);
      link.download = `image-${this.id}.${this.#blob.type === 'image/png' ? 'png' : 'svg'}`;
      link.click();
      setTimeout(() => URL.revokeObjectURL(link.href), 10000);
    }
    try {
      const failed = await call('POST', `/jobs/${this.id}/image/${answer}`).then(() => null, (err: unknown) => err);
      await this.refresh();
      const image = this.data?.image;
      if (failed instanceof CallError && failed.http === 409 && image && image.state !== 'ready') {
        this.imageNote = note(t('image_elsewhere') + word('image_', image.state));
      } else if (failed) {
        this.imageNote = note(t('error') + errorText(failed), 'bad');
      }
      void jobs.load();
    } finally {
      this.answering = false;
    }
  }
}

class Jobs {
  list = $state.raw<readonly Job[]>([]);
  loaded = $state(false);
  /** The model of a job that names none. */
  defaultModel = $state('');
  readonly running = $derived(this.list.filter((job) => job.status === 'running').length);
  #open = new Map<string, OpenJob>();
  #known = new Set<string>();
  #first: Promise<unknown> | undefined;

  async load(): Promise<readonly Job[]> {
    try {
      const { jobs: list } = await call<{ jobs: Job[] }>('GET', '/jobs');
      for (const job of list) this.#known.add(job.id);
      this.list = list.toReversed();
      this.loaded = true;
      return list;
    } catch {
      return [];
    }
  }
  start(): Promise<unknown> {
    return (this.#first = this.load());
  }

  open(id: string): OpenJob {
    let job = this.#open.get(id);
    if (!job) this.#open.set(id, (job = new OpenJob(id)));
    return job;
  }
  forget(id: string): void {
    this.#open.delete(id);
  }
  /** A job whose text was edited and not sent. */
  edited(): boolean {
    return [...this.#open.values()].some((job) => job.edited);
  }

  /** The stream of events is connected: read what came before it. Resolves to the newest job that is new to this page. */
  async catchUp(): Promise<Job | null> {
    await this.#first;
    if (!this.loaded) {
      await this.load(); // nothing was known, so nothing is new
      return null;
    }
    const known = new Set(this.#known);
    const list = await this.load();
    for (const job of this.#open.values()) if (job.shown) void job.refresh();
    return list.findLast((job) => !known.has(job.id)) ?? null;
  }
  /** An event names a job. Resolves to it when it is new to this page. */
  async changed(id: string): Promise<Job | null> {
    if (!isJobId(id)) return null;
    // The stream connects at once: before the first list is read, every job would be "new" and an older one be shown
    // over the one of the address.
    await this.#first;
    const isNew = !this.#known.has(id);
    const list = await this.load();
    void this.#open.get(id)?.refresh();
    return isNew ? (list.find((job) => job.id === id) ?? null) : null;
  }
}
export const jobs = new Jobs();
