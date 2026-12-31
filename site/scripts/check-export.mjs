import assert from "node:assert/strict";
import { visibleReleases, latestForPlatform, installerVersion } from "../src/lib/releases.ts";
import { readFile, access, readdir } from "node:fs/promises";
import { fileURLToPath } from "node:url";
import path from "node:path";
const root = fileURLToPath(new URL("../out/", import.meta.url));
const html = await readFile(path.join(root, "index.html"), "utf8");
const base = process.env.NEXT_PUBLIC_BASE_PATH || "";
assert.ok(html.includes("Your camera."));
assert.ok(html.includes("AstroPhoto"));
assert.ok(!/lorem ipsum|placeholder visual|lorem@/i.test(html), "Template content remains");
assert.ok(!/[\p{Emoji_Presentation}\uFE0F]/u.test(html), "Unexpected emoji in exported page");
for (const section of ["workspace", "features", "ownership", "downloads", "start", "android", "documentation"]) assert.ok(html.includes(`id="${section}"`), `Missing ${section}`);
assert.ok(!html.includes("marquee-track"), "Removed scrolling tag strip is still rendered");
const urls = [...html.matchAll(/(?:src|href)="([^"]+)"/g)].map(match => match[1]);
let checked = 0;
for (const url of new Set(urls)) {
  if (url.startsWith("#")) {
    assert.ok(html.includes(`id="${url.slice(1)}"`), `Broken anchor ${url}`);
  } else if (url.startsWith("/")) {
    assert.ok(!base || url.startsWith(base + "/"), `Missing base path: ${url}`);
    const local = decodeURIComponent(url.slice(base.length).split("?")[0]);
    await access(path.join(root, local));
    checked++;
  }
}
const snapshot = JSON.parse(await readFile(new URL("../src/content/releases.json", import.meta.url), "utf8"));
for (const platform of ["Windows", "Android"]) {
  const current = latestForPlatform(snapshot.releases, platform);
  if (!current) continue;
  const version = installerVersion(current.installer);
  if (version) assert.ok(html.includes(`class="package-version">v${version}</span>`), `Missing real ${platform} package version`);
}
for (const release of visibleReleases(snapshot.releases)) for (const installer of release.installers) {
  assert.ok(html.includes(installer.name), `Missing installer ${installer.name}`);
  if (installer.sha256) assert.ok(html.includes(installer.sha256), `Missing SHA-256 ${installer.name}`);
}
const captures = JSON.parse(await readFile(new URL("../src/content/screenshots.json", import.meta.url), "utf8"));
for (const [filename, metadata] of Object.entries(captures.images)) {
  const png = await readFile(path.join(root, "screenshots", filename));
  assert.equal(png.readUInt32BE(16), metadata.width);
  assert.equal(png.readUInt32BE(20), metadata.height);
  if (filename.startsWith("windows-")) {
    assert.ok(metadata.width >= 1280 && metadata.height >= 720, "Use a complete workspace capture");
  }
}
const outputFiles = await readdir(root, { recursive: true });
assert.ok(!outputFiles.some(file => /\.(msi|apk|exe|zip)$/i.test(file)), "Installer or archive copied into the website");
console.log(`Static export verified: ${checked} local assets, all release installers/hashes, navigation anchors, screenshot files and base path "${base}".`);
