#!/usr/bin/env node
/* lua mind — desktop chat that runs the ORIGINAL, UNCHANGED .lua files:
   121.lua  = the NeuralNet engine + main()/send_text() host interface
   buba.lua = its memory, loaded by 121.lua itself (copied to the path it expects:
              data/icons/JpgConverter/buba.ico) — the file bytes are never touched
   viewer.lua = the empty file, dofile'd alongside the others
   The only thing this app adds is the environment the original platform provided:
   a send_text callback, a working io, and byte-correct bridges. */
"use strict";

const http = require("http");
const fs = require("fs");
const path = require("path");
const { spawn } = require("child_process");
const { LuaFactory } = require("wasmoon");

const APP_DIR = (function () {
  const candidates = [path.dirname(process.execPath), process.cwd(), __dirname];
  for (const d of candidates) {
    try { if (fs.existsSync(path.join(d, "121.lua"))) return d; } catch (e) {}
  }
  return path.dirname(process.execPath);
})();
const WEIGHTS_REL = path.join("data", "icons", "JpgConverter", "buba.ico");
const WEIGHTS_PATH = path.join(APP_DIR, WEIGHTS_REL);

/* ---------- byte bridges (the brain stores russian as cp1251 bytes) ---------- */
const CP1251 = "\u0402\u0403\u201a\u0453\u201e\u2026\u2020\u2021\u20ac\u2030\u0409\u2039\u040a\u040c\u040b\u040f\u0452\u2018\u2019\u201c\u201d\u2022\u2013\u2014\u02dc\u2122\u0459\u203a\u045a\u045c\u045b\u045f\u00a0\u040e\u045e\u0408\u00a4\u0490\u00a6\u00a7\u0401\u00a9\u0404\u00ab\u00ac\u00ad\u00ae\u0407\u00b0\u00b1\u0406\u0456\u0491\u00b5\u00b6\u00b7\u0451\u2116\u0454\u00bb\u0458\u0405\u0455\u0457\u0410\u0411\u0412\u0413\u0414\u0415\u0416\u0417\u0418\u0419\u041a\u041b\u041c\u041d\u041e\u041f\u0420\u0421\u0422\u0423\u0424\u0425\u0426\u0427\u0428\u0429\u042a\u042b\u042c\u042d\u042e\u042f\u0430\u0431\u0432\u0433\u0434\u0435\u0436\u0437\u0438\u0439\u043a\u043b\u043c\u043d\u043e\u043f\u0440\u0441\u0442\u0443\u0444\u0445\u0446\u0447\u0448\u0449\u044a\u044b\u044c\u044d\u044e\u044f";
const CP1251_ENC = {};
for (let i = 0; i < 128; i++) CP1251_ENC[CP1251[i]] = 128 + i;
const utf8Enc = new TextEncoder();

function encodeText(text) { /* text -> latin1 string of brain bytes */
  const out = [];
  for (const ch of text) {
    const b = CP1251_ENC[ch];
    if (b !== undefined) { out.push(b); continue; }
    const enc = utf8Enc.encode(ch);
    for (let i = 0; i < enc.length; i++) out.push(enc[i]);
  }
  let s = "";
  for (let i = 0; i < out.length; i += 8192)
    s += String.fromCharCode.apply(null, out.slice(i, i + 8192));
  return s;
}

const utf8Strict = new TextDecoder("utf-8", { fatal: true });
function latin1ToBytes(str) {
  const out = new Uint8Array(str.length);
  for (let i = 0; i < str.length; i++) out[i] = str.charCodeAt(i) & 0xff;
  return out;
}
function decodeHybrid(latin1) { /* brain bytes -> readable text (utf8 first, else cp1251) */
  let out = "";
  const n = latin1.length;
  let i = 0;
  while (i < n) {
    const b = latin1.charCodeAt(i);
    if (b < 0x80) { out += latin1[i]; i++; continue; }
    let len = 0;
    if (b >= 0xc2 && b <= 0xdf) len = 2;
    else if (b >= 0xe0 && b <= 0xef) len = 3;
    else if (b >= 0xf0 && b <= 0xf4) len = 4;
    if (len && i + len <= n) {
      let ok = true;
      for (let j = 1; j < len; j++) {
        const c = latin1.charCodeAt(i + j);
        if ((c & 0xc0) !== 0x80) { ok = false; break; }
      }
      if (ok) {
        try {
          out += utf8Strict.decode(latin1ToBytes(latin1.slice(i, i + len)));
          i += len;
          continue;
        } catch (e) { /* fall through */ }
      }
    }
    out += CP1251[b - 0x80];
    i++;
  }
  return out;
}
function tidy(text) {
  return text.replace(/[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]/g, "").replace(/\r\n/g, "\n").replace(/\r/g, "\n");
}
function toHex(latin1) {
  let s = "";
  for (let i = 0; i < latin1.length; i++) s += latin1.charCodeAt(i).toString(16).padStart(2, "0");
  return s;
}
function fromHex(hex) {
  let s = "";
  for (let i = 0; i < hex.length; i += 2) s += String.fromCharCode(parseInt(hex.substr(i, 2), 16));
  return s;
}

/* ---------- the lua host environment (glue only — the .lua files stay as they are) ---------- */
const HOST_LUA = `
local _io_open = io.open
io.open = function(p, mode)
  -- this host gives the script a read-only disk: save() skips its write
  -- cleanly when open returns nil (see NeuralNet:save in 121.lua).
  -- learning still happens in RAM, in-session, like the website.
  if mode and mode:find("w") then return nil end
  return _io_open(p, mode)
end
local function hex_decode(s)
  return (s:gsub("%x%x", function(h) return string.char(tonumber(h, 16)) end))
end
local function hex_encode(s)
  return (s:gsub(".", function(c) return string.format("%02x", string.byte(c)) end))
end
function ask_hex(hex_text, learn)
  local reply = nil
  send_text = function(t) reply = t end
  main(hex_decode(hex_text), learn and true or false)
  return hex_encode(reply or "")
end
`;

