import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { readFile, stat } from "node:fs/promises";
import test from "node:test";

const root = new URL("../", import.meta.url);

test("site uses a strict same-origin runtime policy", async () => {
  const html = await readFile(new URL("index.html", root), "utf8");
  assert.match(html, /Content-Security-Policy/);
  assert.match(html, /connect-src 'self'/);
  assert.doesNotMatch(html, /<(?:script|img)[^>]+src=["']https?:\/\//i);
  assert.doesNotMatch(html, /<link[^>]+href=["']https?:\/\//i);
});

test("release selector replaces local firmware file input", async () => {
  const html = await readFile(new URL("index.html", root), "utf8");
  const app = await readFile(new URL("src/app.js", root), "utf8");
  assert.doesNotMatch(html, /<select|release-select/);
  assert.match(html, /id="release-tag"/);
  assert.match(app, /release.prerelease === false/);
  assert.doesNotMatch(html, /type="file"|firmware-file|file-drop/);
  assert.match(app, /fetch\("\.\/releases\.json"/);
  assert.match(app, /digest !== state\.release\.asset\.sha256/);
  assert.match(app, /flashButton\.addEventListener\("click", startFlash\)/);
});

test("project artwork is wired without stretching the 4:3 hero", async () => {
  const html = await readFile(new URL("index.html", root), "utf8");
  const css = await readFile(new URL("styles.css", root), "utf8");
  const hero = await stat(new URL("assets/doom_on_huskylens_loading_320x240.png", root));
  const social = await stat(new URL("assets/social-preview.png", root));
  assert.ok(hero.size > 0);
  assert.ok(social.size > 0);
  assert.match(html, /og:image" content="https:\/\/aztechell\.github\.io\/doom_on_huskylens\/assets\/social-preview\.png"/);
  assert.match(html, /width="320" height="240"/);
  assert.match(css, /\.hero-art img \{[^}]*aspect-ratio: 4 \/ 3[^}]*object-fit: contain/s);
});

test("bundled HuskyLens ISP stub and licenses are preserved", async () => {
  const stub = await readFile(new URL("isp_stub/isp_prog_huskylens.bin", root));
  const webLicense = await readFile(new URL("LICENSE", root), "utf8");
  const stubLicense = await readFile(new URL("isp_stub/LICENSE", root), "utf8");
  assert.equal(stub.length, 17_856);
  assert.equal(
    createHash("sha256").update(stub).digest("hex"),
    "da6305613ff9179afd439be1227ec877d583cde351afed604c7e053052f57cd7",
  );
  assert.match(webLicense, /Copyright \(c\) 2026 HLWF contributors/);
  assert.match(stubLicense, /Apache License/);
  assert.match(stubLicense, /Version 2\.0, January 2004/);
});

test("published flasher cannot reuse an obsolete ISP stub from browser cache", async () => {
  const html = await readFile(new URL("index.html", root), "utf8");
  const app = await readFile(new URL("src/app.js", root), "utf8");

  assert.match(html, /src\/app\.js\?v=[a-f0-9]+/);
  assert.match(app, /isp_prog_huskylens\.bin\?v=\$\{EXPECTED_STUB_SHA256\}/);
  assert.match(app, /cache:\s*"no-store"/);
});

test("Pages workflow deploys only the generated site artifact", async () => {
  const workflow = await readFile(new URL("../.github/workflows/pages.yml", root), "utf8");
  assert.match(workflow, /release:\s*\n\s+types: \[published, edited, deleted\]/);
  assert.ok(workflow.includes("github.event_name != 'push' || contains(github.event.head_commit.message, '[deploy-pages]')"));
  assert.ok(workflow.includes("github.event.workflow_run.conclusion == 'success'"));
  assert.match(workflow, /build-release-site\.mjs --output _site/);
  assert.match(workflow, /path: _site/);
  assert.doesNotMatch(workflow, /path: \.\s*$/m);
});

test("WAD guide links back to the flasher and covers every firmware IWAD", async () => {
  const home = await readFile(new URL("index.html", root), "utf8");
  const guide = await readFile(new URL("wad.html", root), "utf8");
  const storage = await readFile(new URL("../firmware/src/doom/doom_storage.c", root), "utf8");
  assert.match(home, /href="\.\/wad\.html"/);
  assert.ok(guide.includes('data-page href="./"'));
  assert.ok(guide.includes("https://freedoom.github.io/download.html"));
  const names = [...storage.matchAll(/"\/DOOM\/([A-Z0-9]+\.WAD)"/g)];
  assert.ok(names.length >= 6);
  for (const [, name] of names) assert.ok(guide.toUpperCase().includes(name), name);
});

test("one active section per page and a dedicated recovery download", async () => {
  const pages = ["index.html", "wad.html", "controls.html", "restore.html"];
  for (const page of pages) {
    const html = await readFile(new URL(page, root), "utf8");
    assert.equal(html.match(/aria-current="page"/g)?.length, 1);
    for (const other of pages.filter(name => name !== page)) {
      assert.ok(html.includes('data-page href="./' + (other === "index.html" ? "" : other) + '"'));
    }
    assert.equal(html.includes("HUSKYLENSWithModelV0.5.1bNorm.kfpkg"), page === "restore.html");
    if (page === "restore.html") assert.ok(html.includes("https://wiki.dfrobot.com/sen0305/docs/22603"));
    if (page === "controls.html") {
      for (const lang of ["ru", "en"]) assert.ok(html.includes('<dl lang="' + lang + '">'));
    }
  }
});
