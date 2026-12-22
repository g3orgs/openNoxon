"use strict";

const $ = selector => document.querySelector(selector);
const token = $('meta[name="control-token"]').content;
const network = $("#network");
const firmware = $("#firmware");
const brightness = $("#brightness");
const remote = $("#remote");
let busy = false;
let ticket = null;
let updateOpened = false;
let revision = 0;
let polling = false;
const lcdCanvas = $("#lcd-frame");
const graphics = new URLSearchParams(location.search).get("view") === "lcd";
const pixels = graphics && lcdCanvas.getContext("2d");
let latestFrame = null;
let logoTimer = null;

function paint(frame) {
  const image = pixels.createImageData(128, 64);
  for (let column = 0; column < 1024; column++) {
    const mask = Number.parseInt(frame.slice(column * 2, column * 2 + 2), 16);
    const x = column % 128;
    const top = Math.floor(column / 128) * 8;
    for (let bit = 0; bit < 8; bit++) {
      if (mask & (1 << bit)) {
        image.data.set([255, 255, 255, 255], 4 * (128 * (top + bit) + x));
      }
    }
  }
  pixels.putImageData(image, 0, 0);
}

function showDisplay() {
  clearTimeout(logoTimer);
  logoTimer = null;
  if (latestFrame) paint(latestFrame);
}

function showLogo() {
  if (!pixels) return;
  clearTimeout(logoTimer);
  paint(lcdCanvas.dataset.logo);
  logoTimer = setTimeout(showDisplay, 3000);
}

if (pixels) {
  lcdCanvas.hidden = false;
  $("#lcd").classList.add("accessible");
  $("#lcd-toggle").href = "/werkstatt";
  $("#lcd-toggle").textContent = "Zur Textansicht";
  showLogo();
}

async function request(path, data, binary = false) {
  const options = { cache: "no-store", headers: {} };
  if (pixels) options.headers["X-OpenNoxon-LCD"] = "1";
  if (data !== undefined) {
    options.method = "POST";
    options.headers = {
      ...options.headers,
      "X-OpenNoxon-Simulator": token,
      "Content-Type": binary ? "application/octet-stream" : "application/json",
    };
    options.body = binary ? data : JSON.stringify(data);
  }
  const response = await fetch(path, options);
  const result = await response.json();
  if (!response.ok) throw new Error(result.error || "Die Anfrage ist fehlgeschlagen.");
  return result;
}

function fields() {
  $("#wireless-fields").hidden = network.elements.mode.value !== "wlan";
  $("#address-fields").hidden = network.elements.dhcp.checked;
}

function showKeypad(state) {
  remote.hidden = !state.edit_field;
  $(".presets").hidden = !remote.hidden;
  $("#volume-keys").hidden = !remote.hidden;
  if (remote.hidden) return;
  const text = state.edit_field === 1 || state.edit_field === 2; // SSID or WLAN key
  const labels = ["Leer", ".,?!…", "abc", "def", "ghi", "jkl", "mno", "pqrs", "tuv", "wxyz"];
  for (const button of remote.querySelectorAll("button")) {
    const digit = Number(button.dataset.key);
    if (Number.isInteger(digit)) {
      button.querySelector("small").textContent = text ? labels[digit] : "";
      if (!text) button.title = "";
      else if (digit === 0) button.title = "0, dann Leerzeichen";
      else if (digit === 1) button.title = "1, dann . , ? ! - & @ * # _ ~";
      else button.title = labels[digit].split("").join(" · ") + " · " + digit;
    } else if (button.dataset.key === "louder") {
      button.hidden = !text;
    }
  }
  remote.querySelector("p").hidden = !text;
}

function render(state, refreshForm = false) {
  showKeypad(state);
  $("#lcd").textContent = state.lcd.join("\n");
  $("#lcd").style.opacity = 0.27 + (state.brightness / 100) * 0.73;
  if (pixels) {
    lcdCanvas.style.opacity = $("#lcd").style.opacity;
    if (state.lcd_frame !== latestFrame) {
      latestFrame = state.lcd_frame;
      if (!logoTimer) paint(latestFrame);
    }
  }
  $("#player").textContent = state.player;
  $("#volume").textContent = state.muted ? "Stumm" : state.volume + " dB";
  $("#link-state").textContent = state.connected_ip || state.network;
  $("#brightness-value").textContent = state.brightness + " %";
  if (!brightness.matches(":active")) brightness.value = state.brightness;
  if (refreshForm) {
    network.elements.mode.value = state.config.mode;
    network.elements.dhcp.checked = state.config.dhcp;
    for (const key of ["ssid", "ip", "mask", "gateway", "dns"]) {
      network.elements[key].value = state.config[key];
    }
    fields();
  }
  for (const input of document.querySelectorAll("[data-link]")) {
    input.checked = state.links[input.dataset.link];
  }
  const snap = state.flash_model;
  $("#flash-state").textContent = !snap.available ? "Flash-Modell benötigt das lokale TerraTec-Paket 6921."
    : snap.bootable
    ? "Im Flash-Modell installiert · " + snap.image
    : "Im Flash-Modell aktiv · " + (snap.recoverable ? "Bootloader-Recovery" : "kein Start");
  if (state.update_requested && !updateOpened) $("#recovery-title").focus();
  updateOpened = state.update_requested;
}

