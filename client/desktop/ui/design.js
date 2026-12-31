"use strict";
// How it looks: the same designs as on the box, designs.js is made from them. Colours, corners, font, wave and ground; where things are stays the same.

const stops = ([a, b, c, d]) => `linear-gradient(135deg, ${a} 5%, ${b} 35%, ${c} 65%, ${d} 95%)`;
let design = DESIGNS[0];

function use_design(id) {
  design = DESIGNS.find(d => d.id === id) || DESIGNS[0];
  const root = document.documentElement;
  for (const [name, color] of Object.entries(design.colors)) root.style.setProperty("--" + name, color);
  for (const [name, look] of Object.entries(design.looks)) {
    root.style.setProperty("--g-" + name, stops(look));
    root.style.setProperty("--glow-" + name, look[1]);
  }
  root.style.setProperty("--border", design.border + "px");
  root.dataset.shape = design.shape.join(" ");
  localStorage.design = design.id;
  if (/iPhone|Android/.test(navigator.userAgent)) window.__TAURI__?.core.invoke("looks", {design: design.id});   // its widget
}

/// Each with its button: that says more than its name.
function design_rows(chosen) {
  return DESIGNS.map(d => {
    const spot = document.createElement("span");
    spot.className = "spot";
    spot.style.background = d.colors.bg;
    spot.append(document.createElement("i"));
    spot.firstChild.style.background = stops(d.looks.ask);
    return item(d.name[document.documentElement.lang] || d.name.en, {icon: spot, on: d === design, end: d === design && symbol("ok"), onclick: () => { use_design(d.id); chosen(); }});
  });
}

use_design(localStorage.design);
