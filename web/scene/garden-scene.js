import * as THREE from 'three';
import { farmSurface, farmLeafGeometry, farmInstances, farmRod } from './garden-surfaces.js';
import { paperMaterial } from './paper.js';
import { createReferenceModelSet } from './garden-reference-models.js';
import {
  batchFlowers,
  createFlowerBeds,
  createFlowerGarden,
  createFlowerPlant,
} from './garden-flowers.js';
import { FARM_REFERENCE_AREAS, PET_YARD_AT, PET_YARD_GATE } from './garden-reference-layout.js';

// Positions are inferred from the walk-through in ai-studio/gardon.mp4, not survey coordinates.
export const FARM_CONFIG = {
  overview: { camera: [0, 13.8, 41], look: [0, 4.6, -5] },
  plan: { camera: [-2.5, 73, -2], look: [-2.5, 0, -6] },
  landmarks: [
    {
      id: 'entrance',
      title: '木门入口',
      at: [0, 17],
      look: [0, 1.55, 17],
      camera: [0, 2.15, 22.8],
      description: '穿过敞开的绿网门，沿着原木篱笆和香蕉叶之间的土路往里走。',
    },
    {
      id: 'meadow',
      title: '中央草地',
      at: [0, 0],
      look: [0, 0.12, 0],
      camera: [3, 5.6, 16],
      description: '走到场地中段，篱笆退到两边，眼前是开阔的草地，远处能看到山坡和树林。',
    },
    {
      id: 'treehouse',
      title: '架高木屋',
      at: [9, -6],
      look: [9, 2.35, -5.6],
      camera: [4, 4.6, 6.5],
      description: '木板小屋架在支柱上，侧面有木阶。树荫下的黄伞和白色桌椅是这里显眼的标记。',
    },
    {
      id: 'garden',
      title: '石边菜畦',
      at: [9, 8],
      look: [9, 0.23, 8],
      camera: [7, 4.6, 15],
      description: '不规则的菜畦贴着土路，圆石沿边排开。篱笆旁能看到香蕉叶和成行的低矮作物。',
    },
    {
      id: 'flowerGarden',
      title: '花园',
      at: [19.6, 8],
      look: [21.2, 0.75, 8.6],
      camera: [15.4, 2.35, 1.2],
      description:
        '木篱笆围起的一片花田：白花圆顶、洋红花毯和红橙花簇挤在一起，草丛里散着黄色小雏菊。',
    },
    {
      id: 'canopy',
      title: '遮阳棚',
      at: [-12, -7],
      look: [-13.2, 1.2, -6.5],
      camera: [-3.5, 8.5, 3.5],
      description:
        '两张浅色棚布沿土路前后排开，下面摆着长桌和斜背椅。越过三角木架，就能看到蓝白围栏围起的宠物区。',
    },
    {
      id: 'shed',
      title: '淡绿坡顶屋',
      at: [-13, 11.7],
      look: [-13, 1.35, 11.7],
      camera: [-3.2, 3.3, 15.2],
      description: '顺着入口土路往里走，左手的黄花后面是一间淡绿色坡顶小屋。开窗旁能看到浅色帘子。',
    },
    {
      id: 'pets',
      title: '宠物围栏',
      at: PET_YARD_AT,
      look: [PET_YARD_AT[0] - 1.2, 1, PET_YARD_AT[1] - 1],
      camera: [PET_YARD_AT[0] + 11, 9.5, PET_YARD_AT[1] + 9],
      description: '三角木架后方，蓝白围栏和木篱笆围着几座小棚。靠土路一侧有矮门、手绘标牌和长凳。',
    },
    {
      id: 'outerLawn',
      title: '外侧草坪',
      at: [7, -23],
      look: [6.15, 0.7, -23.9],
      camera: [10.5, 6.9, -13.2],
      description: '土路向草地深处延伸，可以看到低矮的圆砖圈、竖木栅和远处的白顶棚。',
    },
  ],
};

const ROUTES = [
  [
    [0, 28],
    [0, 16],
    [0, 12.3],
    [-5, 9],
    [-7, 3],
    [-6, -4],
    [-9, -12],
    [-15, -17],
  ],
  [[-13.8, -16], [-10.4, -18.9], [-10.3, -24.8], PET_YARD_GATE],
  [
    [-8, 9],
    [-4, 11],
    [1, 11],
    [5, 10],
    [5, 4],
    [7, -2],
    [9, -3],
    [15, -10],
    [15, -19],
  ],
  [
    [1, 0],
    [3, -5],
    [5, -9],
    [6.8, -15.8],
    [7.6, -20],
    [6.3, -25],
    [5.88, -29],
  ],
];
// The farm is a page of a pop-up book: everything stands on a flat sheet, so
// there is no terrain relief to follow.
const terrainY = () => 0;
const blend = THREE.MathUtils.lerp;

function groundDistance(x, z, paths) {
  let best = Infinity;
  for (const route of paths) {
    for (let i = 1; i < route.length; i++) {
      const [ax, az] = route[i - 1],
        [bx, bz] = route[i];
      const dx = bx - ax,
        dz = bz - az;
      const t = THREE.MathUtils.clamp(((x - ax) * dx + (z - az) * dz) / (dx * dx + dz * dz), 0, 1);
      best = Math.min(best, Math.hypot(x - ax - t * dx, z - az - t * dz));
    }
  }
  return best;
}

