import * as THREE from 'three';
import { farmInstances, farmLeafGeometry } from './garden-surfaces.js';

// Flowers are built one bloom at a time: a ring of cupped petals, a pollen core,
// a stem and a few leaves. The footage shows dense mounds of small white and
// magenta heads, taller scarlet and orange clusters, and single yellow daisies
// scattered through the grass, so every plant is drawn from those four parts.

// The farm ships a trimmed Three.js build without the addons bundle, so the
// petal rings are merged here instead of importing BufferGeometryUtils.
function mergeGeometries(list) {
  const positions = [],
    normals = [],
    uvs = [],
    indices = [];
  let offset = 0;
  for (const geometry of list) {
    const position = geometry.getAttribute('position');
    const normal = geometry.getAttribute('normal');
    const uv = geometry.getAttribute('uv');
    for (let i = 0; i < position.count; i++) {
      positions.push(position.getX(i), position.getY(i), position.getZ(i));
      normals.push(normal.getX(i), normal.getY(i), normal.getZ(i));
      if (uv) uvs.push(uv.getX(i), uv.getY(i));
    }
    const index = geometry.getIndex();
    if (index) for (let i = 0; i < index.count; i++) indices.push(index.getX(i) + offset);
    else for (let i = 0; i < position.count; i++) indices.push(i + offset);
    offset += position.count;
  }
  const merged = new THREE.BufferGeometry();
  merged.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  merged.setAttribute('normal', new THREE.Float32BufferAttribute(normals, 3));
  merged.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  merged.setIndex(indices);
  return merged;
}

// One petal: a rounded blade that is widest a third of the way out, narrows to
// the base and lifts toward the tip, with the side edges curled up like a spoon.
function petalGeometry({ length, width, thickness, curl, cup }) {
  const geometry = new THREE.SphereGeometry(1, 6, 4);
  const position = geometry.getAttribute('position');
  for (let i = 0; i < position.count; i++) {
    const x = position.getX(i),
      y = position.getY(i),
      z = position.getZ(i);
    const t = (y + 1) / 2;
    const profile = Math.pow(Math.max(0, 1 - Math.pow(2 * t - 1, 4)), 0.35);
    const angle = Math.atan2(z, x);
    const px = Math.cos(angle) * profile * width * 0.5;
    const py = Math.sin(angle) * profile * thickness * 0.5;
    const pz = (t - 0.5) * length + curl * (t - 0.5) * (t - 0.5) * length * 1.6;
    position.setXYZ(i, px, py + cup * thickness * profile * Math.abs(Math.cos(angle)), pz);
  }
  geometry.computeVertexNormals();
  return geometry;
}

function flowerHeadGeometry(rings) {
  const parts = [];
  for (const ring of rings) {
    const { petals, length, width, thickness, curl, cup, tilt = 0.12, phase = 0, rise = 0 } = ring;
    for (let i = 0; i < petals; i++) {
      const petal = petalGeometry({ length, width, thickness, curl, cup });
      const angle = (i / petals) * Math.PI * 2 + phase;
      petal.applyMatrix4(
        new THREE.Matrix4()
          .makeRotationY(angle)
          .multiply(new THREE.Matrix4().makeRotationX(tilt))
          .multiply(new THREE.Matrix4().makeTranslation(0, rise, 0)),
      );
      parts.push(petal);
    }
  }
  return mergeGeometries(parts);
}

let cached = null;
export function flowerGeometries() {
  if (cached) return cached;
  cached = {
    // Small round-petalled daisy used for the white mounds, magenta mats and
    // the yellow daisies in the grass.
    daisy: flowerHeadGeometry([
      {
        petals: 12,
        length: 1,
        width: 0.44,
        thickness: 0.1,
        curl: 0.14,
        cup: 0.55,
        tilt: 0.1,
      },
    ]),
    // Fuller double ring for the scarlet and orange clusters.
    zinnia: flowerHeadGeometry([
      {
        petals: 9,
        length: 0.86,
        width: 0.5,
        thickness: 0.15,
        curl: 0.2,
        cup: 0.6,
        tilt: 0.16,
      },
      {
        petals: 7,
        length: 0.58,
        width: 0.42,
        thickness: 0.16,
        curl: 0.26,
        cup: 0.7,
        tilt: 0.3,
        phase: 0.34,
        rise: 0.05,
      },
    ]),
    core: new THREE.SphereGeometry(1, 6, 4),
    stem: new THREE.CylinderGeometry(0.55, 0.8, 1, 6),
    leaf: farmLeafGeometry(),
  };
  return cached;
}

