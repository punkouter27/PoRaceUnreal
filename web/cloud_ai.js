// Local zero-network commentary, Steward's Report, and golden-hour visual preset provider.
// Replaces unused Azure /api/* calls with instant deterministic fallbacks.

export function localCaption(ev) {
  if (!ev) return "";
  if (ev.type === "start") return "Lights out! Eight autonomous racers launch off the grid.";
  if (ev.type === "pass") return ev.text || `${ev.actor} dives past!`;
  if (ev.type === "fall") return `${ev.actor || "A racer"} goes down — stand-up recovery engaged!`;
  if (ev.type === "yellow") return "Yellow flag! Field slowed to 80% pace.";
  if (ev.type === "green") return "Green flag — back to full throttle!";
  if (ev.type === "finish") return ev.text || "Checkered flag!";
  return ev.text || "";
}

const GOLDEN_PRESET = Object.freeze({
  condition: "clear",
  wetness: 0.18,
  fogDensity: 0.004,
  sunElevation: 22,
  provider: "preset",
});

export function createCloudAi() {
  const cache = new Map();

  return {
    resetRace() {
      cache.clear();
    },
    async commentate(ev) {
      if (!ev) return null;
      const key = `${ev.type}:${ev.actor || ""}:${ev.target || ""}`;
      if (cache.has(key)) return cache.get(key);
      const out = { caption: localCaption(ev), audioBase64: null, provider: "local" };
      cache.set(key, out);
      return out;
    },
    async submitTelemetry(summary) {
      return `Steward Report: ${summary.trackName} finished in ${summary.raceTime?.toFixed(2) || "?"} s · P1 ${summary.winner || "–"} · infer ${summary.inferMs?.toFixed(2) || "?"} ms · NaN=${summary.nanInf || 0}.`;
    },
    async fetchWeather() {
      return GOLDEN_PRESET;
    },
  };
}
