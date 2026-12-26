// Makes the key that published firmware is signed with. The private half goes in this Mac's Keychain and nowhere else;
// the public half goes in the apps, as app/key.js. Needed only once: apps that have the old key do not take firmware
// that is signed with a new one, and have to be installed again.
const { execFileSync } = require("node:child_process");
const { generateKeyPairSync } = require("node:crypto");
const fs = require("node:fs");
const path = require("node:path");
const { KEYCHAIN } = require("./publish.js");

const target = path.join(__dirname, "../../app/key.js");
if (fs.existsSync(target)) {
  console.error("There is a key already, see app/key.js. Remove that file first if you are sure that you want another.");
  process.exit(1);
}

const { privateKey, publicKey } = generateKeyPairSync("ec", { namedCurve: "P-256" });
const secret = privateKey.export({ type: "pkcs8", format: "der" }).toString("base64");
// Passed on this way, other programs cannot see it. -T "" has macOS ask you each time that something wants to read it.
const [, account, , service] = KEYCHAIN;
execFileSync("security", ["-i"], {
  input: `add-generic-password -a "${account}" -s "${service}" -T "" -w ${secret}\n`, stdio: ["pipe", "inherit", "inherit"],
});
execFileSync("security", ["find-generic-password", ...KEYCHAIN], { stdio: "ignore" }); // fails if it is not there

const { x, y } = publicKey.export({ format: "jwk" });
const point = Buffer.concat([Buffer.of(4), Buffer.from(x, "base64url"), Buffer.from(y, "base64url")]);
fs.writeFileSync(target, `// The public half of the key that firmware is signed with, made by firmware/tools/new_key.js
export default "${point.toString("base64")}";
`);
console.log(`The private key is in the Keychain as "${service}". Keep a copy of it somewhere safe, see README.md.`);
