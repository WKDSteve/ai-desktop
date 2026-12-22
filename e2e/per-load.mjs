// A count of what the page asks for, of the load it is on: `loadWhole` (load-guard.mjs) loads a page again that lost a
// file, and every load asks again. A count kept across such a load is too high, and that is no finding of the page.

/** A counter of `page` that starts again with every load. Make it before `page.goto`. */
export function countPerLoad(page) {
  let count = 0;
  // The request of the document and not `framenavigated`: that one also reports a change of the hash.
  page.on('request', (request) => {
    if (request.isNavigationRequest() && request.frame() === page.mainFrame()) count = 0;
  });
  return { add: () => (count += 1), value: () => count };
}
