<script lang="ts">
  // The area of the hub (docs/HUB.md): its participants and messages, and the accounts with their limits.
  import { untrack } from 'svelte';
  import { shellOf } from 'appkit-ui/shell';
  import { everyWhileVisible } from 'appkit-ui/visible';
  import { hub } from '../lib/hub.svelte.ts';
  import { t } from '../lib/i18n.ts';
  import AccountsView from './AccountsView.svelte';
  import HubView from './HubView.svelte';

  let { accounts }: { accounts: boolean } = $props();
  const shell = shellOf();
  $effect(() => shell?.show({ id: 'hub', label: t(accounts ? 'hub_accounts' : 'hub') }));
  $effect(() => untrack(() => hub.show()));
  // A session that stops listening says nothing, and a limit starts anew by itself: it is seen by looking again.
  $effect(() => everyWhileVisible(30_000, () => hub.changed()));
</script>

{#if accounts}<AccountsView />{:else}<HubView />{/if}
