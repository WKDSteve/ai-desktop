/** A line about what happened, with a colour of the palette that goes with its words. */
export interface Note {
  text: string;
  tone: 'muted' | 'ok' | 'warn' | 'bad' | 'text';
}
export const note = (text: string, tone: Note['tone'] = 'muted'): Note => ({ text, tone });