function groundGeometry(width, depth, nx, nz, centerZ, elevation, tint) {
  const geometry = new THREE.PlaneGeometry(width, depth, nx, nz)
    .rotateX(-Math.PI / 2)
    .translate(0, 0, centerZ);
  const pos = geometry.getAttribute('position');
  const colors = [];
  for (let i = 0; i < pos.count; i++) {
    const x = pos.getX(i),
      z = pos.getZ(i);
    pos.setY(i, elevation(x, z));
    const color = tint(x, z);
    colors.push(color.r, color.g, color.b);
  }
  geometry.setAttribute('color', new THREE.Float32BufferAttribute(colors, 3));
  geometry.computeVertexNormals();
  return geometry;
}

// A cut-paper card. Each polygon is drawn flat in the XY plane with its foot on
// y = 0 and is cut twice (front and back) so both faces catch the light; crossed
// cards add a second copy turned a quarter, which lets one instance read as a
// standing paper shape from any direction. The vertex tint runs from a shaded
// foot to a lit head, the way a printed card fades toward its fold.
function cardGeometry(polygons, { crossed = true, foot = 0.78, head = 1.06 } = {}) {
  const positions = [],
    colors = [],
    indices = [];
  const fan = (polygon, turn, flip) => {
    const base = positions.length / 3;
    const cos = Math.cos(turn),
      sin = Math.sin(turn);
    const ring = polygon.ring;
    const points = polygon.hub ? [polygon.hub, ...ring] : ring;
    for (const [x, y] of points) {
      positions.push(x * cos, y, -x * sin);
      const tint = blend(foot, head, y);
      colors.push(tint, tint, tint);
    }
    const count = points.length;
    const triangles = polygon.hub ? count - 1 : count - 2;
    for (let i = 0; i < triangles; i++) {
      const a = base,
        b = base + 1 + i,
        c = polygon.hub ? base + 1 + ((i + 1) % ring.length) : base + 2 + i;
      if (flip) indices.push(a, c, b);
      else indices.push(a, b, c);
    }
  };
  const turns = crossed ? [0, Math.PI / 2] : [0];
  for (const turn of turns)
    for (const polygon of polygons) {
      fan(polygon, turn, false);
      fan(polygon, turn, true);
    }
  const geometry = new THREE.BufferGeometry();
  geometry.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geometry.setAttribute('color', new THREE.Float32BufferAttribute(colors, 3));
  geometry.setIndex(indices);
  geometry.computeVertexNormals();
  return geometry;
}

// A trunk is a tapered strip; a broad crown is a scalloped disc; a pine is three
// stacked tiers. All three stand on y = 0 so an instance only needs a position.
const trunkCardGeometry = () =>
  cardGeometry(
    [
      {
        ring: [
          [-0.5, 0],
          [0.5, 0],
          [0.34, 1],
          [-0.34, 1],
        ],
      },
    ],
    { foot: 0.7, head: 1.04 },
  );
const crownCardGeometry = () => {
  const ring = [];
  const lobes = 9;
  for (let i = 0; i < lobes * 3; i++) {
    const angle = (i / (lobes * 3)) * Math.PI * 2;
    const radius = 0.46 + 0.05 * Math.cos(angle * lobes);
    ring.push([Math.cos(angle) * radius, 0.55 + Math.sin(angle) * radius * 0.9]);
  }
  return cardGeometry([{ hub: [0, 0.55], ring }], { foot: 0.72, head: 1.08 });
};
const pineCardGeometry = () =>
  cardGeometry(
    [
      {
        ring: [
          [-0.5, 0.02],
          [0.5, 0.02],
          [0, 0.52],
        ],
      },
      {
        ring: [
          [-0.38, 0.34],
          [0.38, 0.34],
          [0, 0.76],
        ],
      },
      {
        ring: [
          [-0.26, 0.62],
          [0.26, 0.62],
          [0, 1],
        ],
      },
    ],
    { foot: 0.74, head: 1.08 },
  );

