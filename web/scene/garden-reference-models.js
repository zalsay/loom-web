import * as THREE from 'three';
import { farmInstances, farmLeafGeometry, farmSurface } from './garden-surfaces.js';
import { paperMaterial } from './paper.js';

// Model coordinates are local: +Z faces the viewer and y=0 is the footing.
// Timecodes point to the first half of gardon.mp4. Unidentified objects use descriptive names.
export const REFERENCE_MODEL_LABELS = {
  entranceGate: ['绿网门（含斜撑）', '00:00'],
  boulder: ['路边圆石', '00:00'],
  palm: ['羽叶棕榈', '00:01'],
  banana: ['蕉叶植株', '00:02'],
  broadleaf: ['心形大叶', '00:03'],
  railFence: ['三横档木篱笆', '00:08'],
  entranceCabin: ['淡绿坡顶屋', '00:10'],
  yellowFlowers: ['黄花丛', '00:15'],
  bareTree: ['浅色细枝树', '00:18'],
  shrub: ['深色灌木', '00:19'],
  plankBench: ['浅板长凳', '00:23'],
  strawHat: ['宽檐帽', '00:23'],
  poleTripod: ['束顶三杆木架', '00:27'],
  shadeSail: ['柔垂白布棚', '00:30'],
  longTable: ['木面长桌', '00:30'],
  foldingChair: ['斜背折椅', '00:30'],
  foldedCloth: ['搭在椅背上的布', '00:30'],
  crossStand: ['交叉脚长台架', '00:33'],
  metalTrough: ['细腿金属槽台', '00:39'],
  floweringTree: ['粉白花大树', '00:42'],
  trianglePanel: ['三角木架和彩色挂片', '00:42'],
  topPanelPole: ['细杆和顶部小板', '00:42'],
  blueBoard: ['斜放蓝板', '00:45'],
  forkMarker: ['系亮色带的叉枝木杆', '00:46'],
  petHut: ['深坡顶小木棚', '00:50'],
  greenBench: ['绿脚长凳', '00:52'],
  animalCutout: ['白色动物剪影', '00:53'],
  paleHutch: ['浅坡顶小棚', '00:54'],
  signboard: ['围栏手绘牌', '00:56'],
  petGate: ['尖头木条矮门', '00:59'],
  signCluster: ['彩色箭头牌柱', '00:59'],
  trayRack: ['斜面木槽架', '01:04'],
  backboard: ['竖立木板', '01:04'],
  redItem: ['红色小物（轮廓示意）', '01:04'],
  ropeBeam: ['带吊绳的横梁', '01:07'],
  brickRing: ['低矮圆砖圈', '01:09'],
  timberScreen: ['竖木栅', '01:09'],
  whiteTent: ['远处白顶开放棚', '01:09'],
  coveredObject: ['低伏浅色覆盖物', '01:09'],
  peakedCanopy: ['带斜撑的坡顶篷', '01:11'],
};

const mesh = (group, geo, mat, at, scale) => {
  const object = new THREE.Mesh(geo, mat);
  object.position.set(...at);
  if (scale) object.scale.set(...scale);
  object.castShadow = object.receiveShadow = true;
  group.add(object);
  return object;
};

function curvedSkin(rows, cols, point) {
  const geo = new THREE.PlaneGeometry(1, 1, cols, rows);
  const p = geo.getAttribute('position');
  for (let v = 0; v <= rows; v++)
    for (let u = 0; u <= cols; u++) p.setXYZ(v * (cols + 1) + u, ...point(u / cols, v / rows));
  geo.computeVertexNormals();
  return geo;
}

// Welded green mesh, as on the entrance fence panels in the footage.
function meshPanelTexture() {
  if (typeof document === 'undefined') return null;
  const canvas = document.createElement('canvas');
  canvas.width = 256;
  canvas.height = 256;
  const ctx = canvas.getContext('2d');
  if (!ctx) return null;
  ctx.clearRect(0, 0, 256, 256);
  ctx.strokeStyle = '#4e7d52';
  ctx.lineWidth = 8;
  for (let i = 0; i <= 8; i++) {
    const p = (i * 256) / 8;
    ctx.beginPath();
    ctx.moveTo(p, 0);
    ctx.lineTo(p, 256);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(0, p);
    ctx.lineTo(256, p);
    ctx.stroke();
  }
  ctx.strokeStyle = '#3d6743';
  ctx.lineWidth = 14;
  ctx.strokeRect(7, 7, 242, 242);
  const texture = new THREE.CanvasTexture(canvas);
  texture.colorSpace = THREE.SRGBColorSpace;
  texture.wrapS = texture.wrapT = THREE.RepeatWrapping;
  texture.repeat.set(6, 4);
  return texture;
}