export function createFlowerBeds() {
  return {
    daisyHeads: [],
    zinniaHeads: [],
    daisyCores: [],
    zinniaCores: [],
    stems: [],
    leaves: [],
  };
}

// Adds one bloom: petals, a pollen core, an optional stem and optional leaves.
export function createFlowerPlant(beds, options) {
  const {
    kind = 'daisy',
    x,
    y,
    z,
    size = 0.05,
    color = '#fdfbf4',
    coreColor = '#efba3d',
    yaw = 0,
    tilt = 0.18,
    stem = 0,
    stemColor = '#4e7a3b',
    leafCount = 0,
    leafColor = '#4e7a3b',
    leafSize = 0.11,
    rng = Math.random,
  } = options;
  const heads = kind === 'zinnia' ? beds.zinniaHeads : beds.daisyHeads;
  const cores = kind === 'zinnia' ? beds.zinniaCores : beds.daisyCores;
  heads.push({
    position: [x, y, z],
    scale: [size, size, size],
    color,
    rotation: [tilt, yaw, tilt * 0.6],
  });
  const coreSize = size * (kind === 'zinnia' ? 0.34 : 0.26);
  cores.push({
    position: [x, y + size * 0.03, z],
    scale: [coreSize, coreSize * 0.62, coreSize],
    color: coreColor,
    rotation: [0, yaw, 0],
  });
  if (stem > 0)
    beds.stems.push({
      position: [x, y - stem * 0.5, z],
      scale: [0.019, stem, 0.019],
      color: stemColor,
      rotation: [0, yaw, 0],
    });
  for (let i = 0; i < leafCount; i++) {
    const angle = yaw + i * 2.399;
    const height = stem * (0.22 + (0.5 * i) / Math.max(1, leafCount));
    beds.leaves.push({
      position: [x + Math.cos(angle) * 0.022, y - stem + height, z + Math.sin(angle) * 0.022],
      scale: [leafSize, leafSize, leafSize],
      color: leafColor,
      rotation: [-0.85 - rng() * 0.45, angle, 0],
    });
  }
}

// Turns the collected blooms into instanced meshes. World coordinates are
// converted into the parent group's local frame.
export function batchFlowers(parent, beds, materials, origin = [0, 0, 0], prefix = '花') {
  const geo = flowerGeometries();
  const shift = (transforms) =>
    transforms.map((transform) => ({
      ...transform,
      position: [
        transform.position[0] - origin[0],
        transform.position[1] - origin[1],
        transform.position[2] - origin[2],
      ],
    }));
  const batch = (name, geometry, material, transforms, shadows = false) => {
    if (!transforms.length) return null;
    const mesh = farmInstances(parent, name, geometry, material, transforms);
    mesh.castShadow = shadows;
    mesh.receiveShadow = false;
    // a bloom grows out of the page rather than swinging up on a hinge
    mesh.userData.fold = 'pop';
    return mesh;
  };
  batch(`${prefix}花瓣`, geo.daisy, materials.petals, shift(beds.daisyHeads), true);
  batch(`${prefix}花心`, geo.core, materials.cores, shift(beds.daisyCores));
  batch(`${prefix}重瓣花瓣`, geo.zinnia, materials.petals, shift(beds.zinniaHeads), true);
  batch(`${prefix}重瓣花心`, geo.core, materials.cores, shift(beds.zinniaCores));
  batch(`${prefix}花茎`, geo.stem, materials.leafy, shift(beds.stems));
  batch(`${prefix}花叶`, geo.leaf, materials.leafy, shift(beds.leaves));
  return beds;
}

