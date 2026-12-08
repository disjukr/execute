// Private, test-only protocol shared by the two dedicated trusted Workers.
export const digest = "a08aa89e74f12b49583e10b49c6a8f93ca4d0ae7802ffb481e6c2e7cc82102bf";
export const compilerBytes = 1046357;
export const maxShaderBytes = 1 << 20;
export const maxOutputBytes = 2 << 20;
export const size = 4;
export const plans = Object.freeze({
  depth: Object.freeze({targets: 1, vertex: 16, fragment: 0, depth: true}),
  mrt: Object.freeze({targets: 2, vertex: null, fragment: null, depth: false}),
});

export const exact = (value, keys) => value !== null && typeof value === "object" &&
  Object.keys(value).length === keys.length && keys.every(key => Object.hasOwn(value, key));
export const approvedPlan = (name) => typeof name === "string" && Object.hasOwn(plans, name);
export const validId = (id) => Number.isSafeInteger(id) && id > 0;
export const validBytes = (data, limit) => data instanceof ArrayBuffer &&
  data.byteLength > 0 && data.byteLength <= limit;
export const reject = (port, id, error) => port.postMessage({
  id: validId(id) ? id : null, error: String(error?.message ?? error).slice(0, 512),
});

export function exactBinding(binding, expected) {
  if (!Array.isArray(binding)) return false;
  if (expected === null) return binding.length === 0;
  if (binding.length !== 1 || !Array.isArray(binding[0])) return false;
  const [name, group, index] = binding[0];
  return binding[0].length === 3 && typeof name === "string" && name.length > 0 &&
    name.length <= 128 && group === 0 && index === expected;
}

export function approveTranslation(name, translation) {
  const plan = approvedPlan(name) && plans[name];
  if (!plan ||
      !exact(translation, ["vertex", "fragment", "vertexBindings", "fragmentBindings"]) ||
      ![translation.vertex, translation.fragment].every(source =>
        typeof source === "string" && source.length > 0 && source.length <= maxOutputBytes / 2) ||
      !exactBinding(translation.vertexBindings, plan.vertex) ||
      !exactBinding(translation.fragmentBindings, plan.fragment)) throw Error("Unsupported fixture binding plan");
  return plan;
}
