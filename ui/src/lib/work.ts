// The one list of the work: jobs, scheduled runs and kept branches, by what they need of the person.
import type { Branch } from './branches.svelte.ts';
import type { Job } from './jobs.svelte.ts';
import type { Place } from './place.svelte.ts';
import type { Entry } from './schedule.svelte.ts';

export type Section = 'needs' | 'running' | 'planned' | 'ended';
export type Item =
  | { kind: 'job'; id: string; job: Job }
  | { kind: 'entry'; id: string; entry: Entry }
  | { kind: 'branch'; id: string; branch: Branch };

export const placeOf = ({ kind, id }: Item): Place => ({ area: 'work', kind, id });

export function sectionOfJob(job: Job): Section {
  if (job.status === 'running') return 'running';
  if (job.status === 'prefilled' || job.status === 'needs_confirmation' || job.image?.state === 'ready') return 'needs';
  return 'ended';
}
export function sectionOfEntry(entry: Entry): Section {
  if (entry.running || entry.waiting) return 'running';
  return entry.paused ? 'needs' : 'planned';
}

/** Within a section the jobs come first, each kind in the order it was given in. */
export function sortWork(jobs: readonly Job[], entries: readonly Entry[], branches: readonly { id: string; branch: Branch }[]): Record<Section, Item[]> {
  const out: Record<Section, Item[]> = { needs: [], running: [], planned: [], ended: [] };
  for (const job of jobs) out[sectionOfJob(job)].push({ kind: 'job', id: job.id, job });
  for (const entry of entries) out[sectionOfEntry(entry)].push({ kind: 'entry', id: entry.id, entry });
  for (const { id, branch } of branches) out.needs.push({ kind: 'branch', id, branch });
  return out;
}
