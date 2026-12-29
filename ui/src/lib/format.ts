import { LOCALE } from './i18n.ts';

// Both locales show 24 hours by themselves; hour12 would override them.
const DATE_TIME = new Intl.DateTimeFormat(LOCALE, {
  year: 'numeric', month: '2-digit', day: '2-digit', hour: '2-digit', minute: '2-digit', second: '2-digit',
});
const TIME = new Intl.DateTimeFormat(LOCALE, { hour: '2-digit', minute: '2-digit' });
const DAY = new Intl.DateTimeFormat(LOCALE, { day: '2-digit', month: '2-digit' });
const MS = new Intl.NumberFormat(LOCALE, { style: 'unit', unit: 'millisecond', unitDisplay: 'short' });

/** format() throws on an invalid date, which would end a whole list at one damaged entry; null would be the epoch. */
function dateOf(value: unknown): Date | null {
  if (value == null || value === '') return null;
  const date = new Date(value as string | number);
  return Number.isNaN(date.getTime()) ? null : date;
}

export function formatTs(value: unknown): string {
  const date = dateOf(value);
  return date ? DATE_TIME.format(date) : '–';
}

/** For a list: the time of today, else the day. */
export function shortTs(value: unknown, now = new Date()): string {
  const date = dateOf(value);
  if (!date) return '';
  return date.toDateString() === now.toDateString() ? TIME.format(date) : DAY.format(date);
}

export const formatMs = (ms: unknown): string => MS.format(Number(ms || 0));
export const formatInt = (n: unknown): string => Number(n || 0).toLocaleString(LOCALE);

export const formatCost = (usd: number | null | undefined): string =>
  usd == null ? '—' : Number(usd).toLocaleString(LOCALE, { minimumFractionDigits: 2, maximumFractionDigits: 4 });

export const isoSeconds = (date: Date): string => date.toISOString().replace(/\.\d{3}Z$/, 'Z');
