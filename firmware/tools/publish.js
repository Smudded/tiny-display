// Builds the firmware, signs it and publishes it on the branch that GitHub Pages serves, where app/update.js finds it.
//
// latest.json there says which version is the newest, and is what gets signed. It holds the hash of the file with the
// firmware itself, so that is covered too.
const { execFileSync } = require("node:child_process");
const { createHash, createPrivateKey, createPublicKey, sign, verify } = require("node:crypto");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const bundle = require("./bundle.js");

const root = path.join(__dirname, "../..");
const BRANCH = "gh-pages";
const KEYCHAIN = ["-a", "tiny-display", "-s", "Tiny Display firmware key"];

const git = (args, options) => execFileSync("git", ["-C", root, ...args], { encoding: "utf8", maxBuffer: 1 << 26, ...options }).trim();

function succeeds(...args) {
  try {
    git(args, { stdio: "pipe" });
    return true;
  } catch {
    return false;
  }
}

// Returns the files to publish, by name. The key is as new_key.js makes it, and publicKey as in app/key.js.
function pack(firmware, needs, key, publicKey) {
  const content = JSON.stringify(firmware), file = `firmware-${firmware.version}.json`;
  const signed = JSON.stringify({
    version: firmware.version, needs, file, sha256: createHash("sha256").update(content).digest("base64"),
  });
  const form = { dsaEncoding: "ieee-p1363" }; // the one that browsers use
  const signature = sign("sha256", signed, { ...form, key: createPrivateKey({ key: Buffer.from(key, "base64"), type: "pkcs8", format: "der" }) });

  const point = Buffer.from(publicKey, "base64"), half = (from) => point.subarray(from, from + 32).toString("base64url");
  const theirs = createPublicKey({ key: { kty: "EC", crv: "P-256", x: half(1), y: half(33) }, format: "jwk" });
  if (!verify("sha256", signed, { ...form, key: theirs }, signature)) throw new Error("The key in the Keychain is not the one that belongs to app/key.js.");
  return { "latest.json": JSON.stringify({ signed, signature: signature.toString("base64") }), [file]: content };
}

// Adds files to a branch without checking it out. Returns the new commit.
function commit(files, before, message) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "publish-"));
  try {
    const env = { ...process.env, GIT_INDEX_FILE: path.join(folder, "index") };
    if (before) git(["read-tree", before], { env });
    for (const [name, content] of Object.entries(files)) {
      const blob = git(["hash-object", "-w", "--stdin"], { input: content });
      git(["update-index", "--add", "--cacheinfo", `100644,${blob},${name}`], { env });
    }
    return git(["commit-tree", git(["write-tree"], { env }), ...(before ? ["-p", before] : []), "-m", message]);
  } finally {
    fs.rmSync(folder, { recursive: true });
  }
}

function publish() {
  // Whoever has the firmware should be able to find what it was made from.
  if (git(["status", "--porcelain"])) throw new Error("There are changes that are not committed.");
  git(["fetch", "--quiet", "--prune", "origin"]);
  if (!succeeds("merge-base", "--is-ancestor", "HEAD", "origin/main")) throw new Error("This commit is not on GitHub's main branch yet.");

  const { version, needs } = bundle, tag = `firmware-v${version}`;
  const before = succeeds("rev-parse", "--verify", `origin/${BRANCH}`) ? git(["rev-parse", `origin/${BRANCH}`]) : null;
  if (before) {
    const last = JSON.parse(JSON.parse(git(["show", `${before}:latest.json`])).signed).version;
    if (version <= last) throw new Error(`Version ${last} is published already. Raise the number in firmware/src/version.h first.`);
  }

  console.log(`Building version ${version}…`);
  const firmware = bundle.build();
  console.log("Signing it. macOS asks whether the key may be used.");
  const key = execFileSync("security", ["find-generic-password", ...KEYCHAIN, "-w"], { encoding: "utf8" }).trim();
  const [, publicKey] = fs.readFileSync(path.join(root, "app/key.js"), "utf8").match(/export default "(.+)"/);
  const files = {
    ...pack(firmware, needs, key, publicKey),
    "LICENSE.txt": fs.readFileSync(path.join(root, "LICENSE")),
    "NOTICES.md": fs.readFileSync(path.join(root, "firmware/NOTICES.md")),
    ".nojekyll": "", // has GitHub serve the files as they are
  };
  const made = commit(files, before, `Publish firmware version ${version}\n\nMade from ${git(["rev-parse", "HEAD"])}`);
  git(["push", "--quiet", "--atomic", "origin", `${made}:refs/heads/${BRANCH}`, `HEAD:refs/tags/${tag}`]);
  console.log(`Published version ${version}. The apps can see it in about ten minutes.`);
}

module.exports = { KEYCHAIN, commit, pack };

if (require.main === module) {
  try {
    publish();
  } catch (e) {
    console.error(e.stderr?.toString().trim() || e.message);
    process.exit(1);
  }
}
