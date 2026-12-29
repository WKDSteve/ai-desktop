<script lang="ts">
  // A mark in the colour of a state. It is only a mark: the words beside it say the same.
  let { tone }: { tone: 'muted' | 'ok' | 'warn' | 'bad' | 'busy' } = $props();
</script>

<span class="dot {tone}" aria-hidden="true"></span>

<style>
  .dot {
    flex: none;
    inline-size: 0.55rem;
    block-size: 0.55rem;
    border-radius: 50%;
    background: var(--muted);
  }
  .ok {
    background: var(--ok);
  }
  .warn {
    background: var(--warn);
  }
  .bad {
    background: var(--bad);
  }
  .busy {
    background: var(--accent);
  }
</style>
