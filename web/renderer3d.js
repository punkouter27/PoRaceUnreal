// WebGL2 Three.js 3D stadium renderer for PoRaceUnreal with custom GLSL wet-track puddle ripple shader,
// GLB stadium asset loading, instanced dust/smoke particles, torque-stress glowing markers,
// 1.5 s tactical intent ribbons, and animated gantry countdown lamps. Falls back gracefully to 2D Canvas.
// Requires the "three" / "three/addons/" importmap in index.html.

const PUDDLE_VERT = /* glsl */ `
  varying vec2 vUv;
  varying vec3 vWorldPos;
  void main() {
    vUv = uv;
    vec4 wp = modelMatrix * vec4(position, 1.0);
    vWorldPos = wp.xyz;
    gl_Position = projectionMatrix * viewMatrix * wp;
  }
`;

const PUDDLE_FRAG = /* glsl */ `
  uniform float uTime;
  uniform float uWetness;
  uniform vec3 uRipplePos;
  uniform float uRippleAge;
  varying vec2 vUv;
  varying vec3 vWorldPos;

  void main() {
    float wave1 = sin(vWorldPos.x * 3.1 + uTime * 2.2) * cos(vWorldPos.z * 2.8 - uTime * 1.6);
    float d = distance(vWorldPos.xz, uRipplePos.xz);
    float ring = sin(d * 14.0 - uRippleAge * 18.0) * exp(-d * 0.9) * exp(-uRippleAge * 2.5);
    float puddleMask = smoothstep(0.15, 0.72, 0.5 + 0.5 * sin(vWorldPos.x * 0.35) * cos(vWorldPos.z * 0.45));
    float spec = clamp(uWetness * puddleMask * (0.28 + 0.25 * wave1 + 0.55 * abs(ring)), 0.0, 0.75);
    vec3 col = mix(vec3(0.12, 0.19, 0.28), vec3(0.55, 0.82, 1.0), clamp(abs(ring) * 1.4, 0.0, 1.0));
    gl_FragColor = vec4(col, spec * 0.58);
  }
`;

