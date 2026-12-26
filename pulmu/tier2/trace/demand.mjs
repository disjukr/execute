// SPDX-License-Identifier: MIT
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
