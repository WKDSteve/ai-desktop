<script lang="ts">
  // One section of a view at a time: a segmented switcher (a tablist) over the sections, each a button. The view shows
  // the panel whose id is `current` and hides the rest (`hidden`), so the big views (Hub, System, Job, Schedule) are
  // one section at a time. This is local state, not an address: App.svelte keeps the address, and a rail or a tab of
  // the frame still leads to a whole area.
  //
  // A tablist, not the frame's TabStrip: that one is driven by the address and can be pinned and dragged; a section is
  // neither. The selected section follows the focus at once (Left/Right/Up/Down, Home, End), for the panels are there
  // already and showing one costs nothing (the WAI-ARIA tabs pattern, manual roving tabindex as in TabStrip). The view
  // wires each panel as `role="tabpanel"` with `aria-labelledby` of its tab, whose id is `tabId(section)`.
  type Section = { id: string; label: string };
  let {
    name,
    label,
    sections,
    current = $bindable(),
  }: {
    /** A prefix for the ids, unique on the page (e.g. "hub"): a section's tab is `${name}-tab-${id}`. */
    name: string;
    /** What the sections are, the accessible name of the tablist ("Sections of the hub"). */
    label: string;
    sections: readonly Section[];
    /** The id of the open section (two-way). */
    current: string;
  } = $props();

  const tabId = (id: string): string => `${name}-tab-${id}`;

  function focusAt(index: number): void {
    const section = sections[(index + sections.length) % sections.length];
    if (!section) return;
    current = section.id;
    document.getElementById(tabId(section.id))?.focus();
  }
  function key(event: KeyboardEvent, at: number): void {
    if (event.ctrlKey || event.metaKey || event.altKey || event.shiftKey) return;
    const step =
      event.key === 'ArrowRight' || event.key === 'ArrowDown' ? 1 : event.key === 'ArrowLeft' || event.key === 'ArrowUp' ? -1 : 0;
    if (step !== 0) focusAt(at + step);
    else if (event.key === 'Home') focusAt(0);
    else if (event.key === 'End') focusAt(sections.length - 1);
    else return;
    event.preventDefault();
  }
</script>

<div class="sections" role="tablist" aria-label={label}>
  {#each sections as section, at (section.id)}
    <button
      type="button"
      role="tab"
      id={tabId(section.id)}
      class="section"
      aria-selected={section.id === current}
      tabindex={section.id === current ? 0 : -1}
      onclick={() => (current = section.id)}
      onkeydown={(e) => key(e, at)}>{section.label}</button
    >
  {/each}
</div>

<style>
  /* A row of segments on the existing surface and radius of appkit; it scrolls sideways when the labels do not fit,
     rather than wrapping onto a second row (the tab order and the selected one stay easy to follow). */
  .sections {
    display: flex;
    gap: 0.2rem;
    margin-block: 0 1rem;
    padding: 0.2rem;
    overflow-x: auto;
    background: var(--surface-2);
    border-radius: var(--radius);
  }
  .section {
    flex: 1 1 auto;
    /* never below the label: when the segments do not fit, the row scrolls instead of cutting a word */
    min-inline-size: max-content;
    min-block-size: 32px;
    padding: 0.3rem 0.85rem;
    color: var(--muted);
    background: none;
    /* a border on every segment, so the selected one changes colour without changing size */
    border: 1px solid transparent;
    border-radius: calc(var(--radius) - 2px);
    font: inherit;
    white-space: nowrap;
    cursor: pointer;
  }
  .section:hover {
    color: var(--text);
  }
  /* Not the colour alone (WCAG 1.4.1): a filled surface and a real border, which forced colours keep (unlike a
     background or a shadow). aria-selected drives it, so the look can never disagree with what a reader is told. */
  .section[aria-selected='true'] {
    color: var(--text);
    background: var(--surface);
    border-color: var(--line);
  }
  .section:focus-visible {
    outline-offset: -2px;
  }
  @supports (scrollbar-width: none) {
    .sections {
      scrollbar-width: none;
    }
  }
  @media (pointer: coarse) {
    .section {
      min-block-size: 44px;
    }
  }
</style>
