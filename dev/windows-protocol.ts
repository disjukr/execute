// The guest shell currently forwards only a bare scheme. Never turn a path,
// arguments or a URI payload into a request to the native Windows shell.
export function guestScheme(uri: unknown) {
  return typeof uri === "string" && uri.length <= 2048 && /^[a-z][a-z0-9+.-]+:$/i.test(uri)
    ? uri.slice(0, -1).toLowerCase() : undefined;
}