// The flower garden from the reference clip: a rustic rail fence in front, then
// a grass fringe of yellow daisies, scarlet and orange clusters, a broad
// magenta mat, a row of white mounds and the green corrugated shed behind.
export function createFlowerGarden(options) {
  const {
    parent,
    materials,
    origin = [0, 0, 0],
    terrainY = () => 0,
    rng = Math.random,
    between = (a, b) => a + (b - a) * rng(),
    pick = (list) => list[Math.floor(rng() * list.length)],
  } = options;
  const beds = createFlowerBeds();
  const white = ['#fdfbf4', '#f7f2e4', '#eee6d4', '#fffdf8'];
  const magenta = ['#d9709f', '#e58bb4', '#c85f96', '#efa6c4', '#d97fae'];
  const scarlet = ['#e2463c', '#ef6a4a', '#d94436', '#f2795c'];
  const pink = ['#ef6f97', '#f58bab', '#e05a8c', '#f7a3bd'];
  const orange = ['#f2893a', '#ef9a33', '#f5a742', '#e8842c'];
  const yellow = ['#f6cf3a', '#ffe066', '#f0b62a'];
  const foliage = ['#4d7a3a', '#5c8a43', '#436d33', '#6b9a52', '#3f6b34'];
  const leafAt = (x, y, z, size, angle, lift) => {
    beds.leaves.push({
      position: [x, y, z],
      scale: [size, size, size],
      color: pick(foliage),
      rotation: [lift, angle, 0],
    });
  };

  // A mound of white heads, as on the rounded shrubs in the footage.
  const whiteMound = (cx, cz, radius, height, count) => {
    for (let i = 0; i < count; i++) {
      const angle = rng() * Math.PI * 2;
      const r = radius * Math.sqrt(rng());
      const x = cx + Math.cos(angle) * r;
      const z = cz + Math.sin(angle) * r;
      const dome = height * (1 - (r / radius) ** 2) ** 0.6;
      leafAt(x, terrainY(x, z) + dome * 0.6, z, between(0.055, 0.095), angle, -0.5 - rng() * 0.8);
      createFlowerPlant(beds, {
        kind: 'daisy',
        x,
        y: terrainY(x, z) + dome + between(0.01, 0.05),
        z,
        size: between(0.055, 0.075),
        color: pick(white),
        coreColor: '#e8c552',
        yaw: rng() * 6.28,
        tilt: between(-0.3, 0.45),
      });
    }
    for (let i = 0; i < count * 1.6; i++) {
      const angle = rng() * Math.PI * 2;
      const r = radius * Math.sqrt(rng());
      const x = cx + Math.cos(angle) * r;
      const z = cz + Math.sin(angle) * r;
      const dome = height * (1 - (r / radius) ** 2) ** 0.6;
      leafAt(x, terrainY(x, z) + dome * 0.45, z, between(0.06, 0.11), angle, -0.3 - rng() * 0.9);
    }
  };

  // A low mat of small magenta heads, the broad band in the middle of the bed.
  const magentaMat = (cx, cz, rx, rz, count) => {
    for (let i = 0; i < count; i++) {
      const angle = rng() * Math.PI * 2;
      const r = Math.sqrt(rng());
      const x = cx + Math.cos(angle) * rx * r;
      const z = cz + Math.sin(angle) * rz * r;
      const y = terrainY(x, z);
      leafAt(x, y + 0.03, z, between(0.055, 0.1), angle, -0.2 - rng() * 0.7);
      leafAt(
        x + Math.cos(angle + 1.6) * 0.06,
        y + 0.05,
        z + Math.sin(angle + 1.6) * 0.06,
        between(0.05, 0.095),
        angle + 1.6,
        -0.2 - rng() * 0.7,
      );
      createFlowerPlant(beds, {
        kind: 'daisy',
        x,
        y: y + between(0.09, 0.19),
        z,
        size: between(0.05, 0.065),
        color: pick(magenta),
        coreColor: '#f0cf52',
        yaw: rng() * 6.28,
        tilt: between(-0.2, 0.5),
        stem: between(0.05, 0.12),
        stemColor: pick(foliage),
      });
    }
  };

  // A taller cluster of scarlet or orange heads carried on its own stems.
  const cluster = (cx, cz, colors, kind, size, height, count) => {
    for (let i = 0; i < count; i++) {
      const angle = rng() * Math.PI * 2;
      const r = between(0.03, 0.17);
      const x = cx + Math.cos(angle) * r;
      const z = cz + Math.sin(angle) * r;
      const y = terrainY(x, z);
      const stem = height * between(0.7, 1.1);
      createFlowerPlant(beds, {
        kind,
        x,
        y: y + stem,
        z,
        size: size * between(0.82, 1.12),
        color: pick(colors),
        coreColor: '#e0a92f',
        yaw: rng() * 6.28,
        tilt: between(-0.05, 0.3),
        stem,
        stemColor: pick(foliage),
        leafCount: 5,
        leafColor: pick(foliage),
        leafSize: between(0.05, 0.085),
        rng,
      });
    }
    for (let i = 0; i < count * 1.5; i++) {
      const angle = rng() * Math.PI * 2;
      const r = between(0.05, 0.24);
      const x = cx + Math.cos(angle) * r;
      const z = cz + Math.sin(angle) * r;
      leafAt(
        x,
        terrainY(x, z) + between(0.04, 0.12),
        z,
        between(0.07, 0.12),
        angle,
        -0.3 - rng() * 0.8,
      );
    }
  };

  // Single daisies standing in the lawn, as along the fence in the footage.
  const daisy = (x, z) => {
    const y = terrainY(x, z);
    const stem = between(0.11, 0.24);
    createFlowerPlant(beds, {
      kind: 'daisy',
      x,
      y: y + stem,
      z,
      size: between(0.032, 0.046),
      color: pick(yellow),
      coreColor: '#c98f22',
      yaw: rng() * 6.28,
      tilt: between(-0.18, 0.32),
      stem,
      stemColor: pick(foliage),
      leafCount: 2,
      leafColor: pick(foliage),
      leafSize: between(0.045, 0.075),
      rng,
    });
  };

  for (let i = 0; i < 9; i++) whiteMound(17.7 + i * 1.16, 10.4 + (i % 2) * 0.42, 0.62, 0.38, 52);
  for (let i = 0; i < 7; i++) magentaMat(18.1 + i * 1.5, 12.4 + (i % 3) * 0.28, 0.92, 0.52, 44);
  for (let i = 0; i < 8; i++) magentaMat(18.2 + i * 1.32, 8.15 + (i % 2) * 0.5, 0.8, 0.5, 38);
  for (let i = 0; i < 10; i++) magentaMat(18.4 + i * 1.06, 6.55 + (i % 3) * 0.2, 0.62, 0.4, 28);
  for (let i = 0; i < 28; i++)
    cluster(17.4 + i * 0.37, 5.15 + (i % 4) * 0.22, scarlet, 'zinnia', 0.074, 0.4, 6);
  for (let i = 0; i < 20; i++)
    cluster(17.7 + i * 0.46, 4.35 + (i % 3) * 0.18, orange, 'zinnia', 0.064, 0.34, 5);
  for (let i = 0; i < 22; i++)
    cluster(17.5 + i * 0.42, 3.55 + (i % 3) * 0.16, pink, 'zinnia', 0.058, 0.3, 4);
  for (let i = 0; i < 130; i++) {
    const x = between(16.9, 26.6);
    const z = between(2.7, 4.05);
    daisy(x, z);
  }
  for (let i = 0; i < 50; i++) {
    const x = between(16.6, 27);
    const z = between(13.1, 13.9);
    daisy(x, z);
  }

  batchFlowers(parent, beds, materials, origin, '花田');
  return {
    daisyHeads: beds.daisyHeads.length,
    zinniaHeads: beds.zinniaHeads.length,
    stems: beds.stems.length,
    leaves: beds.leaves.length,
  };
}
