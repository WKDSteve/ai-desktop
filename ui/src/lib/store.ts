// localStorage, or nothing where a private window refuses it: the page then works until it is reloaded.
export const store = {
  getItem(key: string): string | null {
    try {
      return localStorage.getItem(key);
    } catch {
      return null;
    }
  },
  setItem(key: string, value: string): void {
    localStorage.setItem(key, value); // the kit wants to know when a write is refused
  },
};

export function keep(key: string, value: string): void {
  try {
    if (value) localStorage.setItem(key, value);
    else localStorage.removeItem(key);
  } catch {
    // not kept
  }
}
