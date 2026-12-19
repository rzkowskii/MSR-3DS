"use strict";

const byId = id => document.getElementById(id);
const selected = group => document.querySelector('input[name="' + group + '"]:checked').value;
const GiB = 1024 ** 3;
const session = location.hash.slice(1) || sessionStorage.getItem("msr");
history.replaceState(null, "", "/");
if (session) sessionStorage.setItem("msr", session);

let current = null;
let chosen = null;
let busy = false;
let sending = false;
let aborting = false;
let closed = false;
let polling = false;

async function request(action, values = {}, offset) {
  const binary = offset !== undefined;
  const headers = {
    "X-MSR-Session": session,
    "Content-Type": binary ? "application/octet-stream" : "application/json"
  };
  if (binary) headers["X-Offset"] = String(offset);
  const response = await fetch("/" + action, {
    method: "POST", headers, body: binary ? values : JSON.stringify(values),
    credentials: "omit", cache: "no-store", redirect: "error"
  });
  const result = await response.json();
  if (!response.ok) throw new Error(result.error || "Could not complete the operation.");
  return result;
}

function alertText(message = "") {
  byId("error").hidden = !message;
  byId("error").textContent = message;
}

function duration(seconds) {
  return Math.floor(seconds / 60) + ":" + String(seconds % 60).padStart(2, "0");
}

function sourceInfo() {
  const name = chosen ? chosen.name : current?.source;
  byId("drop").classList.toggle("loaded", Boolean(name));
  byId("file-label").textContent = name || (busy ? "Local disc image" : "Drop your ISO here");
  const info = byId("file-info");
  info.replaceChildren();
  if (name || busy) {
    const size = chosen ? (chosen.size / GiB).toFixed(2) + " GiB  ·  " : "";
    info.textContent = size + (busy || current?.state === "complete" ? "Local image" : "Choose a different file");
  } else {
    const link = document.createElement("u");
    link.textContent = "browse files";
    info.append("or ", link, " to choose a disc image");
  }
  byId("drop").disabled = busy || closed || current?.state === "complete";
  byId("build").disabled = !current || !name || busy || sending || closed || byId("folder").disabled;
}

function options() {
  if (!current) return;
  const output = selected("output");
  const full = selected("mode") === "full";
  const size = (full ? 40 : 5) + (output === "3dsx" ? 0 : 3) + (chosen ? Math.ceil(chosen.size / GiB) : 0);
  byId("path").textContent = current.destination;
  byId("path").title = current.destination;
  const available = current.available / GiB;
  byId("space").textContent = Math.floor(available) + " GiB free  ·  Allow " + size + " GiB for this build";
  byId("space").classList.toggle("warn", available < size);
  byId("build-label-text").textContent = { "3ds": "Build .3ds", "3dsx": "Build SD folder", both: "Build both" }[output];
  byId("tool-info").textContent = !current.can_image ? "This computer supports SD output here. Use --makerom for a cartridge image."
    : output === "3dsx" ? "For Homebrew Launcher on a 3DS or 2DS. Works offline."
    : current.cached ? "Using the local makerom ZIP. Its checksum is checked on every build."
    : "First build downloads makerom from GitHub (under 250 KiB).";
  sourceInfo();
}

function showProgress(title, count, total) {
  byId("activity").textContent = title;
  if (total) {
    byId("bar").max = total;
    byId("bar").value = count;
  } else {
    byId("bar").removeAttribute("value");
  }
  let label = "";
  if (total) {
    const copied = title === "Reading local image";
    label = copied ? Math.floor(count / 1048576) + " / " + Math.ceil(total / 1048576) + " MiB"
                   : count + " / " + total;
  } else {
    label = current.progress[current.progress.length - 1] || "This can take a moment.";
  }
  byId("counts").textContent = label;
  let index = 0;
  if (/circuit|garage|race cars/i.test(title)) index = 1;
  if (/visibility|scenery|sound|radio|artwork/i.test(title)) index = 2;
  if (/Verifying data|output|cartridge/i.test(title)) index = 3;
  if (title === "Stopping conversion") index = -1;
  if (title === "Clearing temporary files") index = 4;
  [...byId("stages").children].forEach((row, i) => {
    row.classList.toggle("past", i < index);
    row.classList.toggle("current", i === index);
  });
}

function render(data) {
  const initial = current === null;
  const changed = initial || current.state !== data.state;
  current = data;
  const finished = data.state === "complete";
  busy = ["reading", "building", "cleaning"].includes(data.state);
  if (initial) {
    if (data.mode && data.output) {
      document.querySelector('input[name="mode"][value="' + data.mode + '"]').checked = true;
      document.querySelector('input[name="output"][value="' + data.output + '"]').checked = true;
    } else if (data.available < 45 * GiB) document.querySelector('[value="starter"]').checked = true;
    if (!data.can_image) {
      document.querySelector('[value="3dsx"]').checked = true;
      document.querySelector('[value="3ds"]').disabled = document.querySelector('[value="both"]').disabled = true;
    }
  }
  if (changed) {
    byId("options").hidden = busy || finished;
    byId("working").hidden = !busy;
    byId("result").hidden = !finished;
    byId("quit").disabled = busy;
    byId("cancel").disabled = data.state === "cleaning";
    if (data.state !== "idle") alertText(data.error);
    options();
  }
  if (busy) {
    byId("phase").textContent = data.mode + " / " + (data.output === "both" ? "Both formats" : "." + data.output);
    byId("elapsed").textContent = duration(data.seconds);
    showProgress(data.title, data.done, data.total);
  }
  if (finished && changed) {
    byId("timing").textContent = (data.mode === "full" ? "Full" : "Starter") + "  ·  " + duration(data.seconds);
    const files = [], instructions = [];
    if (data.output !== "3dsx") {
      files.push("MSR-3DS.3ds");
      instructions.push("Open MSR-3DS.3ds in Azahar. If the file picker only lists .cci, change the extension to .cci.");
    }
    if (data.output !== "3ds") {
      files.push("3ds/msr3ds/");
      instructions.push("Back up existing saves. Copy the entire msr3ds folder into /3ds/ on your SD card, then open Homebrew Launcher.");
    }
    byId("paths").textContent = data.destination + "/\n   " + files.join("\n   ");
    byId("advice").textContent = instructions.join(" ");
  }
  byId("details").hidden = !data.progress.length;
  byId("log").textContent = data.progress.join("\n");
}

