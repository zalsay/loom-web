import * as THREE from 'three';

// The farm is one page of a pop-up book. Everything that stands on the page is
// registered here, lies flat on the sheet, and swings up around the hinge at its
// foot with a damped spring when the page is opened.
//
// A piece folds about the edge it tips toward: hinged at its back edge it falls
// backward, hinged at its front edge it falls forward. Either way the whole piece
// stays above the sheet, the way a real pop-up never dips through its page.

const FOLD = 1.48; // radians a piece lies away from upright
const OMEGA = 9.5; // spring frequency
const ZETA = 0.58; // damping ratio, low enough to overshoot once
const SETTLE = 1.5; // seconds a spring needs to come to rest

// Step response of an underdamped spring: 0 at t = 0, overshoots, settles on 1.
function spring(t) {
  if (t <= 0) return 0;
  const decay = Math.exp(-ZETA * OMEGA * t);
  const rate = OMEGA * Math.sqrt(1 - ZETA * ZETA);
  return 1 - decay * (Math.cos(rate * t) + ((ZETA * OMEGA) / rate) * Math.sin(rate * t));
}

// Pieces open in a wave that starts in the middle of the page and runs outward,
// with a little scatter so neighbouring cards do not rise in lockstep.
function openingDelay(x, z) {
  const hash = Math.sin(x * 12.9898 + z * 78.233) * 43758.5453;
  return 0.1 + Math.hypot(x, z + 18) / 46 + 0.16 * (hash - Math.floor(hash));
}

/**
 * Registers every foldable piece under `root`.
 *
 * Markers read from `userData`:
 *  - `fixed`: the node and everything under it stays put (the page itself)
 *  - `foldEach`: the node stays put but each child folds (backdrop stacks)
 *  - `foldDir`: 1 folds a piece forward, anything else backward
 *  - `fold`: for an instanced batch, 'fold' (default), 'pop' (grows in place) or 'skip'
 */
export function createFoldBook(root) {
  root.updateMatrixWorld(true);
  const background = { units: [], batches: [], amount: 0 };
  const regions = new Map();
  const bounds = new THREE.Box3();
  const hinge = new THREE.Vector3();
  const pivot = new THREE.Matrix4();
  const turn = new THREE.Matrix4();
  const flatten = new THREE.Matrix4();
  const shift = new THREE.Matrix4();
  let maxDelay = 0;
  let time = 0;
  let opening = false;

  function addUnit(object, track) {
    bounds.setFromObject(object);
    if (bounds.isEmpty()) return;
    const forward = object.userData.foldDir === 1;
    hinge.set(
      (bounds.min.x + bounds.max.x) / 2,
      bounds.min.y + 0.02,
      forward ? bounds.max.z : bounds.min.z,
    );
    const delay = openingDelay(hinge.x, hinge.z);
    maxDelay = Math.max(maxDelay, delay);
    track.units.push({
      object,
      base: object.matrix.clone(),
      hinge: object.parent.worldToLocal(hinge.clone()),
      groundY: object.parent.worldToLocal(
        new THREE.Vector3(hinge.x, track.groundY ?? hinge.y, hinge.z),
      ).y,
      angle: forward ? FOLD : -FOLD,
      delay,
    });
    object.matrixAutoUpdate = false;
  }

  function addBatch(mesh, mode, track) {
    const source = mesh.instanceMatrix.array.slice();
    const delays = new Float32Array(mesh.count);
    for (let i = 0; i < mesh.count; i++) {
      delays[i] = openingDelay(source[i * 16 + 12], source[i * 16 + 14]);
      maxDelay = Math.max(maxDelay, delays[i]);
    }
    track.batches.push({ mesh, source, delays, mode });
  }

  function walk(node, track) {
    if (node.userData.fixed) return;
    const isRegion = node.userData.type === 'landmark';
    if (isRegion) {
      track = { units: [], batches: [], amount: 0, motion: null };
      track.groundY = node.getWorldPosition(new THREE.Vector3()).y + 0.03;
      regions.set(node.userData.id, track);
    }
    if (node.isInstancedMesh) {
      const mode = node.userData.fold ?? 'fold';
      if (mode !== 'skip') addBatch(node, mode, track);
    } else if (node === root || node.userData.foldEach || isRegion) {
      for (const child of node.children) walk(child, track);
    } else {
      addUnit(node, track);
    }
  }
  walk(root, background);

  function openness(delay, amount) {
    const intro = opening ? spring(time - delay) : 1;
    return intro * (1 - amount);
  }

  function apply({ units, batches, amount }) {
    for (const unit of units) {
      const fold = (1 - openness(unit.delay, amount)) * unit.angle;
      if (fold === 0) {
        unit.object.matrix.copy(unit.base);
      } else {
        pivot
          .makeTranslation(
            unit.hinge.x,
            THREE.MathUtils.lerp(unit.hinge.y, unit.groundY, amount),
            unit.hinge.z,
          )
          .multiply(flatten.makeScale(1, 1 - amount * 0.94, 1))
          .multiply(turn.makeRotationX(fold))
          .multiply(shift.makeTranslation(-unit.hinge.x, -unit.hinge.y, -unit.hinge.z));
        unit.object.matrix.copy(pivot).multiply(unit.base);
      }
      unit.object.matrixWorldNeedsUpdate = true;
    }
    for (const { mesh, source, delays, mode } of batches) {
      const array = mesh.instanceMatrix.array;
      if (!opening && amount === 0) {
        array.set(source);
        mesh.instanceMatrix.needsUpdate = true;
        continue;
      }
      for (let i = 0; i < mesh.count; i++) {
        const opened = openness(delays[i], amount);
        const offset = i * 16;
        if (mode === 'pop') {
          const scale = Math.max(opened, 1e-4);
          for (let k = 0; k < 12; k++) array[offset + k] = source[offset + k] * scale;
          continue;
        }
        const angle = (opened - 1) * FOLD;
        const cos = Math.cos(angle),
          sin = Math.sin(angle);
        for (let k = 0; k < 12; k += 4) {
          const y = source[offset + k + 1],
            z = source[offset + k + 2];
          array[offset + k] = source[offset + k];
          array[offset + k + 1] = cos * y - sin * z;
          array[offset + k + 2] = sin * y + cos * z;
        }
      }
      mesh.instanceMatrix.needsUpdate = true;
    }
  }

  return {
    start() {
      time = 0;
      opening = true;
      apply(background);
      for (const track of regions.values()) apply(track);
    },
    setRegionFolded(id, folded, instant = false) {
      const track = regions.get(id);
      const to = folded ? 1 : 0;
      const from = track.amount;
      if (instant || from === to) {
        track.motion = null;
        track.amount = to;
        apply(track);
      } else {
        track.motion = { from, to, time: 0, duration: 0.55 * Math.abs(to - from) };
      }
    },
    update(dt) {
      const wasOpening = opening;
      if (opening) {
        time += dt;
        opening = time < maxDelay + SETTLE;
        apply(background);
      }
      let changed = wasOpening;
      for (const track of regions.values()) {
        const { motion } = track;
        if (motion) {
          motion.time += dt;
          const p = Math.min(1, motion.time / motion.duration);
          track.amount = THREE.MathUtils.lerp(motion.from, motion.to, p * p * (3 - 2 * p));
          if (p === 1) track.motion = null;
        }
        if (wasOpening || motion) {
          apply(track);
          changed = true;
        }
      }
      return changed;
    },
  };
}
