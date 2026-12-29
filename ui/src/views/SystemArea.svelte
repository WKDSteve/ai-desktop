<script lang="ts">
  import { shellOf } from 'appkit-ui/shell';
  import { t } from '../lib/i18n.ts';
  import SystemView from './SystemView.svelte';

  const shell = shellOf();
  $effect(() => shell?.show({ id: 'system', label: t('system') }));
</script>

<SystemView />