async function pick(files) {
  if (busy || sending || closed || !files.length || current?.state === "complete") return;
  alertText();
  const images = [...files].filter(f => /\.(iso|bin)$/i.test(f.name));
  // Common dumps use Track03.bin, Game (Track 3).bin or Game [Track 03].bin.
  const tracks = images.filter(f => /(?:^|\b|track[ ._-]*)0*3(?:\)|\])?\.(iso|bin)$/i.test(f.name));
  if (current?.source) {
    try { render(await request("reset")); }
    catch (error) { return alertText(error.message); }
  }
  if (images.length !== 1 && tracks.length !== 1) {
    chosen = null;
    sourceInfo();
    return alertText("Select one ISO or the Track 3 BIN next to your GDI or CUE listing.");
  }
  chosen = images.length === 1 ? images[0] : tracks[0];
  if (!chosen.size || chosen.size > 2 * GiB) {
    chosen = null;
    alertText("Select a non-empty ISO or Track 3 BIN up to 2 GiB.");
  }
  options();
}

async function start() {
  if (busy || sending || closed || (!chosen && !current?.source)) return;
  alertText();
  aborting = false;
  sending = true;
  let prepared = false;
  byId("build").disabled = true;
  try {
    const source = chosen;
    const args = { mode: selected("mode"), output: selected("output"), preset: !source };
    if (source) Object.assign(args, { size: source.size, type: source.name.split(".").pop().toLowerCase() });
    render(await request("prepare", args));
    prepared = true;
    if (source) {
      for (let at = 0; at < source.size && !aborting; at += 8388608) {
        const end = Math.min(at + 8388608, source.size);
        await request("chunk", source.slice(at, end), at);
        if (!aborting) showProgress("Reading local image", end, source.size);
      }
    }
    if (!aborting) render(await request("start"));
  } catch (error) {
    if (prepared && !aborting) {
      try { render(await request("cancel")); } catch { /* The status check reports a closed launcher. */ }
    }
    if (!aborting) alertText(error.message);
  } finally {
    sending = false;
    sourceInfo();
  }
}

async function action(name) {
  try {
    if (name === "reset") chosen = null;
    if (name === "cancel") {
      byId("cancel").disabled = true;
      aborting = true;
    }
    if (name === "folder") {
      byId("folder").disabled = true;
      byId("build").disabled = true;
    }
    const data = await request(name);
    if (name === "quit") {
      closed = true;
      sessionStorage.removeItem("msr");
      document.querySelector("main").textContent = "Launcher closed. You can close this tab.";
      byId("quit").disabled = true;
      return;
    }
    alertText();
    render(data);
    options();
  } catch (error) {
    alertText(error.message);
  } finally {
    if (!closed) {
      byId("folder").disabled = false;
      sourceInfo();
    }
  }
}

async function poll() {
  if (closed || polling || sending) return;
  polling = true;
  try {
    const previous = current;
    const data = await request("status");
    if (!sending && current === previous) render(data);
  } catch (error) {
    if (!closed) alertText("Reopen the launcher if it has closed. " + error.message);
  } finally {
    polling = false;
  }
}

byId("guide").onclick = () => {
  const help = byId("help-box");
  if (help.showModal) help.showModal();
  else window.alert([...help.querySelectorAll("p")].map(p => p.textContent).join("\n\n"));
};
byId("close").onclick = () => byId("help-box").close();
byId("drop").onclick = () => byId("file").click();
byId("file").onchange = event => {
  pick([...event.target.files]);
  event.target.value = "";
};
for (const name of ["show", "reset", "folder", "cancel", "quit"]) byId(name).onclick = () => action(name);
for (const field of document.querySelectorAll('input[type="radio"]')) field.onchange = options;
byId("build").onclick = start;
window.addEventListener("dragover", event => {
  event.preventDefault();
  if (!busy) document.body.classList.add("dropping");
});
window.addEventListener("dragleave", event => {
  if (!event.relatedTarget) document.body.classList.remove("dropping");
});
window.addEventListener("drop", event => {
  event.preventDefault();
  document.body.classList.remove("dropping");
  pick(event.dataTransfer.files);
});
window.addEventListener("beforeunload", event => {
  if (busy || sending) {
    event.preventDefault();
    event.returnValue = true;
  }
});
poll();
setInterval(poll, 1000);
