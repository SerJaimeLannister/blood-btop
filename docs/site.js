"use strict";

const terminal = document.querySelector(".terminal");
const themeControls = document.querySelector(".theme-buttons");
themeControls.hidden = false;
for (const button of themeControls.querySelectorAll("button")) {
  button.addEventListener("click", () => {
    terminal.dataset.theme = button.dataset.themeButton;
    for (const option of themeControls.querySelectorAll("button")) {
      option.setAttribute("aria-pressed", String(option === button));
    }
  });
}

const pauseButton = document.querySelector("[data-pause]");
const lessMotion = matchMedia("(prefers-reduced-motion: reduce)");
const demoCPU = document.querySelector("[data-demo-cpu]");
const graphs = [...document.querySelectorAll("[data-graph]")];
const cpuLevels = [24, 31, 39, 34, 28, 21, 17, 22];
let tick = 0;
let timer;
let running = !lessMotion.matches;

function drawDemo() {
  tick += 1;
  demoCPU.textContent = `${cpuLevels[tick % cpuLevels.length]}%`;
  for (const graph of graphs) {
    const cpu = graph.dataset.graph === "cpu";
    const width = cpu ? 480 : 240;
    const height = cpu ? 110 : 42;
    const points = cpu ? 36 : 26;
    const samples = Array.from({ length: points }, (_, index) => {
      const t = index + tick;
      const wave = (Math.sin(t * .49) + Math.sin(t * 1.73) * .48 + 1.48) / 2.96;
      const peak = Math.max(0, Math.sin(t * .173)) ** 10;
      const y = height * (.94 - .32 * wave - .39 * peak);
      return `${(width * index / (points - 1)).toFixed(1)} ${y.toFixed(1)}`;
    });
    graph.setAttribute("d", `M${samples.join(" ")}`);
  }
}

function syncDemo() {
  clearInterval(timer);
  pauseButton.textContent = running ? "Pause demo" : "Play demo";
  if (running && !document.hidden) timer = setInterval(drawDemo, 1100);
}

pauseButton.hidden = false;
pauseButton.addEventListener("click", () => {
  running = !running;
  syncDemo();
});
document.addEventListener("visibilitychange", syncDemo);
lessMotion.addEventListener("change", ({ matches }) => {
  if (matches) {
    running = false;
    syncDemo();
  }
});
syncDemo();

const benchControls = document.querySelector(".bench-buttons");
const benchmarkButtons = [...benchControls.querySelectorAll("button")];
for (const cell of document.querySelectorAll("[data-width]")) {
  const width = Math.min(100, Math.max(0, Number(cell.dataset.width)));
  cell.style.setProperty("--bar", `calc(${width}% - ${width / 100}em)`);
}
function selectBenchmark(active) {
  for (const button of benchmarkButtons) {
    const selected = button === active;
    button.setAttribute("aria-pressed", String(selected));
    document.getElementById(button.getAttribute("aria-controls")).hidden = !selected;
  }
}
benchControls.hidden = false;
selectBenchmark(benchmarkButtons[0]);
for (const button of benchmarkButtons) {
  button.addEventListener("click", () => selectBenchmark(button));
}

for (const button of document.querySelectorAll("[data-copy]")) {
  const code = document.getElementById(button.dataset.copy);
  let reset;
  button.hidden = false;
  button.addEventListener("click", async () => {
    try {
      await navigator.clipboard.writeText(code.textContent.trim());
      button.textContent = "Copied!";
    } catch {
      const selection = window.getSelection();
      const range = document.createRange();
      range.selectNodeContents(code);
      selection.removeAllRanges();
      selection.addRange(range);
      button.textContent = "Selected for copy";
    }
    clearTimeout(reset);
    reset = setTimeout(() => { button.textContent = "Copy commands"; }, 2200);
  });
}
