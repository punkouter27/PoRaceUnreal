// Low-latency procedural Web Audio engine for PoRaceUnreal web app.
// Synthesizes: physics grain bed, footsteps, Go2 formant barks/yelps, Worm3 FM chirps,
// stadium crowd swell, countdown tones, and yellow-flag caution chimes. Zero audio asset downloads.

export function createAudioEngine() {
  let ctx = null;
  let master = null;
  let crowdGain = null;
  let grainOsc = null;
  let grainGain = null;
  let noiseBuf = null;
  let muted = true;
  let volume = 0.45;
  let lastCountdown = 0;
  let prevYellow = false;

  function ensureContext() {
    if (ctx) {
      if (ctx.state === "suspended" && !muted) ctx.resume().catch(() => {});
      return ctx;
    }
    const AC = window.AudioContext || window.webkitAudioContext;
    if (!AC) return null;
    ctx = new AC();
    master = ctx.createGain();
    master.gain.value = muted ? 0 : volume;
    master.connect(ctx.destination);

    // Pre-bake 1 s white noise buffer for crowd/footsteps/panting
    const len = ctx.sampleRate;
    noiseBuf = ctx.createBuffer(1, len, ctx.sampleRate);
    const ch = noiseBuf.getChannelData(0);
    for (let i = 0; i < len; i++) ch[i] = Math.random() * 2 - 1;

    // Continuous filtered crowd bed
    const crowdSrc = ctx.createBufferSource();
    crowdSrc.buffer = noiseBuf;
    crowdSrc.loop = true;
    const crowdFilter = ctx.createBiquadFilter();
    crowdFilter.type = "lowpass";
    crowdFilter.frequency.value = 620;
    crowdGain = ctx.createGain();
    crowdGain.gain.value = 0.03;
    crowdSrc.connect(crowdFilter).connect(crowdGain).connect(master);
    crowdSrc.start();

    // Subtle servo/stride grain bed
    grainOsc = ctx.createOscillator();
    grainOsc.type = "triangle";
    grainOsc.frequency.value = 95;
    grainGain = ctx.createGain();
    grainGain.gain.value = 0;
    grainOsc.connect(grainGain).connect(master);
    grainOsc.start();
    return ctx;
  }

  function playTone(freq, dur = 0.14, gainVal = 0.22, type = "sine", slideTo = null, pan = 0) {
    if (muted) return;
    const c = ensureContext();
    if (!c) return;
    const now = c.currentTime;
    const osc = c.createOscillator();
    const g = c.createGain();
    const panner = c.createStereoPanner ? c.createStereoPanner() : null;
    osc.type = type;
    osc.frequency.setValueAtTime(freq, now);
    if (slideTo != null) osc.frequency.exponentialRampToValueAtTime(Math.max(40, slideTo), now + dur);
    g.gain.setValueAtTime(0.001, now);
    g.gain.linearRampToValueAtTime(gainVal, now + 0.015);
    g.gain.exponentialRampToValueAtTime(0.001, now + dur);
    osc.connect(g);
    if (panner) {
      panner.pan.value = Math.max(-1, Math.min(1, pan));
      g.connect(panner).connect(master);
    } else {
      g.connect(master);
    }
    osc.start(now);
    osc.stop(now + dur + 0.02);
  }

  function playBark(pan = 0) {
    if (muted) return;
    const c = ensureContext();
    if (!c) return;
    const now = c.currentTime;
    const osc = c.createOscillator();
    const formant = c.createBiquadFilter();
    const g = c.createGain();
    osc.type = "sawtooth";
    osc.frequency.setValueAtTime(340, now);
    osc.frequency.exponentialRampToValueAtTime(175, now + 0.13);
    formant.type = "bandpass";
    formant.frequency.value = 680;
    formant.Q.value = 2.6;
    g.gain.setValueAtTime(0.001, now);
    g.gain.linearRampToValueAtTime(0.2, now + 0.012);
    g.gain.exponentialRampToValueAtTime(0.001, now + 0.14);
    const panner = c.createStereoPanner ? c.createStereoPanner() : null;
    osc.connect(formant).connect(g);
    if (panner) {
      panner.pan.value = Math.max(-1, Math.min(1, pan));
      g.connect(panner).connect(master);
    } else {
      g.connect(master);
    }
    osc.start(now);
    osc.stop(now + 0.16);
  }

  function playYelp(pan = 0) {
    playTone(760, 0.24, 0.2, "triangle", 260, pan);
  }

  function playChirp(pan = 0) {
    playTone(1180, 0.11, 0.09, "sine", 1620, pan);
  }

  function playFootstep(pan = 0) {
    if (muted || !noiseBuf) return;
    const c = ensureContext();
    if (!c) return;
    const now = c.currentTime;
    const src = c.createBufferSource();
    src.buffer = noiseBuf;
    const f = c.createBiquadFilter();
    f.type = "bandpass";
    f.frequency.value = 180 + Math.random() * 80;
    f.Q.value = 1.6;
    const g = c.createGain();
    g.gain.setValueAtTime(0.06, now);
    g.gain.exponentialRampToValueAtTime(0.001, now + 0.05);
    const panner = c.createStereoPanner ? c.createStereoPanner() : null;
    src.connect(f).connect(g);
    if (panner) {
      panner.pan.value = Math.max(-1, Math.min(1, pan));
      g.connect(panner).connect(master);
    } else {
      g.connect(master);
    }
    src.start(now);
    src.stop(now + 0.06);
  }

  let footTimer = 0;
  return {
    setMuted(nextMuted) {
      muted = Boolean(nextMuted);
      if (!muted) ensureContext();
      if (master && ctx) master.gain.setTargetAtTime(muted ? 0 : volume, ctx.currentTime, 0.04);
    },
    isMuted: () => muted,
    setVolume(v) {
      volume = Math.max(0, Math.min(1, Number(v) || 0));
      if (master && ctx && !muted) master.gain.setTargetAtTime(volume, ctx.currentTime, 0.04);
    },
    playTtsBase64(b64) {
      if (muted || !b64) return;
      const a = new Audio(`data:audio/mp3;base64,${b64}`);
      a.volume = Math.max(0.1, volume);
      a.play().catch(() => {});
    },
    updateFromSnapshot(snap, dt = 0.033) {
      if (muted || !snap) return;
      const c = ensureContext();
      if (!c) return;
      const lead = snap.standings?.[0];
      const stress = lead?.torqueStress || 0;
      const jVel = lead?.meanJointVel || 0;
      if (grainOsc && grainGain) {
        const pitch = 95 * Math.pow(2, (Math.min(1, jVel / 10) * 14) / 12);
        grainOsc.frequency.setTargetAtTime(pitch, c.currentTime, 0.05);
        grainGain.gain.setTargetAtTime(snap.phase === "Racing" ? Math.min(0.055, stress * 0.06) : 0, c.currentTime, 0.08);
      }
      if (crowdGain) {
        const targetCrowd = snap.phase === "Racing" ? (snap.yellow ? 0.14 : 0.075) : 0.025;
        crowdGain.gain.setTargetAtTime(targetCrowd, c.currentTime, 0.25);
      }
      if (snap.phase === "Countdown") {
        const cnt = Math.max(1, Math.ceil(snap.countdownLeft));
        if (cnt !== lastCountdown) {
          lastCountdown = cnt;
          playTone(520, 0.16, 0.2, "sine");
        }
      } else if (lastCountdown > 0 && snap.phase === "Racing") {
        lastCountdown = 0;
        playTone(880, 0.28, 0.24, "triangle");
        playBark(0);
      }
      if (snap.yellow && !prevYellow) {
        playTone(620, 0.25, 0.18, "sawtooth", 480);
        playChirp(0.4);
      }
      prevYellow = Boolean(snap.yellow);

      if (snap.phase === "Racing") {
        footTimer += dt;
        if (footTimer > 0.22) {
          footTimer = 0;
          playFootstep((Math.random() - 0.5) * 0.6);
        }
      }
      for (const ev of snap.events || []) {
        if (ev.type === "pass") {
          playChirp((Math.random() - 0.5) * 0.8);
          playBark((Math.random() - 0.5) * 0.5);
        } else if (ev.type === "fall") {
          playYelp((Math.random() - 0.5) * 0.6);
        } else if (ev.type === "finish") {
          playTone(1046, 0.4, 0.26, "triangle", 1318);
          playBark(0);
        }
      }
    },
  };
}
