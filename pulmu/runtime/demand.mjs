// SPDX-License-Identifier: MIT
// Sampled at the interpreter's existing exponentially spaced heat checks.
// A clock sample covers several visits. It is never taken per instruction.
// Counts and rates are hints only. The original warmup ramp remains a hard
// upper bound, even when there is a queue or the guest clock stops.
export class BaselineDemand {
  #rates = new WeakMap();
  #stats;
  #unit;
  #install;
  #queue = 0;
  #observed = -Infinity;

  constructor(stats, now = () => performance.now()) {
    this.#stats = stats;
    this.now = now;
    if (stats) {
      for (const name of ["queueMs","advanced","deferred","priced","expectedCostMs","expectedSavingsMs",
        "earlyEntries","earlyPages"])
        stats[name] ??= 0;
    }
  }

  // A first translation also pays for lazy compilation of the worker's
  // own code. Bound the prediction for the *next* job, leaving elapsed
  // time and the original compilation cost intact for reporting.
  static estimate(ms, entries) {
    return Math.min(ms, 4 * Math.sqrt(entries));
  }

  // Keep time spent waiting for the worker apart from the cost of
  // producing the module. A second subscriber, cache hit or failed
  // installation cannot make a new translation look free.
  complete(result, installMs) {
    const { compileMs, elapsed = compileMs, queueMs, starts } = result;
    if (result.cache || !starts?.length || !(elapsed > 0) || !Number.isFinite(elapsed)) return;
    const mix = (last, value) => last === undefined ? value : (7 * last + value) / 8;
    const scale = Math.sqrt(starts.length);
    this.#unit = mix(this.#unit, BaselineDemand.estimate(elapsed, starts.length) / scale);
    if (Number.isFinite(installMs) && installMs >= 0)
      this.#install = mix(this.#install, Math.min(2, installMs / scale));
    if (Number.isFinite(queueMs) && queueMs >= 0) {
      this.#queue = Math.min(50, queueMs);
      this.#observed = this.now();
      if (this.#stats) this.#stats.queueMs += queueMs;
    }
  }

  #cost(entries) {
    // A larger entry set amortizes discovery, imports and instantiation.
    return Math.max(0.025, (this.#unit + (this.#install ?? 0)) * Math.sqrt(entries));
  }

  #busy(now, pending) {
    return pending >= 3 || (now - this.#observed < 32 && this.#queue > Math.max(1, this.#cost(4)));
  }

  goal(region, offset, visits, total, work, fallback, limit, pending) {
    if (limit < 1024 || !this.#unit || !work) return fallback;
    const now = this.now();
    let rates = this.#rates.get(region);
    if (!rates) this.#rates.set(region, rates = new Map());
    let sample = rates.get(offset);
    if (!sample || visits < sample.visits) {
      rates.set(offset, {visits, time:now, savedMs:0});
      return fallback;
    }
    // Forecast at most six further windows of comparable work and no
    // more than the recent rate over two 60 Hz frames. Only this CPU's
    // own progress can establish a rate for the current mapping.
    const delta = visits - sample.visits;
    if (!delta) return fallback;
    const duration = Math.max(0.125, now - sample.time);
    const remaining = Math.min(6 * total, 32 * delta / duration);
    sample.visits = visits;
    sample.time = now;
    sample.savedMs = remaining * work * 16e-6;
    const price = this.#cost(4);
    if (this.#busy(now, pending) || sample.savedMs < price / 4) {
      if (total >= fallback && fallback < limit && this.#stats) ++this.#stats.deferred;
      return limit;
    }
    if (total < fallback && total >= Math.max(256, fallback / 4) && sample.savedMs >= price) {
      if (this.#stats) ++this.#stats.advanced;
      return total;
    }
    return fallback;
  }

  available(pending) {
    return !pending && !this.#busy(this.now(), pending);
  }

  // Price the actual covered entry set once it is known. A cold
  // successor contributes no speculative credit. A worker can still
  // run this job after all higher-priority listeners have left.
  forecast(region, entries) {
    const rates = this.#rates.get(region);
    if (!rates || !this.#unit) return;
    let savedMs = 0;
    for (const offset of entries) {
      const sample = rates.get(offset);
      if (!sample) continue;
      savedMs += sample.savedMs;
      rates.delete(offset);
    }
    if (!savedMs) return;
    const costMs = this.#cost(entries.length);
    if (this.#stats) {
      ++this.#stats.priced;
      this.#stats.expectedCostMs += costMs;
      this.#stats.expectedSavingsMs += savedMs;
    }
    return {costMs, savedMs};
  }
}

// A stable external transfer connects two compiled graphs. Project
// only a bounded number of repeat crossings, since an inner loop can
// give either endpoint many more visits than the transfer itself.
export class TransferDemand {
  #unit = 0.233;
  #penalty = 0;

  forecast(first, second, rows) {
    const crossings = Math.min(first.visits, second.visits);
    if (!crossings) return;
    const hot = rows.filter(row => row !== first && row !== second &&
      row.visits * 100 >= crossings * 18).sort((a, b) => b.visits - a.visits);
    const selected = [first, second, ...hot.slice(0, 22)];
    const expected = Math.min(crossings * 3, 131072);
    // Discount the uncertain arm of each conditional. Both visit
    // counts and branch votes describe completed blocks only.
    let exits = 0;
    for (const {branch, visits} of selected) if (branch) {
      const taken = branch - visits;
      exits += Math.min(taken, visits - taken) / visits;
    }
    const savedMs = expected * (23 - 6 * Math.min(1, exits)) * 1e-6;
    const costMs = this.#unit * Math.sqrt(selected.length) + this.#penalty;
    this.#penalty *= 0.875;
    if (savedMs > costMs) return {selected, forecast:{costMs, savedMs}};
  }

  // Keep queue delay out of the price. Cap the influence of one
  // cold start or preemption on the next pair's admission decision.
  complete(compileMs, installMs, count) {
    if (compileMs > 0 && Number.isFinite(compileMs)) {
      const unit = (compileMs + installMs) / Math.sqrt(count);
      this.#unit = (this.#unit * 7 + Math.min(unit, 0.6)) / 8;
    }
  }

  recover(ms = this.#unit) {
    this.#penalty = Math.min(2, this.#penalty + ms);
  }
}
