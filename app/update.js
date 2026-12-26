// Looks for firmware that was published after this app was made. firmware/tools/publish.js puts it there, and signs it
// with a key that is kept offline. As nothing without the right signature is used, the site itself need not be trusted.
import KEY from "./key.js";

const SITE = "https://smudded.github.io/tiny-display/"; // the page may only reach this one, see index.html
const ALGORITHM = { name: "ECDSA", namedCurve: "P-256", hash: "SHA-256" };
// Raise this when new firmware needs something from the app that older apps lack, and NEEDS in firmware/src/version.h
// along with it.
const APP = 1;

const unpack64 = (text) => Uint8Array.from(atob(text), (c) => c.charCodeAt(0));

async function get(name, timeout) {
  const answer = await fetch(SITE + name, { cache: "no-cache", signal: AbortSignal.timeout(timeout) });
  if (!answer.ok) throw new Error(`the site answered ${answer.status}`);
  return new Uint8Array(await answer.arrayBuffer());
}

// What the newest version is, and whether this app can work with it.
export async function latest() {
  const { signed, signature } = JSON.parse(new TextDecoder().decode(await get("latest.json", 15000)));
  const key = await crypto.subtle.importKey("raw", unpack64(KEY), ALGORITHM, false, ["verify"]);
  if (!await crypto.subtle.verify(ALGORITHM, key, unpack64(signature), new TextEncoder().encode(signed)))
    throw new Error("its signature is wrong");
  const { version, needs, file, sha256 } = JSON.parse(signed);
  return { version, file, sha256, usable: needs <= APP };
}

// The firmware itself, for flash.js. Takes what latest() returned.
export async function download({ file, sha256 }) {
  const content = await get(file, 120000);
  const hash = new Uint8Array(await crypto.subtle.digest("SHA-256", content));
  if (btoa(String.fromCharCode(...hash)) !== sha256) throw new Error("it is not what was signed");
  return JSON.parse(new TextDecoder().decode(content));
}
