/**
 * The "data: <json>" lines of an event stream, by hand: EventSource can neither send a POST body nor the session token.
 * A line that is no JSON ("[DONE]") is passed over.
 */
export async function* streamObjects<T>(body: ReadableStream<Uint8Array>): AsyncGenerator<T> {
  const reader = body.getReader();
  const decoder = new TextDecoder();
  let buffer = '';
  for (;;) {
    const { done, value } = await reader.read();
    if (done) return;
    buffer += decoder.decode(value, { stream: true });
    let nl;
    while ((nl = buffer.indexOf('\n')) !== -1) {
      const line = buffer.slice(0, nl);
      buffer = buffer.slice(nl + 1);
      if (!line.startsWith('data:')) continue;
      let object: T;
      try {
        object = JSON.parse(line.slice(5)) as T;
      } catch {
        continue;
      }
      yield object;
    }
  }
}
