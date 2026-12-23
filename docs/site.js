"use strict";
const $ = (s) => document.querySelector(s);
const all = (s) => [...document.querySelectorAll(s)];

// The hours the pictures in img/day were rendered at; see README.md next to this file.
const HOURS = [6, 6.3, 6.6, 7, 7.6, 8.3, 9, 10, 11, 12, 13, 14, 15, 15.7, 16.3, 16.8, 17.1, 17.4, 17.6, 17.8, 18, 18.1, 18.25, 18.6];
const LAST = HOURS.length - 1;
const canvas = $("#day"), pen = canvas.getContext("2d"), still = $("#still");
const slider = $("#hour"), clock = $("#clock"), play = $("#play"), sun = $("#sun");
const reels = {};
let scene = "yule", timer = 0;

/** Load a scene's day: the picture on screen first, then outwards from it. */
function reel(name) {
  if (reels[name]) return reels[name];
  const frames = (reels[name] = HOURS.map(() => null));
  const here = Math.round(slider.value * LAST);
  const order = HOURS.map((_, i) => i).sort((a, b) => Math.abs(a - here) - Math.abs(b - here));
  const next = () => {
    const i = order.shift();
    if (i === undefined) return;
    const img = new Image();
    img.onload = () => { frames[i] = img; if (name === scene) draw(); next(); };
    img.onerror = next;
    img.src = `img/day/${name}-${String(i).padStart(2, "0")}.webp`;
  };
  for (let k = 0; k < 4; k++) next();
  return frames;
}

/** Nearest loaded picture at or beyond `i`, walking in `step`. */
function loaded(frames, i, step) {
  for (; i >= 0 && i <= LAST; i += step) if (frames[i]) return i;
  return -1;
}

function draw() {
  const at = slider.value * LAST, frames = reel(scene);
  let a = loaded(frames, Math.floor(at), -1), b = loaded(frames, Math.floor(at) + 1, 1);
  if (a < 0) a = b;
  if (b < 0) b = a;
  if (a >= 0) {
    const mix = a === b ? 0 : (at - a) / (b - a);
    if (canvas.width !== frames[a].naturalWidth) { canvas.width = frames[a].naturalWidth; canvas.height = frames[a].naturalHeight; }
    pen.globalAlpha = 1;
    pen.drawImage(frames[a], 0, 0);
    if (mix > 0.004) { pen.globalAlpha = mix; pen.drawImage(frames[b], 0, 0); }
  }
  const i = Math.min(Math.floor(at), LAST - 1), hour = HOURS[i] + (HOURS[i + 1] - HOURS[i]) * (at - i);
  const minutes = Math.round(hour * 60);
  const text = `${String(Math.floor(minutes / 60)).padStart(2, "0")}:${String(minutes % 60).padStart(2, "0")}`;
  clock.value = text;
  slider.setAttribute("aria-valuetext", text);
  // The sun in the logo keeps the same time as the picture.
  sun.setAttribute("cy", (22 - 9 * Math.max(0, Math.sin(((hour - 5.6) / 13) * Math.PI))).toFixed(1));
}

function stop() {
  cancelAnimationFrame(timer);
  timer = 0;
  play.textContent = "play the day";
}

play.addEventListener("click", () => {
  if (timer) return stop();
  play.textContent = "stop";
  if (slider.value > 0.97) slider.value = 0;
  let before = performance.now();
  const step = (now) => {
    const v = +slider.value + (now - before) / 14000;
    before = now;
    slider.value = Math.min(v, 1);
    draw();
    if (v >= 1) return stop();
    timer = requestAnimationFrame(step);
  };
  timer = requestAnimationFrame(step);
});
slider.addEventListener("input", () => { stop(); draw(); });

function choose(name) {
  scene = name;
  for (const b of all("[data-scene]")) b.setAttribute("aria-pressed", b.dataset.scene === name);
  if (!reel(name).some(Boolean)) still.src = `img/day/${name}-20.webp`;
  draw();
}
for (const b of all("[data-scene]")) b.addEventListener("click", () => choose(b.dataset.scene));

// Snow in December and until Epiphany; the plain temple for the rest of the year.
const today = new Date(), month = today.getMonth();
choose(month === 11 || (month === 0 && today.getDate() <= 6) ? "yule" : "temple");

for (const b of all("[data-copy]")) b.addEventListener("click", async () => {
  try {
    await navigator.clipboard.writeText(document.getElementById(b.dataset.copy).textContent);
    b.textContent = "copied";
  } catch {
    getSelection().selectAllChildren(document.getElementById(b.dataset.copy));
    b.textContent = "selected";
  }
  setTimeout(() => { b.textContent = "copy"; }, 1600);
});

const tabs = all("[role=tab]");
function open(tab) {
  for (const t of tabs) {
    const on = t === tab;
    t.setAttribute("aria-selected", on);
    t.tabIndex = on ? 0 : -1;
    document.getElementById(t.getAttribute("aria-controls")).hidden = !on;
  }
}
tabs.forEach((t, i) => {
  t.addEventListener("click", () => open(t));
  t.addEventListener("keydown", (e) => {
    const d = { ArrowRight: 1, ArrowLeft: -1 }[e.key];
    if (!d) return;
    const to = tabs[(i + d + tabs.length) % tabs.length];
    open(to);
    to.focus();
  });
});

const EFFECTS = {
  shadows: ["Four soft shadow cascades for the sun. Lamps and fires share a cached pool of shadow maps.", "The temple with sun shadows"],
  indirect: ["Ambient occlusion and one bounce of light. The wall and the marble pick up colour from what stands next to them.", "The altar with bounced light"],
  fog: ["Volumetric fog, lit by the sun and by every fire in it.", "The temple in evening fog"],
};
for (const b of all("[data-fx]")) b.addEventListener("click", () => {
  const name = b.dataset.fx;
  for (const other of all("[data-fx]")) other.setAttribute("aria-pressed", other === b);
  $("#fx-on").src = `img/${name}-on.webp`;
  $("#fx-off").src = `img/${name}-off.webp`;
  $("#fx-text").textContent = EFFECTS[name][0];
  $("#fx-on").alt = EFFECTS[name][1];
});
$(".compare input").addEventListener("input", (e) => $(".compare").style.setProperty("--cut", `${e.target.value}%`));