export function createFarmScene() {
  const group = new THREE.Group();
  group.name = 'ZhijieFarmRoot';
  let seed = 47921;
  const rng = () => (seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0) / 4294967296;
  const between = (a, b) => blend(a, b, rng());
  const pick = (array) => array[Math.floor(rng() * array.length)];
  const mat = (color, extra = {}) => {
    const { roughness, ...rest } = extra;
    return paperMaterial({ color, ...rest });
  };
  const wood = farmSurface('wood');
  const materials = {
    wood: mat(0x9b8269, { map: wood }),
    board: mat(0xb9a68d, { map: wood }),
    ground: mat(0xffffff, { vertexColors: true }),
    field: mat(0xffffff, { vertexColors: true, map: farmSurface('field', 29, 31) }),
    leafy: mat(0xffffff),
    grass: mat(0xffffff, { side: THREE.DoubleSide }),
    rocks: mat(0xffffff),
    yellow: mat(0xf7cb3e, { side: THREE.DoubleSide }),
    white: mat(0xf4f1e3),
    shade: mat(0x343c36),
    soil: mat(0xceb795, { map: farmSurface('soil', 4, 3) }),
    weathered: mat(0x9c8d76),
    weatheredDark: mat(0x7e7060),
    sack: mat(0xbb9256),
    tarp: mat(0xeae7dc),
    panelGreen: mat(0x82ab6d),
    panelPale: mat(0xd6d2c6),
    panelBlue: mat(0x5d7f92),
    leaves: mat(0xffffff, { vertexColors: true, side: THREE.DoubleSide }),
    petals: mat(0xffffff, { roughness: 0.62 }),
    cores: mat(0xffffff, { roughness: 0.95 }),
    panelBright: mat(0x5da13f),
    card: mat(0xffffff, { vertexColors: true, side: THREE.DoubleSide }),
    cut: mat(0xffffff, { vertexColors: true }),
    page: mat(0xefe6d2),
    cover: mat(0x3f5a45),
    table: mat(0xcdb696),
  };
  const boxGeo = new THREE.BoxGeometry(1, 1, 1);
  const stoneGeo = new THREE.IcosahedronGeometry(1, 1);
  const clumpGeo = new THREE.IcosahedronGeometry(1, 1);
  const crownGeo = new THREE.IcosahedronGeometry(1, 0);
  const leafGeo = farmLeafGeometry();
  const box = (parent, material, x, y, z, w, h, d, ry = 0, rx = 0) => {
    const mesh = new THREE.Mesh(boxGeo, material);
    mesh.position.set(x, y, z);
    mesh.scale.set(w, h, d);
    mesh.rotation.set(rx, ry, 0);
    mesh.castShadow = mesh.receiveShadow = true;
    parent.add(mesh);
    return mesh;
  };
  const batch = (parent, name, geometry, material, transforms, shadows = true) => {
    const item = farmInstances(parent, name, geometry, material, transforms);
    item.castShadow = shadows;
    return item;
  };
  const item = (position, scale, color, rotation) => ({ position, scale, color, rotation });

  // The site is dry winter grass and worn soil, not a green lawn: the reference
  // footage shows straw-coloured ground with bare earth across the working area.
  // 修剪整齐的绿草坪：底色柔和、深浅变化平缓，只有土路两侧露出泥土。
  const grass = new THREE.Color('#72b04c');
  const green = new THREE.Color('#4f9a3a');
  const dry = new THREE.Color('#8cc05a');
  const dirt = new THREE.Color('#c58b58');
  const tintGround = (x, z) => {
    const patch = Math.sin(x * 0.29 + z * 0.21) * Math.cos(z * 0.35) * 0.5 + 0.5;
    // 只保留比网格间距（约 0.5 m）大得多的起伏，避免顶点采样出成排的明暗条纹。
    const detail = Math.sin(x * 0.9 + z * 0.7) * Math.cos(z * 0.8 - x * 0.3) * 0.02;
    const nearRoute = 1 - THREE.MathUtils.smoothstep(groundDistance(x, z, ROUTES), 0.18, 0.5);
    const bare = THREE.MathUtils.clamp(nearRoute * 0.95, 0, 1);
    return dry
      .clone()
      .lerp(grass, patch * 0.62)
      .lerp(green, (1 - patch) * 0.32)
      .lerp(dirt, bare)
      .multiplyScalar(0.95 + patch * 0.08 + detail);
  };
  // A single deformed surface continuously blends the worn routes into the clearing.
  const ground = new THREE.Mesh(
    groundGeometry(104, 111, 196, 210, -18, terrainY, tintGround),
    materials.ground,
  );
  ground.name = '主土路与步道';
  ground.receiveShadow = true;
  ground.userData.fixed = true;
  group.add(ground);

  // The printed sheet is the top of a book: a block of pages, a cover board and
  // the desk it lies on. The desk stops short of the horizon so its far edge
  // reads as a table edge instead of a band under the sky.
  const book = new THREE.Group();
  book.name = '立体书';
  book.userData.fixed = true;
  group.add(book);
  for (let i = 0; i < 6; i++) {
    const sheet = box(
      book,
      materials.page,
      0,
      -0.12 - i * 0.09,
      -18,
      104.5 - i * 0.06,
      0.085,
      111.5 - i * 0.06,
    );
    sheet.castShadow = false;
  }
  box(book, materials.cover, 0, -0.7, -18, 110, 0.16, 117);
  const table = new THREE.Mesh(
    new THREE.PlaneGeometry(330, 330).rotateX(-Math.PI / 2),
    materials.table,
  );
  table.name = '桌面';
  table.position.set(0, -0.79, -18);
  table.receiveShadow = true;
  book.add(table);

  const ridge = new THREE.Group();
  ridge.name = '山坡与林线';
  ridge.userData.foldEach = true;
  group.add(ridge);
  // Three backdrop cards stand at the back of the page, the way a pop-up book
  // stacks its scenery; the scalloped top edge reads as a tree line.
  const ridges = [
    { z: -64, color: '#a6c9d2', height: 23, bumps: 1.1 },
    { z: -55, color: '#7aa55f', height: 15, bumps: 1.5 },
    { z: -46, color: '#6d9a4f', height: 9, bumps: 1.2 },
  ];
  for (const [i, card] of ridges.entries()) {
    const base = new THREE.Color(card.color);
    const positions = [],
      colors = [],
      indices = [];
    const steps = 120;
    for (let s = 0; s <= steps; s++) {
      const x = -51 + (102 * s) / steps;
      const crest =
        card.height *
        (0.6 + 0.4 * Math.sin(x * 0.07 + i * 1.7) ** 2) *
        Math.max(0, 1 - (Math.abs(x) / 56) ** 2.4) ** 0.5;
      const top = crest + card.bumps * Math.abs(Math.sin(x * 1.7 + i * 2.1));
      positions.push(x, -0.6, card.z, x, top, card.z);
      const low = base.clone().multiplyScalar(0.8);
      const high = base.clone().multiplyScalar(1.05);
      colors.push(low.r, low.g, low.b, high.r, high.g, high.b);
      if (s < steps) {
        const a = s * 2;
        indices.push(a, a + 2, a + 1, a + 1, a + 2, a + 3);
      }
    }
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
    geometry.setAttribute('color', new THREE.Float32BufferAttribute(colors, 3));
    geometry.setIndex(indices);
    geometry.computeVertexNormals();
    const backdrop = new THREE.Mesh(geometry, materials.card);
    backdrop.name = `远山纸板${i + 1}`;
    backdrop.receiveShadow = true;
    // the backdrops stand at the far edge of the page, so they fall forward
    backdrop.userData.foldDir = 1;
    ridge.add(backdrop);
  }

  const trunks = [],
    crowns = [],
    needles = [],
    pebbles = [],
    tufts = [];
  const bark = ['#6a5741', '#7a6549', '#8a7457', '#948066'];
  // Lush garden foliage: saturated greens with light and dark notes for depth.
  const canopies = ['#4f7d3c', '#5c8d46', '#689a52', '#47723a', '#79a75c', '#5f8b44'];
  // Trees are cut from card: a trunk strip plus crossed crown cards. Every card
  // is flat, so the whole wood reads as paper rather than as modelled volumes.
  function tree(x, z, height, kind = 'broad') {
    const y = terrainY(x, z);
    const width = height * 0.09;
    trunks.push(
      item([x, y - 0.05, z], [width, height * 0.6, width], pick(bark), [0, rng() * 6, 0]),
    );
    if (kind === 'pine') {
      const span = height * 0.36;
      needles.push(item([x, y, z], [span, height * 0.96, span], pick(canopies), [0, rng() * 6, 0]));
      return;
    }
    const size = height * between(0.3, 0.4);
    for (let j = 0; j < 4; j++) {
      const angle = j * 2.399 + rng();
      const off = between(0.04, 0.2) * height;
      const wide = size * between(0.85, 1.2);
      crowns.push(
        item(
          [x + Math.cos(angle) * off, y + height * between(0.52, 0.8), z + Math.sin(angle) * off],
          [wide, size * between(0.7, 0.95), wide],
          pick(canopies),
          [0, rng() * 6, between(-0.12, 0.12)],
        ),
      );
    }
  }
  // Near trees frame the entrance and the treehouse; rows behind the site form an irregular woodland edge.
  tree(-15, 12, 8);
  tree(14, -5.5, 11, 'pine');
  tree(16, -10, 12, 'pine');
  tree(29.6, 15.4, 7);
  tree(18, 15, 8);
  tree(-22.5, -8.5, 8.8);
  for (let i = 0; i < 93; i++) {
    const x = between(-46, 46),
      z = between(-42, -21);
    const height = between(3.4, 8);
    if (x > -7 && x < 19 && z > -30) continue;
    const besidePetYard =
      x > PET_YARD_AT[0] - 6 && x < PET_YARD_AT[0] + 6 && z > PET_YARD_AT[1] - 7;
    tree(
      x,
      besidePetYard ? PET_YARD_AT[1] - 13 - (z - PET_YARD_AT[1]) * 0.5 : z,
      height,
      i % 3 === 0 ? 'pine' : 'broad',
    );
  }
  for (const side of [-1, 1])
    for (let i = 0; i < 29; i++) {
      const x = side * between(20, 34),
        z = between(-22, 22);
      // The flower garden takes the clearing behind the east fence.
      if (side > 0 && x < 28.6 && z > -0.6 && z < 15.6) continue;
      tree(x, z, between(3.5, 8.6), i % 4 === 0 ? 'pine' : 'broad');
    }

  const landmarks = new Map(
    FARM_CONFIG.landmarks.map((site) => {
      const node = new THREE.Group();
      node.name = site.title;
      node.userData = { type: 'landmark', ...site };
      node.position.set(site.at[0], terrainY(...site.at), site.at[1]);
      group.add(node);
      return [site.id, node];
    }),
  );
  const library = createReferenceModelSet({ woodMap: wood });
  function place(parent, id, x, z, angle = 0, options, lift = 0, scale = 1) {
    const model = library.create(id, options);
    model.position.set(
      x - parent.position.x,
      terrainY(x, z) - parent.position.y + lift,
      z - parent.position.z,
    );
    model.rotation.y = angle;
    model.scale.setScalar(scale);
    parent.add(model);
  }
  function fence(parent, points) {
    const model = library.create('railFence', {
      points: points.map(([x, z]) => [
        x - parent.position.x,
        terrainY(x, z) - parent.position.y,
        z - parent.position.z,
      ]),
    });
    parent.add(model);
  }
  const entrance = landmarks.get('entrance');
  place(entrance, 'entranceGate', ...entrance.userData.at);
  place(landmarks.get('shed'), 'entranceCabin', -13, 11.7, 1.31);
  for (const area of FARM_REFERENCE_AREAS) {
    const parent = area.landmark ? landmarks.get(area.landmark) : group;
    for (const placement of area.objects) place(parent, ...placement);
    for (const points of area.fences ?? []) fence(parent, points);
  }
  const petPanels = new THREE.Group();
  petPanels.name = '蓝白围栏';
  petPanels.userData.foldEach = true;
  landmarks.get('pets').add(petPanels);
  for (let i = 0; i < 18; i++) {
    box(
      petPanels,
      i % 2 ? materials.panelPale : materials.panelBlue,
      -5.42,
      0.9,
      -5.85 + i * 0.6,
      0.07,
      1.8,
      0.56,
    );
  }
  // Plants beside the later vegetable and treehouse zones use the same model library.
  for (const [x, z, height, angle] of [
    [4.2, 8, 3.15, 0.3],
    [5.3, 13, 2.2, 1.1],
    [11, 1, 2.6, 0.5],
    [11.7, -1, 3.2, 0.8],
    [15, -12, 3.6, 2.1],
    [17.2, 14.4, 2.4, 0.6],
    [20.2, 14.6, 2.0, 1.2],
  ]) {
    place(group, 'banana', x, z, angle, { height });
  }
  const house = landmarks.get('treehouse');
  for (const x of [-1.35, 1.35])
    for (const z of [-1, 1]) {
      farmRod(house, materials.weathered, [x, -0.12, z], [x * 0.92, 2.08, z], 0.12);
      farmRod(house, materials.weathered, [x, 0.4, z], [x * 0.86, 1.96, -z], 0.048);
    }
  // Heavy platform beams and cross bracing, as on the real stilt cabin.
  for (const z of [-1, 1]) box(house, materials.weatheredDark, 0, 1.86, z * 0.98, 3.9, 0.2, 0.18);
  for (const x of [-1.46, 1.46]) box(house, materials.weatheredDark, x, 1.86, 0, 0.18, 0.2, 3.1);
  for (const x of [-1.35, 1.35]) {
    farmRod(house, materials.weatheredDark, [x, 0.18, -1], [x * 0.92, 1.84, 1], 0.05);
    farmRod(house, materials.weatheredDark, [x, 1.84, -1], [x * 0.92, 0.18, 1], 0.05);
  }
  // Sacks and a tarp-covered load stored under the cabin.
  for (const [x, z, s] of [
    [-0.55, 0.35, 0.46],
    [-0.1, 0.62, 0.38],
    [0.4, 0.4, 0.42],
  ]) {
    const sack = new THREE.Mesh(clumpGeo, materials.sack);
    sack.position.set(x, 0.3 + s * 0.3, z);
    sack.scale.set(s * 1.15, s * 0.82, s);
    sack.rotation.set(0.1, x, -0.08);
    sack.castShadow = sack.receiveShadow = true;
    house.add(sack);
  }
  const load = new THREE.Mesh(clumpGeo, materials.tarp);
  load.position.set(0.62, 0.46, -0.35);
  load.scale.set(0.72, 0.5, 0.62);
  load.rotation.set(0.06, -0.5, 0.05);
  load.castShadow = load.receiveShadow = true;
  house.add(load);
  box(house, materials.weathered, 0, 1.98, 0.19, 3.7, 0.24, 2.93);
  for (let i = 0; i < 25; i++) {
    const x = -1.4 + i * 0.115;
    box(
      house,
      i % 4 === 0 ? materials.weathered : materials.weatheredDark,
      x,
      3.02,
      -1.04,
      0.11,
      1.97,
      0.11,
    );
    if (i < 11 || i > 16)
      box(
        house,
        i % 4 === 0 ? materials.weathered : materials.weatheredDark,
        x,
        3.02,
        1.04,
        0.11,
        1.97,
        0.11,
      );
    else box(house, materials.weathered, x, 3.86, 1.04, 0.11, 0.26, 0.11);
  }
  for (const x of [-1.46, 1.46])
    for (let i = 0; i < 17; i++) {
      const z = -1 + i * 0.125;
      if (i > 5 && i < 11 && x > 0) {
        box(house, materials.weatheredDark, x, 2.43, z, 0.11, 0.78, 0.12);
        box(house, materials.weathered, x, 3.79, z, 0.11, 0.38, 0.12);
      } else box(house, materials.weatheredDark, x, 3.02, z, 0.11, 1.97, 0.12);
    }
  box(house, materials.shade, 0, 2.7, -0.58, 2.78, 1.26, 0.035);
  for (const s of [-1, 1])
    box(house, materials.weathered, s * 0.92, 4.14, -0.04, 1.99, 0.11, 2.92).rotation.z = -s * 0.23;
  for (let i = 0; i < 10; i++)
    box(house, materials.weatheredDark, 1.04, 0.19 + i * 0.19, 3.78 - i * 0.255, 0.86, 0.08, 0.29);
  for (const x of [0.57, 1.5]) {
    farmRod(house, materials.weathered, [x, 0.04, 3.87], [x, 1.9, 1.39], 0.065);
    farmRod(house, materials.weatheredDark, [x, 0.53, 3.73], [x, 2.48, 1.43], 0.031);
  }
  function picnic(parent, x, z, s = 1) {
    box(parent, materials.white, x, 0.68 * s, z, 1.34 * s, 0.09 * s, 0.75 * s);
    for (const dx of [-0.48, 0.48]) {
      box(parent, materials.white, x + dx * s, 0.35 * s, z, 0.095 * s, 0.68 * s, 0.75 * s);
    }
    for (const dz of [-0.65, 0.65])
      box(parent, materials.white, x, 0.39 * s, z + dz * s, 1.42 * s, 0.09 * s, 0.25 * s);
  }
  function umbrella(parent, x, z, s) {
    const pole = new THREE.Mesh(
      new THREE.CylinderGeometry(0.033, 0.045, 2.42 * s, 8),
      materials.wood,
    );
    pole.position.set(x, 1.21 * s, z);
    pole.castShadow = true;
    parent.add(pole);
    const top = new THREE.Mesh(
      new THREE.ConeGeometry(1.28 * s, 0.34 * s, 8, 1, true),
      materials.yellow,
    );
    top.position.set(x, 2.35 * s, z);
    top.castShadow = true;
    parent.add(top);
    picnic(parent, x, z, s);
  }
  umbrella(house, -2.9, 2.45, 0.92);
  umbrella(house, 3.1, 2.55, 1.02);

  const garden = landmarks.get('garden');
  const gardenOrigin = garden.position;
  const gardenBeds = createFlowerBeds();
  for (const [bx, bz, w, l, angle] of [
    [0.15, 0, 4.2, 2.4, 0.1],
    [0.8, -3.06, 5, 1.9, 0.18],
    [2.2, 2.55, 3.35, 1.52, -0.14],
    [-0.5, -5.15, 2.9, 1.46, 0.16],
  ]) {
    const bed = new THREE.Group();
    bed.position.set(bx, 0.03, bz);
    bed.rotation.y = angle;
    garden.add(bed);
    const perimeter = (a) => 1 + 0.071 * Math.sin(a * 3 + bx) + 0.044 * Math.sin(a * 5 + bz);
    const bedGeometry = new THREE.CylinderGeometry(1, 1, 0.21, 36);
    const edge = bedGeometry.getAttribute('position');
    for (let i = 0; i < edge.count; i++) {
      const x = edge.getX(i),
        z = edge.getZ(i),
        radius = perimeter(Math.atan2(z, x));
      edge.setX(i, x * radius);
      edge.setZ(i, z * radius);
    }
    bedGeometry.computeVertexNormals();
    const soil = new THREE.Mesh(bedGeometry, materials.soil);
    soil.scale.set(w / 2, 1, l / 2);
    soil.receiveShadow = true;
    bed.add(soil);
    const edging = [],
      vegetables = [];
    for (let i = 0; i < 36; i++) {
      const a = (i / 36) * Math.PI * 2,
        r = between(0.11, 0.23);
      edging.push(
        item(
          [Math.cos(a) * w * 0.51 * perimeter(a), 0.06, Math.sin(a) * l * 0.51 * perimeter(a)],
          [r * 1.23, r * 0.68, r],
          pick(['#b3a184', '#c2b191', '#97886a', '#a2937a']),
          [rng(), rng() * 6, rng()],
        ),
      );
    }
    batch(bed, '圆石菜畦边', stoneGeo, materials.rocks, edging);
    for (let z = -l / 2 + 0.36; z < l / 2 - 0.27; z += 0.39)
      for (let x = -w / 2 + 0.36; x < w / 2 - 0.25; x += 0.34) {
        if ((x / (w * 0.47)) ** 2 + (z / (l * 0.47)) ** 2 > 1) continue;
        const d = between(0.17, 0.32);
        for (let k = 0; k < 5; k++)
          vegetables.push(
            item([x, 0.16, z], [d * 0.8, d, d], ['#879553', '#666f37', '#a0aa6e'][k % 3], [
              between(-0.55, 0.18),
              k * 2.4 + rng(),
              0,
            ]),
          );
        if (rng() > 0.67) {
          const cos = Math.cos(angle),
            sin = Math.sin(angle);
          createFlowerPlant(gardenBeds, {
            kind: 'daisy',
            x: gardenOrigin.x + bx + x * cos + z * sin,
            y: gardenOrigin.y + 0.32,
            z: gardenOrigin.z + bz - x * sin + z * cos,
            size: between(0.046, 0.062),
            color: pick(['#f5d84a', '#fff6d8', '#f2b93f']),
            coreColor: '#c98f22',
            yaw: rng() * 6,
            tilt: between(-0.2, 0.4),
            stem: between(0.05, 0.1),
            stemColor: '#4e7a3b',
            leafCount: 2,
            leafSize: between(0.05, 0.07),
            rng,
          });
        }
      }
    batch(bed, '菜叶', leafGeo, materials.leaves, vegetables);
  }

  // The garden is backed by a green corrugated perimeter wall with a white-framed
  // stall opening, and by a blue-and-white panel fence further out.
  const wallZ = -8.2;
  for (let i = 0; i < 16; i++) {
    const x = 1.6 + i * 0.4;
    box(garden, materials.panelGreen, x, 1.02, wallZ, 0.36, 2.04, 0.08);
  }
  for (const x of [1.5, 4.1, 7.9])
    box(garden, materials.panelPale, x, 1.02, wallZ, 0.17, 2.1, 0.13);
  box(garden, materials.panelPale, 3.4, 1.28, wallZ + 0.07, 2.2, 0.11, 0.13);
  box(garden, materials.panelPale, 3.4, 0.56, wallZ + 0.07, 2.2, 0.11, 0.13);
  for (const x of [2.3, 4.5])
    box(garden, materials.panelPale, x, 0.92, wallZ + 0.07, 0.11, 0.84, 0.13);
  box(garden, materials.shade, 3.4, 0.92, wallZ - 0.04, 2.04, 0.74, 0.06);
  for (let i = 0; i < 14; i++) {
    const x = 1.0 + i * 0.6;
    box(
      garden,
      i % 2 ? materials.panelPale : materials.panelBlue,
      x,
      0.86,
      wallZ - 2.4,
      0.56,
      1.72,
      0.07,
    );
  }
  const pots = [];
  const potBeds = createFlowerBeds();
  const potTones = ['#ff8fb0', '#fff4f6', '#f7d64a', '#c98fd0'];
  for (let i = 0; i < 24; i++) {
    const x = -7.0 + i * 0.58,
      z = 4.2;
    pots.push(item([x, 0.12, z], [0.2, 0.24, 0.2], '#9a6b4c', [0, rng() * 6, 0]));
    for (let k = 0; k < 7; k++) {
      const angle = rng() * 6.28,
        r = between(0.02, 0.13);
      createFlowerPlant(potBeds, {
        kind: 'daisy',
        x: gardenOrigin.x + x + Math.cos(angle) * r,
        y: gardenOrigin.y + 0.33 + between(0.01, 0.08),
        z: gardenOrigin.z + z + Math.sin(angle) * r,
        size: between(0.05, 0.072),
        color: pick(potTones),
        coreColor: '#e3ae33',
        yaw: rng() * 6.28,
        tilt: between(-0.25, 0.4),
        stem: between(0.04, 0.1),
        stemColor: '#4e7a3b',
        leafCount: 2,
        leafSize: between(0.05, 0.08),
        rng,
      });
    }
  }
  batch(garden, '花盆', crownGeo, materials.rocks, pots).userData.fold = 'pop';
  batchFlowers(
    garden,
    potBeds,
    materials,
    [gardenOrigin.x, gardenOrigin.y, gardenOrigin.z],
    '盆栽',
  );

  // The new footage walks along a rustic rail fence into a flower garden:
  // white mounds, a magenta mat, scarlet and orange clusters and yellow daisies
  // in the grass, closed by a bright green corrugated shed.
  const flowerLandmark = landmarks.get('flowerGarden');
  const flowerOrigin = flowerLandmark.position.toArray();
  const flowerLocal = (x, z, height = 0) => [
    x - flowerOrigin[0],
    terrainY(x, z) - flowerOrigin[1] + height,
    z - flowerOrigin[2],
  ];
  createFlowerGarden({
    parent: flowerLandmark,
    materials,
    origin: flowerOrigin,
    terrainY,
    rng,
    between,
    pick,
  });
  fence(flowerLandmark, [
    [16.4, 2.9],
    [20.2, 2.1],
    [24, 1.7],
    [27.3, 1.6],
  ]);
  fence(flowerLandmark, [
    [16.4, 2.9],
    [16.8, 6.4],
    [17.2, 9.8],
    [17.6, 13.2],
  ]);
  const shedZ = 14.4;
  for (let i = 0; i < 13; i++) {
    const x = 21.3 + i * 0.4;
    box(flowerLandmark, materials.panelBright, ...flowerLocal(x, shedZ, 1.1), 0.36, 2.2, 0.08);
  }
  for (const x of [21.1, 25.5])
    box(
      flowerLandmark,
      materials.panelPale,
      ...flowerLocal(x, shedZ + 0.07, 1.1),
      0.17,
      2.26,
      0.13,
    );
  for (const y of [0.62, 1.35])
    box(
      flowerLandmark,
      materials.panelPale,
      ...flowerLocal(23.3, shedZ + 0.07, y),
      2.2,
      0.11,
      0.13,
    );
  for (const x of [22.4, 24.2])
    box(
      flowerLandmark,
      materials.panelPale,
      ...flowerLocal(x, shedZ + 0.07, 0.95),
      0.11,
      0.84,
      0.13,
    );
  box(flowerLandmark, materials.shade, ...flowerLocal(23.3, shedZ - 0.04, 0.95), 2.04, 0.74, 0.06);
  box(flowerLandmark, materials.shade, ...flowerLocal(23.8, shedZ, 2.26), 5.5, 0.13, 0.62);
  box(
    flowerLandmark,
    materials.panelBright,
    ...flowerLocal(26.5, shedZ - 0.26, 1.1),
    0.09,
    2.2,
    0.52,
  );
  // A teal pot stands in the magenta mat, as in the clip.
  const tealPot = new THREE.Mesh(clumpGeo, materials.panelBlue);
  tealPot.position.set(...flowerLocal(19.9, 9.3, 0.16));
  tealPot.scale.set(0.25, 0.27, 0.25);
  tealPot.castShadow = true;
  flowerLandmark.add(tealPot);
  // An invisible pad lets visitors open the garden card from anywhere in it.
  const flowerHit = new THREE.Mesh(
    new THREE.CircleGeometry(5.4, 32).rotateX(-Math.PI / 2),
    new THREE.MeshBasicMaterial({ visible: false }),
  );
  flowerHit.position.set(...flowerLocal(19.9, 8.2, 0.16));
  flowerHit.userData.fixed = true;
  flowerLandmark.add(flowerHit);

  const clearing = landmarks.get('meadow');
  const hit = new THREE.Mesh(
    new THREE.CircleGeometry(5.1, 32).rotateX(-Math.PI / 2),
    new THREE.MeshBasicMaterial({ visible: false }),
  );
  hit.position.y = 0.12;
  hit.userData.fixed = true;
  clearing.add(hit);
  for (const [x, z] of [
    [5.3, 1.6],
    [10.4, -0.8],
    [12.9, 1.8],
    [16.4, 5],
  ]) {
    for (let i = 0; i < 8; i++) {
      const xx = x + between(-0.5, 0.55),
        zz = z + i * 0.34,
        r = between(0.15, 0.37);
      pebbles.push(
        item(
          [xx, terrainY(xx, zz) + r * 0.16, zz],
          [r * 1.3, r * 0.72, r],
          pick(['#aca084', '#a09477', '#827963', '#beae8d']),
          [rng(), rng() * 6, rng()],
        ),
      );
    }
  }
  for (let i = 0; i < 16000; i++) {
    const x = between(-23, 24),
      z = between(-21, 24);
    const route = groundDistance(x, z, ROUTES);
    if (
      route < 0.32 ||
      (x > 6 && x < 13 && z > -9 && z < -3) ||
      (x > -15.8 && x < -10.1 && z > 9.7 && z < 13.9)
    )
      continue;
    const s = between(0.06, 0.15) * (x > -5 && x < 4 && z > -6 && z < 10 ? 0.8 : 1);
    tufts.push(
      item(
        [x, terrainY(x, z) - 0.017, z],
        [s, s * between(0.74, 1.8), s],
        pick(['#5fa040', '#76b84e', '#4f9238', '#86c25a', '#69aa46', '#7fbb52']),
        [0, rng() * 6, 0],
      ),
    );
  }
  const grassGeo = new THREE.BufferGeometry();
  grassGeo.setAttribute(
    'position',
    new THREE.Float32BufferAttribute(
      [
        -0.35, 0, 0, 0.28, 0, 0, -0.08, 1, 0, 0, 0, -0.28, 0, 0, 0.34, 0.27, 1, 0.14, 0.08, 0, 0.15,
        0.52, 0, 0.1, 0.68, 0.78, 0.29,
      ],
      3,
    ),
  );
  grassGeo.computeVertexNormals();
  // Scattered flower patches turn the lawn into a tended garden. Every bloom
  // carries its own petals, core and stem instead of a coloured blob.
  const lawnBeds = createFlowerBeds();
  const flowerTones = ['#f5c832', '#fff4dc', '#ff8fb0', '#c98fd0', '#ff9a4d', '#f26d6d'];
  for (const [cx, cz, radius, count] of [
    [1.6, 9.4, 2.4, 22],
    [-4.2, 13.2, 2.1, 16],
    [-15.6, 3.2, 2.6, 20],
    [4.6, -0.4, 1.8, 14],
    [-2.6, -4.2, 1.6, 12],
    [14.8, 3.6, 2.2, 18],
    [-7.4, 18.2, 2.4, 18],
    [17.2, -3.4, 2.0, 16],
    [-17.4, -12.6, 2.2, 16],
    [2.4, -20.4, 2.4, 18],
    [-17.6, -16.7, 1.6, 14],
  ]) {
    for (let i = 0; i < count; i++) {
      const angle = rng() * Math.PI * 2,
        r = radius * Math.sqrt(rng());
      const x = cx + Math.cos(angle) * r,
        z = cz + Math.sin(angle) * r;
      if (groundDistance(x, z, ROUTES) < 0.6) continue;
      const stem = between(0.12, 0.24);
      createFlowerPlant(lawnBeds, {
        kind: 'daisy',
        x,
        y: terrainY(x, z) + stem,
        z,
        size: between(0.046, 0.072),
        color: pick(flowerTones),
        coreColor: '#e3ae33',
        yaw: rng() * 6,
        tilt: between(-0.2, 0.4),
        stem,
        stemColor: pick(['#5f8f3c', '#79a75c']),
        leafCount: 2,
        leafColor: pick(['#5f8f3c', '#79a75c']),
        leafSize: between(0.055, 0.085),
        rng,
      });
    }
  }
  batchFlowers(group, lawnBeds, materials, [0, 0, 0], '草地');
  // 微风：草根固定，草尖按高度平方摆动；一阵阵的风从西南方向扫过草坪。
  const wind = { value: 0 };
  const paperCompile = materials.grass.onBeforeCompile;
  materials.grass.onBeforeCompile = (shader, renderer) => {
    paperCompile?.(shader, renderer);
    shader.uniforms.uWindTime = wind;
    shader.vertexShader =
      'uniform float uWindTime;\n' +
      shader.vertexShader.replace(
        '#include <begin_vertex>',
        `#include <begin_vertex>
      vec3 windRoot = vec3(0.0);
      #ifdef USE_INSTANCING
        windRoot = instanceMatrix[3].xyz;
      #endif
      float windTip = clamp(position.y, 0.0, 1.0);
      float gust = sin(uWindTime * 0.9 + windRoot.x * 0.18 + windRoot.z * 0.12) * 0.5 + 0.5;
      float flutter = sin(uWindTime * 2.3 + windRoot.x * 1.7 + windRoot.z * 1.3);
      float sway = (gust * 0.7 + flutter * 0.3) * windTip * windTip;
      transformed.x += sway * 0.18;
      transformed.z += sway * 0.1;`,
      );
  };
  materials.grass.customProgramCacheKey = () => 'farm-grass-wind';
  const lawnBlades = batch(group, '草地与路边杂草', grassGeo, materials.grass, tufts, false);
  lawnBlades.onBeforeRender = () => {
    wind.value = performance.now() / 1000;
  };
  batch(group, '围栏木桩与枝干', trunkCardGeometry(), materials.cut, trunks);
  batch(group, '近景阔叶树冠', crownCardGeometry(), materials.cut, crowns);
  batch(group, '针叶林', pineCardGeometry(), materials.cut, needles);
  batch(group, '路边及花畦石块', stoneGeo, materials.rocks, pebbles).userData.fold = 'skip';

  return {
    group,
    interactables: [...landmarks.values()],
    materials,
  };
}