export async function createRenderer3D(canvas, track) {
  let THREE = null;
  let GLTFLoader = null;
  try {
    THREE = await import("three");
    const gltfMod = await import("three/addons/loaders/GLTFLoader.js");
    GLTFLoader = gltfMod.GLTFLoader;
  } catch (err) {
    console.warn("[renderer3d] failed to load Three.js/GLTFLoader; falling back to 2D Canvas:", err);
    return null;
  }

  let renderer = null;
  try {
    renderer = new THREE.WebGLRenderer({ canvas, antialias: true, powerPreference: "high-performance" });
  } catch (err) {
    console.warn("[renderer3d] WebGL2 context unavailable; falling back to 2D Canvas:", err);
    return null;
  }
  renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
  renderer.shadowMap.enabled = true;
  renderer.toneMapping = THREE.ACESFilmicToneMapping;
  renderer.toneMappingExposure = 1.15;

  const scene = new THREE.Scene();
  scene.background = new THREE.Color(0x1f3149);
  scene.fog = new THREE.FogExp2(0x3a4d63, 0.007);

  const camera = new THREE.PerspectiveCamera(58, 16 / 9, 0.1, 220);
  camera.position.set(-5, 3.2, 4.5);

  const hemi = new THREE.HemisphereLight(0xffebd2, 0x263820, 1.05);
  scene.add(hemi);
  const sun = new THREE.DirectionalLight(0xffe0b2, 2.75);
  sun.position.set(16, 22, 12);
  sun.castShadow = true;
  scene.add(sun);

  // Convert MuJoCo (x, y, z-up) -> Three.js (x, z, -y)
  const to3 = (x, y, z = 0) => new THREE.Vector3(x, z, -y);

  // Turf ground plane
  const turf = new THREE.Mesh(
    new THREE.PlaneGeometry(180, 180),
    new THREE.MeshStandardMaterial({ color: 0x1e4620, roughness: 0.92, metalness: 0.0 }),
  );
  turf.rotation.x = -Math.PI * 0.5;
  turf.position.y = -0.04;
  turf.receiveShadow = true;
  scene.add(turf);

  // Mondo track surface + custom GLSL wet puddle overlay
  const pts = track.centerline.map((p) => [Number(p.x), Number(p.y)]);
  const nSeg = track.closed ? pts.length : pts.length - 1;
  const hw = track.halfWidth + 0.15;
  const trackMat = new THREE.MeshStandardMaterial({ color: 0x94483c, roughness: 0.65, metalness: 0.04 });
  const puddleUniforms = {
    uTime: { value: 0 },
    uWetness: { value: 0.32 },
    uRipplePos: { value: new THREE.Vector3(0, 0, 0) },
    uRippleAge: { value: 10 },
  };
  const puddleMat = new THREE.ShaderMaterial({
    vertexShader: PUDDLE_VERT,
    fragmentShader: PUDDLE_FRAG,
    uniforms: puddleUniforms,
    transparent: true,
    depthWrite: false,
  });

  for (let i = 0; i < nSeg; i++) {
    const a = pts[i];
    const b = pts[(i + 1) % pts.length];
    const dx = b[0] - a[0];
    const dy = b[1] - a[1];
    const ln = Math.hypot(dx, dy) || 1;
    const ext = !track.closed && (i === 0 || i === nSeg - 1) ? 8.0 : 0.0;
    const segMesh = new THREE.Mesh(new THREE.BoxGeometry(ln + ext, 0.02, hw * 2), trackMat);
    segMesh.position.copy(to3((a[0] + b[0]) * 0.5, (a[1] + b[1]) * 0.5, -0.01));
    segMesh.rotation.y = Math.atan2(dy, dx);
    segMesh.receiveShadow = true;
    scene.add(segMesh);

    const puddle = new THREE.Mesh(new THREE.PlaneGeometry(ln + ext, hw * 2), puddleMat);
    puddle.rotation.x = -Math.PI * 0.5;
    puddle.rotation.z = Math.atan2(dy, dx);
    puddle.position.copy(to3((a[0] + b[0]) * 0.5, (a[1] + b[1]) * 0.5, 0.008));
    scene.add(puddle);
  }

  // Load headless Blender 5.3 stadium GLBs asynchronously (zero crash if missing)
  const loader = new GLTFLoader();
  const loadGlb = (url) =>
    new Promise((resolve) => {
      loader.load(url, (g) => resolve(g.scene), undefined, () => resolve(null));
    });
  const [gantry, standGlass, trophy, tower, scoreboard, barrierGlass, wormHero] = await Promise.all([
    loadGlb("stadium/gantry_start.glb"),
    loadGlb("stadium/glass_canopy_grandstand.glb"),
    loadGlb("stadium/trophy_glass.glb"),
    loadGlb("stadium/floodlight_tower.glb"),
    loadGlb("stadium/scoreboard_tower.glb"),
    loadGlb("stadium/barrier_glass_led.glb"),
    loadGlb("stadium/audience_worm3_hero.glb"),
  ]);

  const g0 = pts[0];
  const g1 = pts[1 % pts.length];
  const startYaw = Math.atan2(g1[1] - g0[1], g1[0] - g0[0]);
  const countdownRedMats = [];
  const countdownGreenMats = [];
  if (gantry) {
    gantry.traverse((obj) => {
      if (!obj.isMesh || !obj.material) return;
      const mats = Array.isArray(obj.material) ? obj.material : [obj.material];
      for (const m of mats) {
        if (m.name?.includes("CountdownRed")) countdownRedMats.push(m);
        if (m.name?.includes("CountdownGreen")) countdownGreenMats.push(m);
      }
    });
    gantry.position.copy(to3(g0[0], g0[1], 0));
    gantry.rotation.y = startYaw;
    scene.add(gantry);
  }
  const wormPool = [];
  const wormFallbackGeo = new THREE.CapsuleGeometry(0.06, 0.14, 4, 8);
  const wormFallbackMat = new THREE.MeshStandardMaterial({ color: 0x10b981, emissive: 0x064e3b, roughness: 0.35 });
  if (trophy) {
    trophy.position.copy(to3(g0[0] + 1.5, g0[1] + hw + 2.2, 0));
    scene.add(trophy);
  }
  if (scoreboard) {
    scoreboard.position.copy(to3(g0[0] + 14, g0[1] + hw + 3.6, 0));
    scoreboard.rotation.y = startYaw;
    scene.add(scoreboard);
  }
  if (standGlass) {
    for (const sx of [6, 16, 26]) {
      const clone = standGlass.clone();
      clone.position.copy(to3(g0[0] + sx, g0[1] + hw + 3.2, 0));
      scene.add(clone);
    }
  }
  if (barrierGlass) {
    for (const bx of [4, 10, 16, 22]) {
      const clone = barrierGlass.clone();
      clone.position.copy(to3(g0[0] + bx, g0[1] - (hw + 1.6), 0));
      clone.rotation.y = Math.PI;
      scene.add(clone);
    }
  }
  if (tower) {
    for (const [tx, ty] of [[2, -(hw + 4.2)], [18, -(hw + 4.2)], [30, hw + 4.2]]) {
      const clone = tower.clone();
      clone.position.copy(to3(g0[0] + tx, g0[1] + ty, 0));
      scene.add(clone);
    }
  }

  // Dynamic racer stick-mesh pool + torque-stress halo rings + 1.5 s intent ribbon quad-strips (WebGL2-safe width)
  const limbGeo = new THREE.CylinderGeometry(0.032, 0.032, 1, 8);
  const haloGeo = new THREE.TorusGeometry(0.28, 0.035, 8, 16);
  const racerGroups = [];
  const ribbonLines = [];
  const RIBBON_STEPS = 8;
  const RIBBON_HALF_W = 0.09;
  const ribbonIndices = [];
  for (let k = 0; k < RIBBON_STEPS - 1; k++) {
    const i0 = k * 2;
    ribbonIndices.push(i0, i0 + 2, i0 + 1, i0 + 1, i0 + 2, i0 + 3);
  }

  for (let i = 0; i < 8; i++) {
    const grp = new THREE.Group();
    const mat = new THREE.MeshStandardMaterial({ color: 0x38bdf8, roughness: 0.35, metalness: 0.25 });
    const haloMat = new THREE.MeshBasicMaterial({ color: 0xfbbf24, transparent: true, opacity: 0 });
    const halo = new THREE.Mesh(haloGeo, haloMat);
    halo.rotation.x = Math.PI * 0.5;
    grp.add(halo);
    grp.userData = { mat, halo, haloMat, limbs: [] };
    scene.add(grp);
    racerGroups.push(grp);

    const ribGeo = new THREE.BufferGeometry();
    ribGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(RIBBON_STEPS * 2 * 3), 3));
    ribGeo.setIndex(ribbonIndices);
    const ribMat = new THREE.MeshBasicMaterial({
      color: 0x22d3ee,
      transparent: true,
      opacity: 0.78,
      side: THREE.DoubleSide,
      depthWrite: false,
    });
    const ribMesh = new THREE.Mesh(ribGeo, ribMat);
    scene.add(ribMesh);
    ribbonLines.push({ line: ribMesh, lineGeo: ribGeo, lineMat: ribMat });
  }

  // Instanced dust / spark particles
  const maxDust = 48;
  const dustMesh = new THREE.InstancedMesh(
    new THREE.SphereGeometry(0.08, 6, 6),
    new THREE.MeshBasicMaterial({ color: 0xe2e8f0, transparent: true, opacity: 0.4 }),
    maxDust,
  );
  scene.add(dustMesh);
  const dustState = Array.from({ length: maxDust }, () => ({ active: false, pos: new THREE.Vector3(), vel: new THREE.Vector3(), life: 0 }));
  const dummy = new THREE.Object3D();
  let dustCursor = 0;

  const vA = new THREE.Vector3();
  const vB = new THREE.Vector3();
  const vMid = new THREE.Vector3();
  const vDir = new THREE.Vector3();
  const upVec = new THREE.Vector3(0, 1, 0);
  let lastRippleAt = -10;
  let simTime = 0;

  return {
    resize(w, h) {
      renderer.setSize(w, h, false);
      camera.aspect = Math.max(0.2, w / Math.max(1, h));
      camera.updateProjectionMatrix();
    },
    setWeather(w) {
      if (!w) return;
      puddleUniforms.uWetness.value = w.wetness ?? 0.2;
      scene.fog.density = Math.max(0.003, (w.fogDensity ?? 0.004) * 1.8);
      if (w.condition === "rain") {
        scene.background.setHex(0x16202b);
        sun.intensity = 1.1;
      } else if (w.condition === "overcast") {
        scene.background.setHex(0x283546);
        sun.intensity = 1.5;
      } else {
        scene.background.setHex(0x132032);
        sun.intensity = 2.4;
      }
    },
    render(snap, { cameraMode = "auto", orbitYaw = -Math.PI * 0.5, showRibbons = true, showXRay = true, dt = 0.016 } = {}) {
      simTime += dt;
      puddleUniforms.uTime.value = simTime;
      puddleUniforms.uRippleAge.value = simTime - lastRippleAt;

      if (!snap || !snap.standings?.length) {
        renderer.render(scene, camera);
        return;
      }

      // Animate gantry countdown lamps (Red during Countdown -> Green on GO!)
      const isRacing = snap.phase === "Racing";
      for (const m of countdownRedMats) {
        if (m.emissiveIntensity !== undefined) m.emissiveIntensity = isRacing ? 0.1 : 4.5;
      }
      for (const m of countdownGreenMats) {
        if (m.emissiveIntensity !== undefined) m.emissiveIntensity = isRacing ? 6.0 : 0.15;
      }

      // Render sideline Audience Worm3 spectators using hero Blender mesh (fallback capsule)
      const worms = snap.wormBodies || [];
      while (wormPool.length < worms.length) {
        const wObj = wormHero ? wormHero.clone() : new THREE.Mesh(wormFallbackGeo, wormFallbackMat);
        if (wormHero) wObj.scale.set(0.24, 0.24, 0.24);
        scene.add(wObj);
        wormPool.push(wObj);
      }
      for (let wi = 0; wi < wormPool.length; wi++) {
        const wObj = wormPool[wi];
        if (wi >= worms.length) {
          wObj.visible = false;
          continue;
        }
        wObj.visible = true;
        const wr = worms[wi].root;
        wObj.position.copy(to3(wr[0], wr[1], wr[2]));
        wObj.rotation.y = Math.sin(simTime * 2.5 + wi) * 0.25;
      }

      const bySlot = new Map(snap.standings.map((s) => [s.slot, s]));
      for (let i = 0; i < (snap.racerBodies || []).length && i < 8; i++) {
        const rb = snap.racerBodies[i];
        const info = bySlot.get(i);
        const grp = racerGroups[i];
        if (info?.color) {
          grp.userData.mat.color.setRGB(info.color[0], info.color[1], info.color[2]);
        }
        const stress = info?.torqueStress || 0;
        if (showXRay && (stress > 0.65 || info?.recovering)) {
          grp.userData.haloMat.opacity = Math.min(0.95, 0.35 + stress * 0.6);
          grp.userData.haloMat.color.setHex(info?.recovering ? 0xfbbf24 : stress > 0.85 ? 0xef4444 : 0xf59e0b);
          grp.userData.halo.position.copy(to3(rb.root[0], rb.root[1], rb.root[2] + 0.06));
        } else {
          grp.userData.haloMat.opacity = 0;
        }

        const limbs = grp.userData.limbs;
        while (limbs.length < rb.segs.length) {
          const m = new THREE.Mesh(limbGeo, grp.userData.mat);
          m.castShadow = true;
          grp.add(m);
          limbs.push(m);
        }
        for (let s = 0; s < limbs.length; s++) {
          const mesh = limbs[s];
          if (s >= rb.segs.length) {
            mesh.visible = false;
            continue;
          }
          const seg = rb.segs[s];
          vA.set(seg[0], seg[2], -seg[1]);
          vB.set(seg[3], seg[5], -seg[4]);
          vDir.subVectors(vB, vA);
          const len = vDir.length();
          if (len < 1e-4) {
            mesh.visible = false;
            continue;
          }
          mesh.visible = true;
          vMid.addVectors(vA, vB).multiplyScalar(0.5);
          mesh.position.copy(vMid);
          mesh.scale.set(1, len, 1);
          mesh.quaternion.setFromUnitVectors(upVec, vDir.normalize());
        }

        // Update 1.5 s tactical intent ribbon quad-strip (clearly visible on Windows D3D11 WebGL2)
        const rib = ribbonLines[i];
        rib.line.visible = Boolean(showRibbons && snap.phase === "Racing" && info && info.finishTime < 0);
        if (rib.line.visible) {
          const posAttr = rib.lineGeo.attributes.position;
          let rx = rb.root[0];
          let ry = rb.root[1];
          let yaw = info.yaw || 0;
          const vx = Math.max(0.25, info.cmd?.[0] || 0);
          const vy = info.cmd?.[1] || 0;
          const wz = info.cmd?.[2] || 0;
          for (let k = 0; k < RIBBON_STEPS; k++) {
            const c = Math.cos(yaw);
            const s = Math.sin(yaw);
            const lx = -s * RIBBON_HALF_W * (1 - 0.5 * (k / (RIBBON_STEPS - 1)));
            const ly = c * RIBBON_HALF_W * (1 - 0.5 * (k / (RIBBON_STEPS - 1)));
            posAttr.setXYZ(k * 2, rx - lx, 0.04, -(ry - ly));
            posAttr.setXYZ(k * 2 + 1, rx + lx, 0.04, -(ry + ly));
            rx += (c * vx - s * vy) * 0.21;
            ry += (s * vx + c * vy) * 0.21;
            yaw += wz * 0.21;
          }
          posAttr.needsUpdate = true;
          rib.lineMat.color.setHex(
            info.intent?.includes("PASS") || info.intent?.includes("AVOID")
              ? 0xfbbf24
              : info.intent?.includes("BLOCK")
                ? 0xe879f9
                : 0x22d3ee,
          );
        }

        // Inject puddle ripple & dust from leader
        if (i === 0 && snap.phase === "Racing" && Math.random() < 0.25) {
          puddleUniforms.uRipplePos.value.copy(to3(rb.root[0], rb.root[1], 0));
          lastRippleAt = simTime;
          const d = dustState[dustCursor];
          dustCursor = (dustCursor + 1) % maxDust;
          d.active = true;
          d.pos.copy(to3(rb.root[0], rb.root[1], 0.08));
          d.vel.set((Math.random() - 0.5) * 0.8, 0.45, (Math.random() - 0.5) * 0.8);
          d.life = 0.55;
        }
      }

      for (let i = 0; i < maxDust; i++) {
        const d = dustState[i];
        if (!d.active) {
          dummy.scale.set(0, 0, 0);
        } else {
          d.life -= dt;
          if (d.life <= 0) d.active = false;
          d.pos.addScaledVector(d.vel, dt);
          const sc = Math.max(0, d.life * 2.1);
          dummy.position.copy(d.pos);
          dummy.scale.set(sc, sc, sc);
        }
        dummy.updateMatrix();
        dustMesh.setMatrixAt(i, dummy.matrix);
      }
      dustMesh.instanceMatrix.needsUpdate = true;

      // Smooth camera tracking with hero 3/4 establishing shot during Countdown (shows gantry, trophy, stands, barriers)
      const lead = snap.standings[0].root;
      const target =
        snap.phase === "Countdown"
          ? to3(g0[0] - 0.8, g0[1] + 0.4, 1.1)
          : to3(lead[0] + 2.2, lead[1], 0.55);
      if (cameraMode === "overview") {
        camera.position.lerp(to3(lead[0] - 4, lead[1], 14), 0.06);
      } else if (cameraMode === "orbit") {
        camera.position.lerp(to3(lead[0] + Math.cos(orbitYaw) * 7.5, lead[1] + Math.sin(orbitYaw) * 7.5, 3.6), 0.08);
      } else if (cameraMode === "follow") {
        camera.position.lerp(to3(lead[0] - 4.2, lead[1] - 0.8, 2.2), 0.09);
      } else if (snap.phase === "Countdown") {
        camera.position.lerp(to3(g0[0] - 8.2, g0[1] - 4.8, 3.3), 0.08);
      } else {
        camera.position.lerp(to3(lead[0] - 6.0, lead[1] - 3.6, 2.5), 0.08);
      }
      camera.lookAt(target);
      renderer.render(scene, camera);
    },
    dispose() {
      renderer?.dispose();
    },
  };
}
