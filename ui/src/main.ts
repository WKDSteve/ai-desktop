// The entry of the dashboard. The server allows scripts and styles of this origin only and Trusted Types for Svelte's own
// templates alone (src/main.cpp): foreign text can only ever become text.
import { mount } from 'svelte';
import { installTooltips } from 'appkit-ui/tooltip';
import { everyWhileVisible } from 'appkit-ui/visible';
import './app.css';
import App from './App.svelte';
import { LANG, t } from './lib/i18n.ts';
import { jobs } from './lib/jobs.svelte.ts';
import { settings } from './lib/settings.svelte.ts';

document.documentElement.lang = LANG;
// What the page calls the program; its files, the installer and the repository say ai-desktop.
document.title = `${t('app_name')} Dashboard`;
installTooltips(document, window, { regionLabel: () => t('hint_region') });

mount(App, {
  target: document.getElementById('app') as HTMLElement,
  // The mark of the app is the favicon: the icon generator rewrites only that one inline copy.
  props: { icon: (document.querySelector('link[rel="icon"]') as HTMLLinkElement).href },
});

// A file another program holds: the person's settings are back as soon as it lets go.
everyWhileVisible(60_000, () => (settings.trouble?.state === 'unreadable' ? settings.load() : undefined));

// A reload with an edited job text asks first: the edit exists only in the field, never in the storage (it may come from
// a private area).
window.addEventListener('beforeunload', (event) => {
  if (!jobs.edited()) return;
  event.preventDefault();
  event.returnValue = '';
});
