{
  const $ = id => document.getElementById(id), root = document.documentElement, from = document.currentScript.dataset.screens;
  const DESIGNS = JSON.parse($("data").textContent), all = q => [...document.querySelectorAll(q)];
  const hint = $("hint").textContent;
  let design = "sunset", state = "home", timer;

  // ---------------- the box: every picture is what the real one shows
  const NEXT = {listen: ["think", 2400], think: ["speak", 1900], speak: ["done", 5200], done: ["home", 5000]};
  function show(what) {
    state = what;
    clearTimeout(timer);
    $("screen").src = `${from}${design}-${what}.webp`;
    $("hint").style.visibility = what === "home" ? "" : "hidden";
    if (NEXT[what]) timer = setTimeout(show, NEXT[what][1], NEXT[what][0]);
  }
  const load = () => ["listen", "think", "speak", "done"].forEach(s => { new Image().src = `${from}${design}-${s}.webp`; });
  $("box").onpointerenter = load;
  $("box").onclick = () => show(state === "listen" ? "think" : "listen");

  // ---------------- the designs change the whole page, as they change the whole box
  function wear(id) {
    if (!DESIGNS[id]) return;
    design = id;
    const {colors, ask, shape} = DESIGNS[id];
    for (const c of ["bg", "card", "fg", "dim", "off", "accent", "ink"]) root.style.setProperty("--" + c, colors[c]);
    ask.forEach((c, n) => root.style.setProperty("--a" + n, c));
    root.style.setProperty("--r", shape.includes("square") ? 0 : 1);
    root.style.setProperty("--font", shape.includes("mono") ? 'ui-monospace, Menlo, "DejaVu Sans Mono", monospace' : "Montserrat, system-ui, sans-serif");
    all("[data-design]").forEach(b => b.setAttribute("aria-pressed", b.dataset.design === id));
    show(state);
  }
  all("[data-design]").forEach(b => { b.onclick = () => wear(b.dataset.design); });

  // ---------------- install
  function system(which) {
    all("[data-is]").forEach(e => { e.hidden = e.dataset.is !== which; });
    all("[data-for]").forEach(b => b.setAttribute("aria-pressed", b.dataset.for === which));
  }
  all("[data-for]").forEach(b => { b.onclick = () => system(b.dataset.for); });
  system(navigator.userAgent.includes("Windows") ? "windows" : "unix");
  all(".cmd button").forEach(b => {
    const says = b.textContent;
    b.onclick = async () => {
      try { await navigator.clipboard.writeText(b.previousElementSibling.textContent); } catch { getSelection().selectAllChildren(b.previousElementSibling); return; }
      b.textContent = b.dataset.done;
      setTimeout(() => { b.textContent = says; }, 1600);
    };
  });
}