async function action(work) {
  if (busy) return;
  busy = true;
  ++revision;
  try {
    $("#message").textContent = "";
    await work();
  } catch (error) {
    $("#message").textContent = error.message;
  } finally {
    busy = false;
  }
}

// A second tap can arrive before the first LCD response. Preserve the order
// without treating queued editor digits as station shortcuts after leaving.
let keySequence = Promise.resolve();
function sendKey(key, held = false, released = false) {
  const editing = !remote.hidden;
  keySequence = keySequence.then(() => action(async () => {
    if (editing && remote.hidden) return;
    if (logoTimer) showDisplay();
    render(await request("/key", { key, held, released }));
  }));
}
for (const button of document.querySelectorAll("button[data-key]")) {
  button.addEventListener("click", event => {
    sendKey(button.dataset.key, event.shiftKey && !event.altKey, event.altKey);
  });
}
const editorKeys = new Map([
  ["+", "louder"], ["Backspace", "previous"], ["Escape", "back"],
  ["ArrowRight", "right"], ["ArrowLeft", "left"], ["ArrowUp", "up"], ["ArrowDown", "down"],
]);
document.addEventListener("keydown", event => {
  if (remote.hidden || event.defaultPrevented || event.isComposing || event.altKey ||
      event.ctrlKey || event.metaKey || event.target.closest("input, select, textarea, .tools")) return;
  const key = /^[0-9]$/.test(event.key) ? event.key : editorKeys.get(event.key);
  if (!key) return;
  event.preventDefault();
  if (!event.repeat) sendKey(key);
});
network.elements.mode.addEventListener("change", fields);
network.elements.dhcp.addEventListener("change", fields);
network.addEventListener("submit", event => {
  event.preventDefault();
  action(async () => {
    const data = Object.fromEntries(new FormData(network));
    data.dhcp = network.elements.dhcp.checked;
    if (!data.psk) delete data.psk;
    render(await request("/network", data), true);
    network.elements.psk.value = "";
  });
});
brightness.addEventListener("input", () => { $("#brightness-value").textContent = brightness.value + " %"; });
brightness.addEventListener("change", () => action(async () => {
  render(await request("/brightness", { value: Number(brightness.value) }));
}));
for (const input of document.querySelectorAll("[data-link]")) {
  input.addEventListener("change", () => action(async () => {
    render(await request("/condition", { link: input.dataset.link, up: input.checked }));
  }));
}
$("#restart").addEventListener("click", () => action(async () => {
  render(await request("/restart", {}), true);
  showLogo();
}));
firmware.elements.image.addEventListener("change", () => {
  ticket = null;
  $("#confirm").hidden = true;
});
function packagePreview(pkg) {
  ticket = pkg.ticket;
  $("#package-info").textContent = [pkg.kind, pkg.board,
    ...pkg.segments.map(item => item.name + " · S" + item.first_sector + "–S" + item.last_sector),
    "SHA-256 " + pkg.sha256,
    "Im Modell werden die Einstellungen zurückgesetzt."].join("\n");
  $("#confirm").hidden = false;
}
$("#stage-model").addEventListener("click", () => action(async () => {
  packagePreview(await request("/stage-model", {}));
}));
firmware.addEventListener("submit", event => {
  event.preventDefault();
  action(async () => {
    $("#confirm").hidden = true;
    const file = firmware.elements.image.files[0];
    packagePreview(await request("/inspect", file, true));
  });
});
$("#apply").addEventListener("click", () => action(async () => {
  const res = await request("/apply", { ticket, interrupted: $("#interrupt").checked });
  ticket = null;
  $("#confirm").hidden = true;
  render(await request("/state"), true);
  $("#message").textContent = res.bootable
    ? res.installed + " startet im Flash-Modell."
    : "Strom unterbrochen. Die Datei kann über die modellierte Recovery erneut eingespielt werden.";
}));

action(async () => { render(await request("/state"), true); });
setInterval(async () => {
  if (busy || polling) return;
  const observed = revision;
  polling = true;
  try {
    const state = await request("/state");
    if (observed === revision) render(state);
  } catch {
    if (observed === revision) $("#message").textContent = "Der Simulator ist nicht erreichbar.";
  } finally {
    polling = false;
  }
}, 600);
