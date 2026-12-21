import assert from "node:assert/strict";
import test from "node:test";
import {stockIcon} from "../../browser/shell/stock-icons.ts";

test("stock icons prefer exact device frames, then downsample, then use the largest", () => {
  const icons = {folder:{16:"small",24:"medium",48:"large"},explorer:{24:"task"}};
  assert.equal(stockIcon(icons,"folder",16),"small");
  assert.equal(stockIcon(icons,"folder",20),"medium");
  assert.equal(stockIcon(icons,"folder",40),"large");
  assert.equal(stockIcon(icons,"folder",56),"large");
  assert.equal(stockIcon(icons,"explorer",24),"task");
  assert.equal(stockIcon(icons,"home",16),undefined);
  assert.equal(stockIcon(undefined,"folder",16),undefined);
});
