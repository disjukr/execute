import assert from "node:assert/strict";

export function checkDelayImports(run, module, read) {
  const target = read("tests/delay-target.dll");
  for (const variant of ["delay-import", "delay-import-crt"]) {
    const image = read("tests/" + variant + ".exe");
    let output = "";
    const record = chunk => { output += Buffer.from(chunk).toString(); };

    // A file absent from the entire filesystem must not prevent startup.
    assert.equal(run(module, image, record, { commandLine: "n" }), 0);
    assert.equal(output, "before delay\n");
    output = "";
    assert.equal(run(module, image, record, { libraries: { "delay-target.dll": target } }), 0);
    assert.equal(output, "before delay\ndelay target attached\nafter delay\n");
    if (variant === "delay-import") {
      output = "";
      assert.equal(run(module, image, record, { commandLine: "h" }), 0);
      assert.equal(output, "before delay\n");
    }
  }
  let hosted = "";
  assert.equal(run(module, read("tests/delay-host.exe"), chunk => {
    hosted += Buffer.from(chunk).toString();
  }, { libraries: {
    "delay-target.dll": target,
    "delay-parent.dll": read("tests/delay-parent.dll"),
  } }), 0);
  assert.equal(hosted, "delay parent attached\nbefore parent delay\ndelay target attached\n");

  const shortDirectory = Buffer.from(read("tests/delay-import.exe"));
  const optionalHeader = shortDirectory.readUInt32LE(60) + 24;
  shortDirectory.writeUInt32LE(32, optionalHeader + 112 + 13 * 8 + 4);
  assert.throws(() => run(module, shortDirectory, () => {}, { commandLine: "n" }),
    /Unterminated delay import directory/);
  console.log("AMD64 delay imports: lazy activation, name and ordinal lookup, caching, and failure hook passed");
}
