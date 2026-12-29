// The words of the page in the first language the browser asks for that it has, and the kit's words of the shell.
import { fill, pickLang } from 'appkit-ui/i18n';
import { shellTexts, type ShellKey } from 'appkit-ui/shell';
import { STRINGS } from './strings.ts';

export type Key = keyof typeof STRINGS;
type Values = Record<string, string | number>;

const languages = typeof navigator === 'undefined' ? [] : navigator.languages?.length ? navigator.languages : [navigator.language];
export const LANG = pickLang(languages, ['de', 'en'] as const, 'en');
/** Numbers, dates and times in the form of that language. */
export const LOCALE = LANG === 'de' ? 'de-AT' : 'en-GB';

/** The text with its {name} holes filled; the values are plain text, never HTML. */
export const t = (key: Key, values?: Values): string => fill(STRINGS[key][LANG === 'de' ? 0 : 1], values);

/** The word for a value of the server (`status_` and `running`); one this page does not know shows as it is. */
export const word = (prefix: string, value: string): string =>
  Object.hasOwn(STRINGS, prefix + value) ? t((prefix + value) as Key) : value;

export const shellText = (key: ShellKey, params?: Record<string, string>): string => fill(shellTexts[LANG][key], params);
