// Open a page that unicon -web made in Chrome, and check what its program
// does.
//
//    node ci-web-page.mjs page.html check ...
//
// A check is
//
//    a text            that the program writes
//    not:a text        that is not there after the checks before it
//    key:x             press the key x in the window
//    20,30=#ff0000     the color at x,y in the window
//
// Those before a key are done before it is pressed.
//
// CHROME names the browser (default google-chrome). Needs Node 22 or later
// and no packages: it talks to Chrome's DevTools itself.
import { spawn } from "node:child_process";
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { pathToFileURL } from "node:url";
import { inflateSync } from "node:zlib";

const [page, ...checks] = process.argv.slice(2);
const wait = 60;                        // seconds
const profile = mkdtempSync(join(tmpdir(), "chrome-"));
const chrome = spawn(process.env.CHROME || "google-chrome", [
   "--headless=new", "--no-sandbox", "--disable-gpu",
   "--enable-unsafe-swiftshader",
   // Chromium tries features that Chrome does not have yet
   "--disable-field-trial-config",
   "--remote-debugging-port=0", "--user-data-dir=" + profile,
   pathToFileURL(resolve(page)).href], { stdio: ["ignore", "ignore", "pipe"] });

// Chrome writes the address of its DevTools to standard error
const port = await new Promise((found, failed) => {
   let text = "";
   chrome.on("error", failed);
   chrome.on("exit", () => failed(new Error("Chrome ended: " + text)));
   chrome.stderr.on("data", (s) => {
      const m = /DevTools listening on ws:\/\/[^:]*:(\d+)/.exec(text += s);
      if (m) found(m[1]);
      });
   });
const tabs = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
const tab = new WebSocket(tabs.find((t) => t.type === "page")
   .webSocketDebuggerUrl);
await new Promise((opened) => tab.onopen = opened);

const answers = new Map();
tab.onmessage = (m) => {
   const { id, result } = JSON.parse(m.data);
   answers.get(id)?.(result);
   answers.delete(id);
   };

function ask(method, params) {
   return new Promise((answer) => {
      const id = ask.last = (ask.last ?? 0) + 1;
      answers.set(id, answer);
      tab.send(JSON.stringify({ id, method, params }));
      });
   }

async function value(expression) {
   return (await ask("Runtime.evaluate", { expression, returnByValue: true }))
      ?.result?.value;
   }

// the color of the page at x,y of its window: a picture of one pixel
async function color(x, y) {
   const at = await value(`(() => {
      const r = document.getElementById("canvas").getBoundingClientRect();
      return [r.x + scrollX, r.y + scrollY]; })()`);
   const png = Buffer.from((await ask("Page.captureScreenshot", { clip:
      { x: at[0] + x, y: at[1] + y, width: 1, height: 1, scale: 1 } })).data,
      "base64");
   const data = [];
   for (let i = 8; i < png.length; i += 12 + png.readUInt32BE(i))
      if (png.toString("latin1", i + 4, i + 8) === "IDAT")
         data.push(png.subarray(i + 8, i + 8 + png.readUInt32BE(i)));
   return "#" + inflateSync(Buffer.concat(data)).toString("hex", 1, 4);
   }

let text = "";

// what is wrong, if anything
async function check(what) {
   const at = /^(\d+),(\d+)=(#[0-9a-f]{6})$/.exec(what);
   text = await value('document.getElementById("output")?.textContent') ?? "";
   if (at) {
      const it = await color(+at[1], +at[2]);
      return it === at[3] ? "" : "has the color " + it + " and not " + what;
      }
   if (what.startsWith("not:"))
      return text.includes(what.slice(4)) ? "writes: " + what.slice(4) : "";
   return text.includes(what) ? "" : "does not write: " + what;
   }

const wrong = [];
for (const what of checks) {
   if (what.startsWith("key:")) {
      const key = what.slice(4);
      await value('document.getElementById("canvas").focus()');
      for (const type of ["keyDown", "keyUp"])
         await ask("Input.dispatchKeyEvent", { type, key, text: key,
            code: "Key" + key.toUpperCase(),
            windowsVirtualKeyCode: key.toUpperCase().charCodeAt(0) });
      continue;
      }
   let why;
   if (what.startsWith("not:"))
      await new Promise((done) => setTimeout(done, 1000));
   for (let i = 0; (why = await check(what)) && i < wait; i++)
      await new Promise((done) => setTimeout(done, 1000));
   if (why)
      wrong.push(why);
   }
tab.close();
chrome.removeAllListeners("exit");
chrome.once("exit", () => {
   // its other processes may still be ending
   try { rmSync(profile, { recursive: true, maxRetries: 9, retryDelay: 200 }); }
   catch { console.error("left " + profile); }
   });
chrome.kill();
console.log(text);
for (const why of wrong)
   console.log("::error::" + page + " " + why);
process.exitCode = wrong.length > 0 ? 1 : 0;