/* ---------- engine ---------- */
function checkFiles() {
  const missing = ["121.lua", "buba.lua", "viewer.lua"].filter(f => !fs.existsSync(path.join(APP_DIR, f)));
  if (missing.length) {
    console.error("missing files next to the app: " + missing.join(", "));
    console.error("keep mind.exe in the same folder as 121.lua, buba.lua, viewer.lua");
    process.exit(1);
  }
}

function ensureWeightsFile() {
  fs.mkdirSync(path.dirname(WEIGHTS_PATH), { recursive: true });
  if (!fs.existsSync(WEIGHTS_PATH))
    fs.writeFileSync(WEIGHTS_PATH, fs.readFileSync(path.join(APP_DIR, "buba.lua")));
}

function wasmPath() {
  if (globalThis.__MIND_WASM_PATH__) return globalThis.__MIND_WASM_PATH__;
  return path.join(path.dirname(require.resolve("wasmoon")), "glue.wasm");
}

let engine = null;
async function getEngine() {
  if (engine) return engine;
  ensureWeightsFile();
  const factory = new LuaFactory(wasmPath());
  await factory.mountFile(WEIGHTS_REL, fs.readFileSync(WEIGHTS_PATH));
  await factory.mountFile("121.lua", fs.readFileSync(path.join(APP_DIR, "121.lua")));
  await factory.mountFile("viewer.lua", fs.readFileSync(path.join(APP_DIR, "viewer.lua")));
  const lua = await factory.createEngine();
  await lua.global.set("send_text", () => {});
  await lua.doString(
    HOST_LUA +
    "\nmath.randomseed(os.time() % 100000 + math.floor(os.clock() * 100000) % 100000)\n" +
    'dofile("121.lua")\n' +
    'pcall(dofile, "viewer.lua")\n'
  );
  engine = lua;
  return lua;
}

async function resetBrain() {
  try { if (engine) await engine.global.close(); } catch (e) {}
  engine = null;
  try { fs.rmSync(WEIGHTS_PATH, { force: true }); } catch (e) {}
  return getEngine();
}

async function ask(text, learn) {
  const lua = await getEngine();
  const seed = encodeText(text);

  /* the same seed search the site uses: the whole message, then a line
     break, then progressively trimmed tails — longest continuation wins */
  const candidates = [seed, seed + "\n"];
  for (let cut = 1; cut < seed.length - 2 && candidates.length < 8; cut++)
    candidates.push(seed.slice(0, seed.length - cut));

  let best = "";
  let first = true;
  for (const cand of candidates) {
    const hexOut = await lua.doString(
      "return ask_hex(" + JSON.stringify(toHex(cand)) + ", " + (first && learn ? "true" : "false") + ")"
    );
    first = false;
    let reply = fromHex(hexOut);
    if (reply.startsWith(cand)) reply = reply.slice(cand.length); /* mind answers with a continuation */
    if (reply.length > best.length) best = reply;
    if (best.trim().length >= 24) break;
  }

  if (best.trim().length >= 640) best = best.slice(0, 640).replace(/\S+$/, "");
  let display = tidy(decodeHybrid(best));
  if (!display.trim()) display = text;
  return display;
}

/* ---------- tiny web ui ---------- */
const UI = globalThis.__MIND_UI_HTML__ != null
  ? globalThis.__MIND_UI_HTML__
  : fs.readFileSync(path.join(APP_DIR, "ui.html"));

function json(res, code, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(code, { "Content-Type": "application/json; charset=utf-8" });
  res.end(body);
}

const server = http.createServer((req, res) => {
  const url = req.url.split("?")[0];
  if (req.method === "GET" && (url === "/" || url === "/index.html")) {
    res.writeHead(200, { "Content-Type": "text/html; charset=utf-8" });
    res.end(UI);
    return;
  }
  if (req.method === "POST" && url === "/api/reply") {
    let body = "";
    req.on("data", c => { body += c; if (body.length > 1e6) req.destroy(); });
    req.on("end", async () => {
      try {
        const { text, learn } = JSON.parse(body);
        const reply = await ask(String(text == null ? "" : text), !!learn);
        json(res, 200, { reply });
      } catch (e) {
        json(res, 500, { error: String(e && e.message || e) });
      }
    });
    return;
  }
  if (req.method === "POST" && url === "/api/reset") {
    resetBrain().then(() => json(res, 200, { ok: true }))
      .catch(e => json(res, 500, { error: String(e && e.message || e) }));
    return;
  }
  res.writeHead(404);
  res.end("not found");
});

/* ---------- boot ---------- */
checkFiles();

const BASE_PORT = 8733;
let port = BASE_PORT;
function listen() {
  server.once("error", err => {
    if (err.code === "EADDRINUSE" && port < BASE_PORT + 10) { port++; listen(); }
    else { console.error("cannot listen:", err.message); process.exit(1); }
  });
  server.listen(port, "127.0.0.1", () => {
    const url = "http://127.0.0.1:" + port;
    console.log("lua mind is running the original 121.lua + buba.lua + viewer.lua");
    console.log("open " + url + " in your browser if it did not open by itself");
    if (process.platform === "win32") {
      try {
        spawn("cmd.exe", ["/c", "start", "", url], { detached: true, stdio: "ignore" }).unref();
      } catch (e) {}
    }
    getEngine().then(() => console.log("brain loaded. say hello."))
      .catch(e => console.error("brain failed to load:", e.message || e));
  });
}
listen();