function labelTexture(text, ink, art, paper) {
  if (typeof document === 'undefined') return null;
  const canvas = document.createElement('canvas');
  canvas.width = 512;
  canvas.height = art ? 250 : 140;
  const ctx = canvas.getContext('2d');
  if (!ctx) return null;
  ctx.fillStyle = paper;
  ctx.fillRect(0, 0, canvas.width, canvas.height);
  ctx.fillStyle = '#b9ac943a';
  for (let i = 0; i < 150; i++) ctx.fillRect((i * 73) % 512, (i * 47) % canvas.height, 14, 2);
  // Rough hand-painted border around the plank.
  ctx.strokeStyle = '#9b856055';
  ctx.lineWidth = 7;
  ctx.lineJoin = 'round';
  ctx.beginPath();
  for (let x = 12; x <= 500; x += 26) ctx.lineTo(x, 10 + ((x * 13) % 11));
  for (let y = 10; y <= canvas.height - 10; y += 26) ctx.lineTo(500 - ((y * 17) % 11), y);
  ctx.stroke();
  if (art) {
    ctx.fillStyle = '#c47565';
    ctx.beginPath();
    ctx.ellipse(82, 105, 46, 51, -0.25, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#8e9d64';
    ctx.beginPath();
    ctx.ellipse(111, 133, 31, 50, -0.58, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#414e38';
    ctx.beginPath();
    ctx.arc(119, 105, 3.5, 0, Math.PI * 2);
    ctx.fill();
  }
  // Paint splatters keep the board from looking printed.
  for (let i = 0; i < 26; i++) {
    ctx.fillStyle = i % 3 === 0 ? `${ink}55` : '#8b7a5c33';
    const r = 1.5 + ((i * 7) % 5);
    ctx.beginPath();
    ctx.ellipse((i * 97) % 512, (i * 61) % canvas.height, r, r * 0.7, i, 0, Math.PI * 2);
    ctx.fill();
  }
  // Every letter is placed by hand: its own angle, baseline and slant.
  ctx.fillStyle = ink;
  ctx.textBaseline = 'middle';
  ctx.textAlign = 'center';
  ctx.font = `bold ${art ? 44 : 56}px "Comic Sans MS", "Segoe Print", "Bradley Hand", cursive`;
  const letters = [...text];
  const span = art ? 330 : 478;
  const step = span / Math.max(letters.length, 1);
  const originX = art ? 324 : 256;
  letters.forEach((letter, i) => {
    const x = originX + (i - (letters.length - 1) / 2) * step;
    const y = canvas.height * 0.53 + (((i * 37) % 9) - 4);
    ctx.save();
    ctx.translate(x, y);
    ctx.rotate((((i * 53) % 11) - 5) * 0.016);
    ctx.fillText(letter, 0, 0);
    ctx.restore();
  });
  const texture = new THREE.CanvasTexture(canvas);
  texture.colorSpace = THREE.SRGBColorSpace;
  return texture;
}

function treeShape(g, c, { height = 4.4, flowers = false } = {}) {
  const { rod, m, geos, batch } = c;
  rod(g, flowers ? m.wood : m.bare, [0, -0.04, 0], [0.22, height * 0.81, -0.12], height * 0.031);
  const crowns = [],
    buds = [];
  for (let i = 0; i < 9; i++) {
    const a = i * 2.399,
      radius = height * (0.25 + 0.064 * Math.sin(i * 4.23));
    const x = radius * Math.cos(a),
      z = radius * Math.sin(a),
      h = height * (0.66 + (i % 4) * 0.065);
    const middle = [x * 0.57, h * 0.77, z * 0.55];
    rod(g, m.bare, [0.1, height * (0.39 + (i % 3) * 0.11), 0], middle, height * 0.011);
    rod(g, m.bare, middle, [x, h, z], height * 0.006);
    for (let j = 0; j < 6; j++) {
      const az = a + j * 2.399,
        dist = height * (0.09 + (j % 3) * 0.031);
      const tx = x + dist * Math.cos(az),
        tz = z + dist * Math.sin(az),
        ty = h + height * (0.035 + (j % 4) * 0.034);
      if (!flowers) rod(g, m.bare, [x, h, z], [tx, ty, tz], height * 0.0028);
      else {
        const r = height * (0.083 + (j % 3) * 0.019);
        crowns.push({
          position: [tx, ty, tz],
          scale: [r * 1.2, r, r * 1.08],
          color: ['#557a3e', '#638a49', '#4c6a3c', '#7a9553'][(i + j) % 4],
        });
        for (let k = 0; k < 8; k++) {
          const angle = k * 2.399,
            size = 0.035 + (k % 3) * 0.014,
            yy = k / 8;
          buds.push({
            position: [
              tx + r * Math.cos(angle) * (1 - yy * 0.68),
              ty + r * yy,
              tz + r * Math.sin(angle) * (1 - yy * 0.68),
            ],
            scale: [size * 1.35, size, size * 1.4],
            color: ['#d9b7b5', '#ece2d3', '#c99597'][(i + j + k) % 3],
          });
        }
      }
    }
  }
  if (flowers) {
    batch(g, '枝头的树冠', geos.pebble, m.instance, crowns);
    batch(g, '粉白花簇', geos.chip, m.instance, buds, false);
  }
}

function canopy(
  g,
  { box, rod, m },
  { width = 5, depth = 3.4, height = 2.5, fabric = m.cloth, diagonal = true } = {},
) {
  for (const x of [-width / 2, width / 2])
    for (const z of [-depth / 2, depth / 2]) {
      rod(g, m.wood, [x, 0, z], [x, height, z], 0.064);
      if (diagonal)
        rod(g, m.wood, [x + Math.sign(x) * 0.48, 0, z + 0.26], [x, height - 0.08, z], 0.043);
    }
  for (const z of [-depth / 2, depth / 2])
    box(g, m.wood, 0, height - 0.055, z, width + 0.12, 0.085, 0.09);
  for (const s of [-1, 1]) {
    const panel = curvedSkin(7, 17, (u, v) => [
      (u - 0.5) * (width + 0.34),
      height + 0.62 * (1 - v) ** 1.7 - 0.09 * Math.sin(u * Math.PI * 5) * v,
      s * v * (depth / 2 + 0.21),
    ]);
    mesh(g, panel, fabric, [0, 0, 0]);
  }
}

export const REFERENCE_MODEL_BUILDERS = {
  entranceGate(g, { box, rod, m, geos }, { open = 1.16 } = {}) {
    const fixed = new THREE.Group();
    fixed.name = 'gate-frame';
    g.add(fixed);
    // Slender painted steel tubes, not squared timber posts.
    for (const x of [-1.55, 1.55]) {
      const post = rod(fixed, m.greenMetal, [x, 0, 0], [x, 2.74, 0], 0.055);
      post.name = 'gate-post';
    }
    rod(fixed, m.greenMetal, [-1.55, 2.68, 0], [-1.55, 2.1, 0.7], 0.028);
    // Heavy weathered lintel made from three bolted planks.
    for (let i = 0; i < 3; i++)
      box(fixed, m.timber, 0, 2.6 + i * 0.135, 0.01, 3.5, 0.125, 0.19, 0, (i - 1) * 0.014);
    // Green mesh panels flank the entrance corridor on both sides.
    for (const side of [-1, 1]) {
      const panel = mesh(fixed, new THREE.PlaneGeometry(3.4, 2.06), m.meshPanel, [
        side * 1.72,
        1.1,
        1.72,
      ]);
      panel.rotation.y = Math.PI / 2;
      panel.castShadow = false;
      rod(fixed, m.greenMetal, [side * 1.72, 0, 0], [side * 1.72, 2.16, 0], 0.05);
      rod(fixed, m.greenMetal, [side * 1.72, 0, 3.44], [side * 1.72, 2.16, 3.44], 0.05);
      rod(fixed, m.greenMetal, [side * 1.72, 2.16, 0], [side * 1.72, 2.16, 3.44], 0.045);
    }
    // Yellow banner hanging from the lintel.
    const banner = mesh(fixed, new THREE.PlaneGeometry(0.44, 1.18), m.banner, [-1.16, 1.72, 0.1]);
    banner.castShadow = false;
    // Rounded boulders bedded against the gate posts.
    for (const [x, z] of [
      [-1.76, 0.14],
      [1.78, -0.08],
      [1.62, 0.46],
    ]) {
      const rock = mesh(fixed, geos.pebble, m.stone, [x, 0.3, z], [0.54, 0.42, 0.48]);
      rock.rotation.set(0.18, 0.72, 0.12);
    }
    const door = new THREE.Group();
    door.name = 'gate-leaf';
    door.position.set(-1.5, 0, 0);
    door.rotation.y = open;
    g.add(door);
    for (const x of [0, 1.47]) rod(door, m.greenMetal, [x, 0, 0], [x, 2.1, 0], 0.036);
    for (const y of [0.075, 2.06]) rod(door, m.greenMetal, [0, y, 0], [1.47, y, 0], 0.032);
    const leaf = mesh(door, new THREE.PlaneGeometry(1.42, 1.94), m.meshPanel, [0.735, 1.06, 0]);
    leaf.name = 'gate-net';
    leaf.castShadow = false;
  },
  boulder(g, { m, geos }, { shape = [0.48, 0.28, 0.36], dark = false } = {}) {
    mesh(g, geos.pebble, dark ? m.stoneDark : m.stone, [0, shape[1] * 0.65, 0], shape).rotation.set(
      -0.21,
      0.3,
      0.14,
    );
  },
  palm(g, { m, rod, geos, batch }, { height = 5.3 } = {}) {
    rod(g, m.bare, [0, 0, 0], [0.12, height * 0.56, -0.09], height * 0.034);
    rod(g, m.wood, [0.12, height * 0.54, -0.09], [0.35, height, 0.07], height * 0.025);
    const ribs = [],
      blades = [];
    for (let i = 0; i < 11; i++) {
      const a = i * 2.399,
        l = height * (0.34 + (i % 4) * 0.04),
        h = height - (i % 3) * 0.17;
      const frond = (u) => [
        0.35 + Math.cos(a) * l * u,
        h + (0.48 * Math.sin(u * Math.PI) - 0.53 * u * u) * l,
        0.07 + Math.sin(a) * l * u,
      ];
      for (let j = 1; j <= 6; j++) ribs.push([frond((j - 1) / 6), frond(j / 6)]);
      for (let j = 1; j <= 15; j++)
        for (const side of [-1, 1]) {
          const u = j / 16,
            s = l * (0.25 * Math.sin(u * Math.PI) + 0.025),
            [x, y, z] = frond(u);
          blades.push({
            position: [x, y, z],
            rotation: [0.21 + u * 0.48, -a + Math.PI / 2 + side * 1.01, 0],
            scale: [s * 0.23, s, s],
            color: ['#6c7d45', '#a1a459', '#657b47'][(i + j) % 3],
          });
        }
    }
    for (const [a, b] of ribs) rod(g, m.grass, a, b, 0.016);
    batch(g, '棕榈羽片', geos.leaf, m.leafInstance, blades);
  },
  banana(g, { m, rod, geos, batch }, { height = 3.15, ph = 0 } = {}) {
    rod(g, m.bananaStem, [0, 0, 0], [0.13, height * 0.55, 0.04], height * 0.033);
    rod(g, m.bananaStem, [0.13, height * 0.53, 0.04], [0.27, height, 0], height * 0.022);
    const leaves = [];
    for (let i = 0; i < 7; i++) {
      const l = height * (0.48 + (i % 4) * 0.075);
      leaves.push({
        position: [0.27, height - i * 0.035, 0],
        rotation: [i === 0 ? -0.92 : -0.38 + i * 0.073, i * 2.399 + ph, 0],
        scale: [l, l, l],
        color: ['#799342', '#a3a957', '#627d39', '#8d9d4e'][i % 4],
      });
    }
    batch(g, '撕边蕉叶', geos.banana, m.leafInstance, leaves);
  },
  broadleaf(g, { m, rod, geos }, { size = 1 } = {}) {
    for (let i = 0; i < 6; i++) {
      const a = i * 2.399,
        h = (0.47 + 0.11 * (i % 3)) * size,
        x = Math.cos(a) * h * 0.59,
        z = Math.sin(a) * h * 0.59;
      rod(g, m.grass, [0, 0, 0], [x, h, z], size * 0.013);
      mesh(g, geos.heart, m.broad, [x, h, z], [h * 0.72, h, h]).rotation.set(0.42, a, 0);
    }
  },
  railFence(
    g,
    { m, box },
    {
      points = [
        [-1.2, 0, 0],
        [1.2, 0, 0],
      ],
      rails = 3,
    } = {},
  ) {
    g.name = 'rail-fence';
    for (let i = 0; i < points.length; i++) {
      const [x, y, z] = points[i];
      box(g, i % 2 ? m.wood : m.board, x, y + 0.49, z, 0.13, 1, 0.146).rotation.z =
        ((i % 3) - 1) * 0.027;
      if (!i) continue;
      const [a, b, c] = points[i - 1],
        length = Math.hypot(x - a, z - c);
      for (let j = 0; j < rails; j++) {
        const rail = box(
          g,
          m.wood,
          (a + x) * 0.5,
          (b + y) * 0.5 + 0.26 + j * 0.258,
          (c + z) * 0.5,
          length + 0.045,
          0.093,
          0.071,
          Math.atan2(c - z, x - a),
        );
        rail.rotateZ(Math.atan2(y - b, length));
      }
    }
  },
  entranceCabin(g, { m, box }) {
    box(g, m.shed, 0, 1.12, -1.3, 4.95, 2.3, 0.1);
    box(g, m.shed, -2.44, 1.12, 0, 0.12, 2.3, 2.72);
    box(g, m.shed, 0, 0.39, 1.31, 4.95, 0.84, 0.1);
    box(g, m.shed, 0, 2.08, 1.31, 4.95, 0.3, 0.1);
    for (const x of [-2.42, 0.72, 2.44]) box(g, m.shed, x, 1.32, 1.31, 0.13, 1.47, 0.14);
    box(g, m.interior, 0, 0.08, 0, 4.88, 0.11, 2.63);
    for (const x of [-2.32, 0.66, 2.32]) box(g, m.board, x, 1.43, 1.38, 0.105, 1.29, 0.095);
    box(g, m.board, -0.81, 1.875, 1.4, 3.14, 0.105, 0.11);
    box(g, m.board, -0.81, 0.84, 1.41, 3.22, 0.07, 0.21);
    for (const z of [-1.28, -0.49, 0.91, 1.29]) box(g, m.shed, 2.45, 1.16, z, 0.1, 2.2, 0.13);
    box(g, m.board, 2.46, 0.42, 0.23, 0.11, 0.82, 1.47);
    box(g, m.shed, 2.45, 2.14, 0, 0.11, 0.21, 2.68);
    for (const s of [-1, 1])
      box(g, m.roofMetal, s * 1.29, 2.58, 0, 2.84, 0.09, 3.14).rotation.z = -s * 0.29;
    box(g, m.wood, 0, 2.9, 0, 0.12, 0.13, 2.98);
    // Back and side walls close the cabin shell; the front opening retains real depth.
    const gable = new THREE.Shape();
    gable.moveTo(-2.47, 2.2);
    gable.lineTo(2.47, 2.2);
    gable.lineTo(0, 3.0);
    gable.closePath();
    for (const z of [-1.29, 1.28]) mesh(g, new THREE.ShapeGeometry(gable), m.gable, [0, 0, z]);
    // Only the left window carries a curtain; the others stay open on a dark interior.
    mesh(
      g,
      curvedSkin(4, 12, (u, v) => [
        -2.03 + (u - 0.5) * 0.34,
        1.86 - v * 0.86,
        1.37 + 0.05 * Math.cos(u * Math.PI * 9),
      ]),
      m.whiteFabric,
      [0, 0, 0],
    );
    // Corrugated siding runs the full height of the front wall and the side wall.
    for (let i = 0; i < 24; i++)
      box(g, m.shed, -2.41 + i * 0.204, 0.391, 1.368, 0.154, 0.79, 0.033);
    for (let i = 0; i < 24; i++) box(g, m.shed, -2.41 + i * 0.204, 2.08, 1.368, 0.154, 0.3, 0.03);
    for (let i = 0; i < 13; i++) box(g, m.shed, -2.485, 1.12, -1.28 + i * 0.208, 0.03, 2.28, 0.152);
  },
  yellowFlowers(g, { m, geos, batch }, { width = 2.5, depth = 1.35, phase = 0 } = {}) {
    const leaves = [],
      flowers = [],
      stems = [];
    for (let i = 0; i < 91; i++) {
      const a = i * 2.39996 + phase,
        r = Math.sqrt((i + 0.5) / 91),
        x = (Math.cos(a) * r * width) / 2,
        z = (Math.sin(a) * r * depth) / 2,
        h = 0.15 + 0.24 * (0.5 + 0.5 * Math.sin(i * 4.79));
      leaves.push({
        position: [x, h * 0.2, z],
        rotation: [-0.41, a, 0],
        scale: [0.23, 0.21, 0.21],
        color: i % 2 ? '#82a94b' : '#96bd57',
      });
      stems.push({
        position: [x + 0.016, h / 2, z],
        scale: [0.008, h, 0.008],
        rotation: [0, 0, -0.16],
      });
      flowers.push({
        position: [x + 0.04, h, z],
        scale: [0.036, 0.021, 0.043],
        color: ['#f5c832', '#ffe066', '#f0b62a'][i % 3],
      });
    }
    batch(g, '黄花茎叶', geos.leaf, m.leafInstance, leaves);
    batch(g, '黄花细茎', geos.cylinder, m.grass, stems, false);
    batch(g, '密布黄花', geos.chip, m.instance, flowers, false);
  },
  bareTree(g, c, o) {
    treeShape(g, c, o);
  },
  shrub(g, { m, batch, geos }, { size = 1 } = {}) {
    batch(
      g,
      '灌木冠簇',
      geos.pebble,
      m.instance,
      Array.from({ length: 23 }, (_, i) => {
        const a = i * 2.399,
          r = 0.49 * size * Math.sqrt((i + 0.3) / 23),
          s = size * (0.16 + (i % 3) * 0.08);
        return {
          position: [
            r * Math.cos(a),
            size * (0.28 + 0.22 * Math.sin(i * 1.21) ** 2),
            r * Math.sin(a),
          ],
          scale: [s * 1.55, s, s],
          color: ['#5e5346', '#655247', '#54633d'][i % 3],
        };
      }),
    );
  },
  plankBench(g, { box, m }, { length = 2.3, green = false } = {}) {
    box(g, m.board, 0, 0.48, 0, length, 0.06, 0.32);
    for (const x of [-length * 0.36, length * 0.36])
      box(g, green ? m.greenMetal : m.wood, x, 0.23, 0, 0.078, 0.46, 0.29).rotation.z =
        Math.sign(x) * 0.1;
    box(g, m.wood, 0, 0.28, 0, length * 0.78, 0.052, 0.052);
  },
  strawHat(g, { m, geos, rod }) {
    rod(g, m.bare, [0, 0, 0], [0, 1.28, 0], 0.052);
    const hat = new THREE.Group();
    hat.position.set(0, 1.28, 0.05);
    hat.rotation.x = -0.44;
    g.add(hat);
    mesh(hat, geos.pebble, m.straw, [0, 0, 0], [0.29, 0.03, 0.24]);
    mesh(hat, geos.pebble, m.straw, [0, 0.051, 0], [0.145, 0.109, 0.135]);
    mesh(
      hat,
      new THREE.TorusGeometry(0.14, 0.013, 5, 24).rotateX(Math.PI / 2),
      m.bare,
      [0, 0.065, 0],
    );
  },
  poleTripod(g, { m, rod }) {
    const feet = [
        [-0.81, 0, 0.62],
        [0.81, 0, 0.4],
        [0.03, 0, -0.66],
      ],
      top = [0.05, 3.05, 0];
    for (const [i, b] of feet.entries())
      rod(
        g,
        i === 0 ? m.bare : m.wood,
        b,
        [top[0] + (i - 1) * 0.044, top[1] + i * 0.025, 0],
        0.068,
      );
    for (let i = 0; i < 3; i++) {
      const [x, , z] = feet[i],
        [a, , b] = feet[(i + 1) % 3];
      rod(g, m.wood, [x * 0.77, 0.59, z * 0.77], [a * 0.77, 0.63, b * 0.77], 0.048);
      mesh(g, new THREE.TorusGeometry(0.124, 0.011, 5, 14).rotateX(Math.PI / 2), m.straw, [
        0.05,
        2.87 + i * 0.041,
        0,
      ]);
    }
  },
  shadeSail(g, { m, rod }, { width = 4.8, depth = 3.0, polarity = 1 } = {}) {
    const height = (u, v) =>
      2.58 +
      0.27 * (u - v) * polarity -
      0.44 * Math.sin(Math.PI * u) * Math.sin(Math.PI * v) +
      0.09 * Math.sin(u * Math.PI * 2) * Math.sin(v * Math.PI);
    for (const u of [0, 1])
      for (const v of [0, 1]) {
        const x = (u - 0.5) * width,
          z = (v - 0.5) * depth;
        rod(g, m.bare, [x, 0, z], [x, height(u, v) + 0.105, z], 0.071);
      }
    mesh(
      g,
      curvedSkin(12, 16, (u, v) => [(u - 0.5) * width, height(u, v), (v - 0.5) * depth]),
      m.cloth,
      [0, 0, 0],
    );
  },
  longTable(g, { m, box }, { length = 2.25 } = {}) {
    for (let i = 0; i < 5; i++)
      box(g, i % 2 ? m.board : m.wood, 0, 0.754, -0.35 + i * 0.171, length, 0.051, 0.164);
    for (const x of [-length * 0.39, length * 0.39])
      for (const z of [-0.29, 0.29]) box(g, m.wood, x, 0.36, z, 0.077, 0.72, 0.067);
    box(g, m.bare, 0, 0.57, 0, length * 0.78, 0.08, 0.09);
  },
  foldingChair(g, { m, box, rod }) {
    const frames = [-0.24, 0.24];
    for (const x of frames) {
      rod(g, m.darkMetal, [x, 0, -0.27], [x, 0.43, 0.23], 0.02);
      rod(g, m.darkMetal, [x, 0, 0.32], [x, 0.94, -0.37], 0.02);
      rod(g, m.darkMetal, [x, 0.52, -0.16], [x, 0.57, 0.25], 0.022);
    }
    box(g, m.canvas, 0, 0.407, 0.059, 0.453, 0.028, 0.39, 0, 0.1);
    mesh(
      g,
      curvedSkin(6, 5, (u, v) => [
        (u - 0.5) * 0.46,
        0.42 + v * 0.53,
        -0.16 - v * 0.219 + 0.024 * Math.sin(u * Math.PI),
      ]),
      m.canvas,
      [0, 0, 0],
    );
  },
  foldedCloth(g, { m }, { light = true } = {}) {
    mesh(
      g,
      curvedSkin(9, 12, (u, v) => [
        (u - 0.5) * 0.38,
        0.97 - 0.63 * v + 0.025 * Math.sin(u * Math.PI * 5),
        -0.375 + (v < 0.15 ? 0.16 * v : -0.03 * v) + 0.037 * Math.sin(u * 19),
      ]),
      light ? m.cloth : m.darkCloth,
      [0, 0, 0],
    );
  },
  crossStand(g, { m, box, rod }, { length = 3.1 } = {}) {
    box(g, m.darkMetal, 0, 0.53, 0, length, 0.035, 0.43);
    for (let i = 0; i < 5; i++)
      for (const z of [-0.173, 0.173]) {
        const x = (i / 4 - 0.5) * (length - 0.43);
        rod(g, m.darkMetal, [x - 0.2, 0, z], [x + 0.2, 0.512, z], 0.024);
        rod(g, m.darkMetal, [x + 0.2, 0, z], [x - 0.2, 0.512, z], 0.024);
      }
  },
  metalTrough(g, { m, box, rod }, { length = 1.8 } = {}) {
    box(g, m.darkMetal, 0, 0.78, 0, length, 0.062, 0.43);
    for (const z of [-0.219, 0.219]) box(g, m.fadedMetal, 0, 0.85, z, length, 0.112, 0.027);
    for (const x of [-length / 2, length / 2]) box(g, m.fadedMetal, x, 0.85, 0, 0.027, 0.112, 0.44);
    for (const x of [-length * 0.4, length * 0.4])
      for (const z of [-0.162, 0.162]) {
        rod(g, m.fadedMetal, [x + Math.sign(x) * 0.07, 0, z * 1.6], [x, 0.76, z], 0.023);
        if (z > 0) rod(g, m.darkMetal, [x, 0.27, -0.23], [x, 0.29, 0.23], 0.017);
      }
  },
  floweringTree(g, c, o) {
    treeShape(g, c, { height: 5.4, ...o, flowers: true });
  },
  trianglePanel(g, { m, rod, box }) {
    for (const side of [-1, 1]) rod(g, m.wood, [side * 1.08, 0, 0.0], [0, 2.5, -0.17], 0.068);
    for (const y of [0.47, 0.96, 1.45, 1.87])
      box(g, m.wood, 0, y, -0.03, (2.5 - y) * 0.847, 0.069, 0.056);
    for (let i = 0; i < 11; i++) {
      const row = Math.floor(i / 4),
        x = ((i % 4) - 1.5) * (0.37 - row * 0.09);
      box(
        g,
        [m.shed, m.board, m.red, m.greenMetal][i % 4],
        x,
        0.58 + row * 0.45,
        0.03,
        0.155,
        0.24,
        0.042,
      ).rotation.z = ((i % 3) - 1) * 0.12;
    }
  },
  topPanelPole(g, { m, box, rod }) {
    rod(g, m.fadedMetal, [0, 0, 0], [0, 3.9, 0], 0.021);
    rod(g, m.fadedMetal, [0, 3.27, 0], [0.29, 3.51, 0], 0.018);
    box(g, m.darkMetal, 0.075, 3.89, 0, 0.25, 0.045, 0.28, 0, 0.42);
  },
  blueBoard(g, { m, box }) {
    const face = box(g, m.dullBlue, 0, 0.34, 0, 1.16, 0.68, 0.049, 0, -0.19);
    for (const x of [-0.61, 0.61])
      box(g, m.wood, x, 0.34, 0, 0.075, 0.72, 0.088, 0, face.rotation.x);
    box(g, m.wood, 0, 0.048, -0.055, 1.46, 0.093, 0.09);
  },
  forkMarker(g, { m, rod }, { height = 1.28, variation = 0 } = {}) {
    const mid = [0.055, height * 0.58, 0.015];
    rod(g, m.bare, [0, 0, 0], mid, 0.034);
    rod(g, m.bare, mid, [-0.22, height * 0.92, -0.02], 0.023);
    rod(g, m.wood, mid, [0.24, height, 0.032], 0.023);
    const a = variation % 2 ? -0.22 : 0.24;
    mesh(
      g,
      curvedSkin(7, 2, (u, v) => [
        a + (u - 0.5) * 0.063 + 0.043 * Math.sin(v * 4),
        height - v * 0.49,
        -0.007 + 0.044 * Math.sin(v * 6),
      ]),
      m.ribbon,
      [0, 0, 0],
    );
  },
  petHut(g, c) {
    smallShelter(g, c, false);
  },
  greenBench(g, c) {
    REFERENCE_MODEL_BUILDERS.plankBench(g, c, { length: 2.4, green: true });
  },
  animalCutout(g, { m, box }) {
    // Flat silhouette only: the footage doesn't establish a species.
    const shape = new THREE.Shape();
    [
      [-0.45, 0],
      [-0.2, 0.15],
      [-0.12, 0.31],
      [-0.045, 0.4],
      [-0.014, 0.58],
      [0.07, 0.47],
      [0.15, 0.61],
      [0.18, 0.38],
      [0.37, 0.32],
      [0.44, 0.24],
      [0.29, 0.19],
      [0.16, 0.12],
      [0.3, 0.01],
    ].forEach(([x, y], i) => (i ? shape.lineTo(x, y) : shape.moveTo(x, y)));
    shape.closePath();
    mesh(
      g,
      new THREE.ExtrudeGeometry(shape, { depth: 0.025, bevelEnabled: false }),
      m.white,
      [0, 0.025, 0],
    ).rotation.x = -0.19;
    box(g, m.wood, 0, 0.032, -0.05, 0.66, 0.053, 0.19);
  },
  paleHutch(g, c) {
    smallShelter(g, c, true);
  },
  signboard(
    g,
    { m, box, sign },
    {
      text = 'CHEER UP',
      art = true,
      width = 1.28,
      height = art ? 0.69 : 0.32,
      ink = '#476478',
      paper = '#e2ddcb',
    } = {},
  ) {
    box(g, m.board, 0, height / 2, 0, width, height, 0.035);
    sign(g, text, ink, width, height, [0, height / 2, 0.019], art, paper).name = 'painted sign';
  },
  petGate(g, { m, box }, { open = 0 } = {}) {
    const leaf = new THREE.Group();
    leaf.name = 'pet gate leaf';
    leaf.position.x = -0.68;
    leaf.rotation.y = open;
    g.add(leaf);
    for (let i = 0; i < 17; i++) {
      const x = 0.08 + i * 0.078,
        h = 0.83 + (i % 3) * 0.013;
      box(leaf, i % 3 ? m.wood : m.board, x, h * 0.5, 0, 0.053, h, 0.055);
      mesh(leaf, new THREE.ConeGeometry(0.039, 0.087, 4).rotateY(Math.PI / 4), m.wood, [
        x,
        h + 0.041,
        0,
      ]);
    }
    for (const y of [0.24, 0.67]) box(leaf, m.wood, 0.69, y, -0.043, 1.42, 0.078, 0.065);
    for (const x of [-0.76, 0.76]) box(g, m.board, x, 1.24, -0.014, 0.113, 2.48, 0.129);
    box(g, m.board, 0, 2.24, 0, 1.43, 0.285, 0.057).name = 'sign header';
  },
  signCluster(g, { m, box }, { phase = 0 } = {}) {
    box(g, m.wood, 0, 1.04, 0, 0.083, 2.08, 0.085);
    for (let k = 0; k < 4; k++) {
      const dir = (k + phase) % 2 ? 1 : -1,
        h = 1.58 - k * 0.23;
      const shape = new THREE.Shape();
      shape.moveTo(-0.27, -0.084);
      shape.lineTo(0.18, -0.084);
      shape.lineTo(0.32, 0);
      shape.lineTo(0.18, 0.084);
      shape.lineTo(-0.27, 0.084);
      shape.closePath();
      const board = mesh(
        g,
        new THREE.ExtrudeGeometry(shape, { depth: 0.045, bevelEnabled: false }),
        [m.dullBlue, m.board, m.fadedRed, m.shed][k],
        [dir * 0.071, h, 0.054],
        [dir, 1, 1],
      );
      board.rotation.z = dir * 0.11;
      board.name = 'painted direction sign';
      for (let j = 0; j < 3; j++)
        box(g, m.white, -0.1 + j * 0.11, h - 0.02, 0.1, 0.057, 0.013, 0.004);
    }
  },
  trayRack(g, { m, box, rod }, { width = 1.75, levels = 3 } = {}) {
    for (const x of [-width * 0.41, width * 0.41]) {
      rod(g, m.wood, [x, 0, 0.58], [x, 0.91, 0.26], 0.048);
      rod(g, m.wood, [x, 0, -0.65], [x, 1.52, -0.46], 0.043);
    }
    for (let k = 0; k < levels; k++) {
      const y = 0.41 + k * 0.385,
        z = 0.45 - k * 0.41;
      box(g, m.wood, 0, y, z, width, 0.077, 0.58, 0, -0.095);
      for (const x of [-width * 0.49, 0, width * 0.49])
        box(g, m.board, x, y + 0.06, z, 0.061, 0.16, 0.59, 0, -0.095);
      for (const d of [-0.29, 0.29]) box(g, m.board, 0, y + 0.065, z + d, width, 0.124, 0.055);
    }
  },
  backboard(g, { m, box }) {
    for (const x of [-0.7, 0.7]) box(g, m.wood, x, 0.86, 0, 0.085, 1.72, 0.085);
    for (let i = 0; i < 7; i++)
      box(g, i % 3 ? m.board : m.wood, 0, 0.87 + i * 0.116, 0.056, 1.52, 0.111, 0.038);
  },
  redItem(g, { m, geos }) {
    mesh(g, geos.pebble, m.red, [0, 0.025, 0], [0.22, 0.042, 0.115]);
    mesh(g, geos.pebble, m.red, [0.135, 0.029, 0.052], [0.14, 0.029, 0.063]).rotation.y = -0.25;
  },
  ropeBeam(g, { m, rod }, { width = 2.2, height = 2.42, ropes = 2 } = {}) {
    for (const x of [-width * 0.46, width * 0.46]) rod(g, m.wood, [x, 0, 0], [x, height, 0], 0.058);
    rod(g, m.board, [-width / 2, height - 0.05, 0], [width / 2, height - 0.05, 0], 0.055);
    for (let i = 0; i < ropes; i++) {
      const x = (i - (ropes - 1) / 2) * 0.49;
      rod(g, m.rope, [x, height - 0.061, 0], [x + 0.031, 0.53, 0.043], 0.009);
    }
  },
  brickRing(g, { m, box }, { radius = 1.72 } = {}) {
    for (let row = 0; row < 3; row++)
      for (let i = 0; i < 38; i++) {
        const a = ((i + row * 0.5) * Math.PI * 2) / 38;
        box(
          g,
          (i + row) % 4 === 0 ? m.fadedRed : m.brick,
          Math.sin(a) * radius,
          0.058 + row * 0.094,
          Math.cos(a) * radius,
          radius * 0.154,
          0.087,
          0.26,
          a,
        );
      }
  },
  timberScreen(g, { m, box }, { width = 4.5 } = {}) {
    const n = Math.round(width / 0.115);
    for (let i = 0; i < n; i++) {
      const h = 1.54 + 0.1 * Math.sin(i * 3.2);
      box(
        g,
        i % 3 === 0 ? m.board : m.wood,
        ((i + 0.5) * width) / n - width / 2,
        h / 2,
        0,
        0.095,
        h,
        0.073,
      );
    }
    for (const y of [0.36, 1.2]) box(g, m.wood, 0, y, -0.075, width, 0.094, 0.11);
  },
  whiteTent(g, c) {
    canopy(g, c, {
      width: 4.8,
      depth: 2.9,
      height: 2.21,
      fabric: c.m.whiteFabric,
      diagonal: false,
    });
  },
  coveredObject(g, { m }, { width = 2.15, depth = 0.87 } = {}) {
    mesh(
      g,
      curvedSkin(9, 15, (u, v) => [
        (u - 0.5) * width,
        0.03 +
          0.57 * Math.sin(u * Math.PI) ** 0.67 * Math.sin(v * Math.PI) ** 0.62 +
          0.044 * Math.sin(19 * u + 9 * v) * Math.sin(v * Math.PI),
        (v - 0.5) * depth,
      ]),
      m.cloth,
      [0, 0, 0],
    );
  },
  peakedCanopy(g, c) {
    canopy(g, c, { width: 5.4, depth: 3.5, height: 2.41 });
  },
};

function smallShelter(g, { m, box }, pale) {
  const w = pale ? 1.5 : 1.87,
    d = pale ? 1.0 : 1.26,
    h = pale ? 0.84 : 1.14;
  const wood = pale ? m.board : m.wood,
    roof = pale ? m.cloth : m.wood;
  for (const x of [-w * 0.45, w * 0.45])
    for (const z of [-d * 0.45, d * 0.45]) box(g, wood, x, h * 0.47, z, 0.1, h, 0.092);
  box(g, wood, 0, h * 0.49, -d * 0.48, w, h * 0.95, 0.072);
  box(g, wood, 0, 0.14, 0, w, 0.1, d);
  for (const x of [-w * 0.46, w * 0.46]) box(g, wood, x, 0.24, 0, 0.07, 0.32, d);
  for (const s of [-1, 1])
    box(g, roof, s * w * 0.27, h + 0.135, 0, w * 0.63, 0.075, d + 0.26).rotation.z = -s * 0.29;
  for (let i = 0; i < 6; i++)
    box(g, wood, -w / 2 + 0.105 + i * w * 0.147, 0.32, d * 0.5, 0.044, 0.41, 0.05);
}

export function createReferenceModelSet({ woodMap = farmSurface('wood') } = {}) {
  const mat = (color, options = {}) => {
    const { roughness, ...rest } = options;
    return paperMaterial({ color, ...rest });
  };
  const m = {
    wood: mat(0x8d7355, { map: woodMap }),
    board: mat(0xd8bd92, { map: woodMap }),
    bare: mat(0x8e8067),
    bananaStem: mat(0xa29954),
    grass: mat(0x86a355),
    broad: mat(0x74a044, { side: THREE.DoubleSide }),
    stone: mat(0xc4ad8b),
    stoneDark: mat(0x94856f),
    grid: new THREE.LineBasicMaterial({ color: 0x637755 }),
    greenMetal: mat(0x6fae74),
    timber: mat(0xa08f76),
    banner: mat(0xe0c13c, { side: THREE.DoubleSide }),
    meshPanel: paperMaterial({
      map: meshPanelTexture(),
      transparent: true,
      alphaTest: 0.42,
      side: THREE.DoubleSide,
    }),
    darkMetal: mat(0x393c37),
    fadedMetal: mat(0x73716a),
    interior: mat(0x554d42),
    shed: mat(0x8aab7c),
    roofMetal: mat(0x74806e),
    gable: mat(0x7fa07a, { side: THREE.DoubleSide }),
    straw: mat(0xceb882),
    cloth: mat(0xe6d9bd, { side: THREE.DoubleSide }),
    canvas: mat(0x43414b, { side: THREE.DoubleSide }),
    darkCloth: mat(0x5e5260, { side: THREE.DoubleSide }),
    whiteFabric: mat(0xf2e9d6, { side: THREE.DoubleSide }),
    white: mat(0xdcdcd0),
    dullBlue: mat(0x527488),
    red: mat(0xaf3836),
    fadedRed: mat(0x986c61),
    brick: mat(0xad8068),
    rope: mat(0xb3a383),
    ribbon: mat(0xc3cc59, { side: THREE.DoubleSide }),
    instance: mat(0xffffff),
    leafInstance: mat(0xffffff, { side: THREE.DoubleSide }),
  };
  const geos = {
    box: new THREE.BoxGeometry(),
    cylinder: new THREE.CylinderGeometry(1, 1, 1, 7),
    pebble: new THREE.IcosahedronGeometry(1, 1),
    chip: new THREE.IcosahedronGeometry(1, 0),
    leaf: farmLeafGeometry(),
    banana: curvedSkin(20, 2, (u, t) => [
      (2 * u - 1) * 0.22 * Math.sin(Math.PI * t) ** 0.7 * (Math.round(t * 20) % 4 === 0 ? 0.71 : 1),
      Math.sin(Math.PI * t) * 0.26 -
        t * t * 0.16 -
        Math.abs(2 * u - 1) * 0.11 * Math.sin(Math.PI * t),
      t,
    ]),
    heart: curvedSkin(14, 2, (u, v) => [
      (2 * u - 1) * 0.49 * Math.sin(Math.PI * v) ** 0.81,
      0.12 * Math.sin(v * Math.PI) - Math.abs(2 * u - 1) * 0.08,
      v - (1 - Math.abs(2 * u - 1)) * 0.16 * (1 - v) ** 2,
    ]),
  };
  const vectors = { up: new THREE.Vector3(0, 1, 0) };
  const textures = new Map();
  function box(g, mat, x, y, z, w, h, d, ry = 0, rx = 0) {
    const node = mesh(g, geos.box, mat, [x, y, z], [w, h, d]);
    node.rotation.set(rx, ry, 0);
    return node;
  }
  function rod(g, mat, from, to, r = 0.04) {
    const a = new THREE.Vector3(...from),
      b = new THREE.Vector3(...to),
      d = b.clone().sub(a),
      len = d.length();
    const node = mesh(g, geos.cylinder, mat, a.lerp(b, 0.5).toArray(), [r, len, r]);
    node.quaternion.setFromUnitVectors(vectors.up, d.normalize());
    return node;
  }
  function batch(g, name, geometry, mat, items, shadows = true) {
    const object = farmInstances(g, name, geometry, mat, items);
    object.castShadow = shadows;
    return object;
  }
  function sign(g, text, ink, w, h, at, art, paper) {
    const key = JSON.stringify([text, ink, art, paper]);
    if (!textures.has(key))
      textures.set(
        key,
        paperMaterial({
          color: typeof document === 'undefined' ? paper : 0xffffff,
          map: labelTexture(text, ink, art, paper),
        }),
      );
    const label = mesh(g, new THREE.PlaneGeometry(w, h), textures.get(key), at);
    label.castShadow = false;
    return label;
  }
  function create(id, options) {
    const builder = REFERENCE_MODEL_BUILDERS[id];
    if (!Object.hasOwn(REFERENCE_MODEL_LABELS, id))
      throw new RangeError(`Unknown farm model: ${id}`);
    const model = new THREE.Group();
    builder(model, { m, geos, box, rod, batch, sign }, options);
    model.name ||= id;
    model.userData.referenceModel = id;
    model.userData.referenceTime = REFERENCE_MODEL_LABELS[id][1];
    // Batch repeated boards and rods within each part of the model. Named subassemblies stay separate.
    model.traverse((parent) => {
      const groups = new Map();
      for (const part of parent.children) {
        if (
          !part.isMesh ||
          part.isInstancedMesh ||
          part.name ||
          ![geos.box, geos.cylinder].includes(part.geometry)
        )
          continue;
        const key = `${part.geometry.id}:${part.material.id}`;
        if (!groups.has(key)) groups.set(key, []);
        groups.get(key).push(part);
      }
      for (const parts of groups.values()) {
        if (parts.length < 3) continue;
        const instance = new THREE.InstancedMesh(
          parts[0].geometry,
          parts[0].material,
          parts.length,
        );
        instance.castShadow = instance.receiveShadow = true;
        for (const [i, part] of parts.entries()) {
          part.updateMatrix();
          instance.setMatrixAt(i, part.matrix);
        }
        parent.remove(...parts);
        parent.add(instance);
      }
    });
    return model;
  }
  return { create };
}
