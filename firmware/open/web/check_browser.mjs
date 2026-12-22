/* Run against the two documented loopback simulators. No radio access. */
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {mkdir, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {join} from "node:path";
import {fileURLToPath} from "node:url";
import {setTimeout as delay} from "node:timers/promises";

const project = new URL("../../../", import.meta.url);
const h03 = process.argv.includes("--h03");
const release = h03 ? "H03" : "H02";
const evidence = new URL(`evidence/open-${release.toLowerCase()}/`, project);
const stock = new URL("firmware/original/TerraTec_NOXON_90elf_Firmware_6921.zip", project);
const candidate = new URL(`firmware/open/web/build/openNoxon-6921-${release}.bcd`, project);
const own = h03 ? "http://127.0.0.1:8767" : "http://127.0.0.1:8765";
const device = h03 ? "http://127.0.0.1:8768" : "http://127.0.0.1:8766";

await mkdir(evidence, {recursive:true});
const profile = await mkdtemp(`/tmp/opennoxon-${release.toLowerCase()}-chromium-`);
const chrome = spawn(process.env.CHROME || "/usr/bin/google-chrome", [
  "--headless", "--disable-gpu", "--no-first-run", "--disable-background-networking",
  "--remote-debugging-port=0", "--user-data-dir=" + profile, "about:blank",
], {stdio:"ignore"});
let socket;

try {
  let port;
  for (let i=0; i<100 && !port; ++i) {
    await delay(50);
    try { [port] = (await readFile(join(profile, "DevToolsActivePort"), "utf8")).split("\n"); }
    catch (error) { if (error.code !== "ENOENT") throw error; }
    if (chrome.exitCode !== null) throw new Error("Chrome ended before DevTools was ready");
  }
  assert(port);
  const tabs = await (await fetch("http://127.0.0.1:" + port + "/json/list")).json();
  socket = new WebSocket(tabs.find(tab => tab.type === "page").webSocketDebuggerUrl);
  await once(socket, "open");
  const pending = new Map();
  let next = 0;
  socket.addEventListener("message", event => {
    const data = JSON.parse(event.data), job = pending.get(data.id);
    if (!job) return;
    pending.delete(data.id);
    if (data.error) job.reject(new Error(data.error.message));
    else job.resolve(data.result);
  });
  const send = (method, params={}) => new Promise((resolve,reject) => {
    const id = ++next;
    pending.set(id,{resolve,reject});
    socket.send(JSON.stringify({id,method,params}));
  });
  async function evaluate(expression) {
    const answer = await send("Runtime.evaluate", {expression, returnByValue:true});
    if (answer.exceptionDetails) throw new Error(answer.exceptionDetails.text);
    return answer.result.value;
  }
  async function waitFor(expression) {
    for (let i=0; i<150; ++i) {
      if (await evaluate(expression)) return;
      await delay(60);
    }
    const feedback = await evaluate('document.querySelector("#message")?.textContent');
    throw new Error("Browser timeout in " + expression + (feedback ? "\n" + feedback : ""));
  }
  const metrics = (width,height,mobile=false) => send("Emulation.setDeviceMetricsOverride",
    {width,height,deviceScaleFactor:1,mobile});
  async function screenshot(name) {
    const shot = await send("Page.captureScreenshot",{format:"png"});
    await writeFile(new URL(name,evidence),Buffer.from(shot.data,"base64"));
  }
  async function file(url) {
    const {root} = await send("DOM.getDocument");
    const {nodeId} = await send("DOM.querySelector",{nodeId:root.nodeId,selector:'input[name="image"]'});
    assert(nodeId);
    await send("DOM.setFileInputFiles",{nodeId,files:[fileURLToPath(url)]});
  }
  async function stage(url, name) {
    await file(url);
    await evaluate('document.querySelector("#firmware").requestSubmit()');
    await waitFor(`!document.querySelector("#confirm").hidden &&
      document.querySelector("#package-info").textContent.includes(${JSON.stringify(name)})`);
  }

  await metrics(1120,790);
  await send("Page.navigate",{url:own+"/"});
  await waitFor('document.querySelector("#network")?.hidden === false && document.querySelector("#status")?.textContent.includes("192.0.2.42")');
  assert.equal(await evaluate("document.querySelector('h1').textContent"), "openNoxon");
  assert(await evaluate('document.querySelector("#stations").textContent.includes("Sunshine Live")'));
  await screenshot("webinterface.png");
  await evaluate(`(() => {
    const fill=(id,value)=> {
      const field=document.getElementById(id);
      field.value=value;
      field.dispatchEvent(new Event("input",{bubbles:true}));
    };
    fill("mode","wlan");fill("addressing","static");fill("ssid","Nur Simulator");
    fill("ip","192.0.2.77");fill("mask","255.255.255.0");
    fill("gateway","192.0.2.1");fill("dns","192.0.2.1");fill("psk","NurEinTest567");
    document.querySelector("#network").requestSubmit();
  })()`);
  await waitFor('document.querySelector("#status").textContent.includes("192.0.2.77")');
  assert.equal(await evaluate('document.querySelector("#psk").value'), "");
  assert.equal(await evaluate('document.querySelector("#addressing").value'), "static");
  await metrics(390,844,true);
  assert(await evaluate("document.documentElement.scrollWidth <= innerWidth"));
  await metrics(1120,790);
  await send("Page.navigate",{url:device+"/index.asp"});
  await waitFor('document.querySelector("#legacySummary")?.textContent.includes("DHCP aktiv")');
  assert(await evaluate('document.querySelector("#network").hidden && !document.querySelector("#legacyNetwork").hidden'));
  assert.equal(await evaluate('document.querySelectorAll("#stations li").length'), h03 ? 6 : 5);
  if (h03) {
    assert.equal(await evaluate("document.title"), "openNoxon H03");
    assert(await evaluate('document.querySelector("#stations").textContent.includes("Sunshine Live")'));
  }
  await screenshot(`${release.toLowerCase()}-geraeteansicht.png`);

  await send("Page.navigate",{url:own+"/index.asp"});
  await waitFor('document.querySelector("h1")?.textContent === "openNoxon"');
  await evaluate(`document.querySelector('a[href*="firmware_update_prepare.asp"]').click()`);
  await waitFor('location.pathname === "/werkstatt" && document.querySelector("#flash-state")?.textContent.includes("Original 6921")');
  await stage(candidate,"openNoxon " + release);
  await evaluate('document.querySelector("#apply").click()');
  await waitFor(`document.querySelector("#flash-state").textContent.includes("openNoxon ${release}")`);
  await stage(stock,"Original 6921");
  await evaluate('document.querySelector("#interrupt").checked=true;document.querySelector("#apply").click()');
  await waitFor('document.querySelector("#flash-state").textContent.includes("Bootloader-Recovery")');
  await send("Page.navigate",{url:own+"/"});
  await waitFor('location.pathname === "/werkstatt" && document.querySelector("#flash-state").textContent.includes("Bootloader-Recovery")');
  if (h03) await screenshot("h03-recovery.png");
  await stage(stock,"Original 6921");
  await evaluate('document.querySelector("#interrupt").checked=false;document.querySelector("#apply").click()');
  await waitFor('document.querySelector("#flash-state").textContent.includes("Original 6921")');
  console.log(`Chrome OK: root, sender list, own WLAN/static configuration, secret handling, mobile layout, exact device fallback, actual ${release} and interrupted Original 6921 recovery in the simulator.`);
} finally {
  if (socket) socket.close();
  if (chrome.exitCode === null) {
    chrome.kill();
    await once(chrome,"exit");
  }
  await rm(profile,{recursive:true,force:true,maxRetries:3});
}
