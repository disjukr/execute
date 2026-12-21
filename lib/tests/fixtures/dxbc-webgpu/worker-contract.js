// Private, test-only protocol shared by the two dedicated trusted Workers.
export const size = 4;
export const plans = Object.freeze({
  depth: Object.freeze({targets: 1, vertex: 0, fragment: 1, depth: true}),
  mrt: Object.freeze({targets: 2, vertex: null, fragment: null, depth: false}),
});

export const exact = (value, keys) => value !== null && typeof value === "object" &&
  Object.keys(value).length === keys.length && keys.every(key => Object.hasOwn(value, key));
export const approvedPlan = (name) => typeof name === "string" && Object.hasOwn(plans, name);
export const validId = (id) => Number.isSafeInteger(id) && id > 0;
export const validBytes = data => data instanceof ArrayBuffer && data.byteLength > 0;
export const ownerToken = value => typeof value === "string" && value.length > 0;
export const reject = (port, id, error) => port.postMessage({
  id: validId(id) ? id : null, error: String(error?.message ?? error).slice(0, 512),
});

export function approveTranslation(name, translation) {
  const plan = approvedPlan(name) && plans[name];
  if (!plan ||
      !exact(translation, ["vertex", "fragment", "vertexBytes", "fragmentBytes", "targets"]) ||
      ![translation.vertex, translation.fragment].every(source =>
        typeof source === "string" && source.length > 0) ||
      translation.vertexBytes !== (plan.depth ? 16 : 0) ||
      translation.fragmentBytes !== (plan.depth ? 16 : 0) ||
      translation.targets !== plan.targets) throw Error("Unsupported fixture binding plan");
  return plan;
}
