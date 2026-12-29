// The branches ended runs left behind with commits that are on no remote (GET /jobs/branches).
import { t } from './i18n.ts';
import { note, type Note } from './note.ts';
import { call, errorText } from './session.svelte.ts';

export interface Branch {
  repo: string;
  name: string;
  branch: string;
  tip: string;
  when: string;
  subject: string;
  unpushed: number;
}

/** Its id in the page: two repositories may hold a branch of one name. */
export const branchId = (branch: Branch): string => `${branch.repo} ${branch.branch}`;

class Branches {
  list = $state.raw<readonly Branch[]>([]);
  problems = $state.raw<readonly string[]>([]);
  loaded = $state(false);
  /** What became of the branch that was discarded last, or why not. */
  status = $state.raw<{ id: string; note: Note } | null>(null);

  async load(): Promise<void> {
    try {
      const data = await call<{ branches: Branch[]; problems: string[] }>('GET', '/jobs/branches');
      this.list = data.branches;
      this.problems = data.problems;
      this.loaded = true;
    } catch {
      // the last list stays
    }
  }
  async discard(branch: Branch): Promise<void> {
    const id = branchId(branch);
    try {
      await call('POST', '/jobs/branches/discard', { repo: branch.repo, branch: branch.branch, tip: branch.tip });
      this.status = { id, note: note(t('branch_discarded', { branch: branch.branch })) };
    } catch (err) {
      this.status = { id, note: note(t('error') + errorText(err), 'bad') };
    }
    await this.load();
  }
  /** The one the run of a job left. */
  ofJob(id: string): Branch | undefined {
    return this.list.find((branch) => branch.branch.includes(id));
  }
}
export const branches = new Branches();
