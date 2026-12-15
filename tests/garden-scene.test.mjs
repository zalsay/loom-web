import test from 'node:test';
import assert from 'node:assert/strict';
import { register } from 'node:module';

const vendor = new URL('../web/vendor/three.module.js', import.meta.url).href;
register(
  `data:text/javascript,${encodeURIComponent(`
  export async function resolve(specifier, context, next) {
    return specifier === 'three' ? { url: ${JSON.stringify(vendor)}, shortCircuit: true } : next(specifier, context);
  }
`)}`,
  import.meta.url,
);

const THREE = await import('three');
const { createFarmScene, FARM_CONFIG } = await import('../web/scene/garden-scene.js');
const { FARM_REFERENCE_AREAS } = await import('../web/scene/garden-reference-layout.js');
const { createFoldBook } = await import('../web/scene/garden-fold.js');

function dispose(farm) {
  const resources = new Set(Object.values(farm.materials));
  farm.group.traverse((o) => {
    if (o.geometry) resources.add(o.geometry);
    const materials = Array.isArray(o.material) ? o.material : [o.material];
    for (const material of materials) if (material) resources.add(material);
  });
  for (const resource of resources) {
    for (const value of Object.values(resource)) if (value?.isTexture) resources.add(value);
  }
  for (const resource of resources) resource.dispose();
}

test('farm reconstruction keeps finite geometry and the vertex data required by every material', () => {
  const farm = createFarmScene();
  try {
    let meshes = 0,
      instances = 0;
    farm.group.traverse((o) => {
      if (!o.isMesh) return;
      meshes++;
      for (const attr of Object.values(o.geometry.attributes)) {
        assert.ok(
          attr.array.every(Number.isFinite),
          `${o.name || o.parent.name}: invalid ${o.geometry.type} ${JSON.stringify(o.geometry.parameters)}`,
        );
      }
      const materials = Array.isArray(o.material) ? o.material : [o.material];
      for (const material of materials) {
        if (material.vertexColors)
          assert.ok(o.geometry.getAttribute('color'), `${o.name}: missing vertex colors`);
        if (material.map)
          assert.ok(o.geometry.getAttribute('uv'), `${o.name}: missing texture coordinates`);
      }
      if (o.isInstancedMesh) {
        instances += o.count;
        assert.ok(o.instanceMatrix.array.every(Number.isFinite));
      }
    });
    assert.ok(instances > 1000, 'repeated fine detail must use instancing');
    assert.ok(meshes < 650, `draw objects grew unexpectedly: ${meshes}`);
  } finally {
    dispose(farm);
  }
});

test('the reference site has selectable landmarks instead of fictional experimental plots', () => {
  const farm = createFarmScene();
  try {
    farm.group.updateMatrixWorld(true);
    assert.deepEqual(
      farm.interactables.map((group) => group.userData.id),
      [
        'entrance',
        'meadow',
        'treehouse',
        'garden',
        'flowerGarden',
        'canopy',
        'shed',
        'pets',
        'outerLawn',
      ],
    );
    assert.ok(farm.group.getObjectByName('山坡与林线').isGroup);
    assert.ok(farm.group.getObjectByName('主土路与步道').isMesh);
    for (const group of farm.interactables) {
      assert.equal(group.userData.type, 'landmark');
      const bounds = new THREE.Box3().setFromObject(group);
      assert.ok(!bounds.isEmpty());
      assert.ok(bounds.containsPoint(new THREE.Vector3(...group.userData.look)), group.name);
      assert.ok(!bounds.containsPoint(new THREE.Vector3(...group.userData.camera)), group.name);
    }
    assert.equal(farm.group.getObjectByName('ControlRoomHub'), undefined);
    assert.equal(farm.group.getObjectByName('Plot_1'), undefined);
  } finally {
    dispose(farm);
  }
});

test('the walk from the entrance to the outer lawn places independent objects in their own zones', () => {
  const farm = createFarmScene();
  try {
    const models = new Map();
    farm.group.traverse((node) => {
      const id = node.userData.referenceModel;
      if (!id) return;
      if (!models.has(id)) models.set(id, []);
      models.get(id).push(node);
    });
    assert.equal(models.size, 40);
    const byId = Object.fromEntries(farm.interactables.map((node) => [node.userData.id, node]));
    const worldPosition = (id) => models.get(id)[0].getWorldPosition(new THREE.Vector3());
    assert.ok(worldPosition('entranceCabin').x < worldPosition('entranceGate').x);
    assert.ok(worldPosition('entranceCabin').z > worldPosition('shadeSail').z);
    for (const id of ['petGate', 'greenBench', 'petHut', 'paleHutch'])
      assert.equal(models.get(id)[0].parent, byId.pets);
    for (const id of ['whiteTent', 'brickRing', 'coveredObject'])
      assert.equal(models.get(id)[0].parent, byId.outerLawn);
    assert.equal(models.get('poleTripod').length, 1);
    assert.ok(models.get('ropeBeam').length >= 2);
  } finally {
    dispose(farm);
  }
});

test('the path immediately behind the raised cabin has no wall across it', () => {
  const farm = createFarmScene();
  try {
    farm.group.updateMatrixWorld(true);
    const passage = new THREE.Box3(
      new THREE.Vector3(4.4, 0.45, -12.85),
      new THREE.Vector3(14.9, 2.3, -12.35),
    );
    const house = farm.interactables.find(({ userData }) => userData.id === 'treehouse');
    const blockingMeshes = house.children.filter(
      (node) => node.isMesh && new THREE.Box3().setFromObject(node).intersectsBox(passage),
    );
    assert.equal(blockingMeshes.length, 0, 'no panels, posts or window frame block the passage');
  } finally {
    dispose(farm);
  }
});

test('the whole pet enclosure continues lengthwise beyond the triangular frame', () => {
  const farm = createFarmScene();
  try {
    farm.group.updateMatrixWorld(true);
    const pets = farm.interactables.find(({ userData }) => userData.id === 'pets');
    const frame = farm.group.getObjectByName('trianglePanel').getWorldPosition(new THREE.Vector3());
    const rails = pets.children.filter(({ userData }) => userData.referenceModel === 'railFence');
    assert.equal(rails.length, 4);
    const railBounds = new THREE.Box3();
    for (const rail of rails) railBounds.expandByObject(rail);
    assert.ok(railBounds.max.z < frame.z - 2, 'the full enclosure is beyond the frame');
    assert.ok(frame.x > railBounds.min.x && frame.x < railBounds.max.x);
    const { x: width, z: length } = railBounds.getSize(new THREE.Vector3());
    assert.ok(length > width, 'the enclosure runs lengthwise');

    for (const id of ['petHut', 'paleHutch', 'petGate', 'floweringTree', 'trayRack']) {
      const model = pets.children.find(({ userData }) => userData.referenceModel === id);
      assert.ok(model, `${id} moves with the enclosure`);
      assert.ok(model.getWorldPosition(new THREE.Vector3()).z < frame.z);
    }
    const panels = farm.group.getObjectByName('蓝白围栏');
    assert.equal(panels?.parent, pets);
    assert.equal(panels.children.length, 18);
    const panelBounds = new THREE.Box3().setFromObject(panels);
    assert.ok(panelBounds.max.z < frame.z - 2, 'the blue-white panels move with the timber rails');
    assert.ok(panelBounds.getSize(new THREE.Vector3()).z > width);
  } finally {
    dispose(farm);
  }
});

test('a region folds on its hinges and reverses without moving its neighbors', () => {
  const farm = createFarmScene();
  try {
    const book = createFoldBook(farm.group);
    const [sail, secondSail] = farm.interactables
      .find(({ userData }) => userData.id === 'canopy')
      .children.filter(({ userData }) => userData.referenceModel === 'shadeSail');
    const gate = farm.group.getObjectByName('petGate');
    const route = farm.group.getObjectByName('主土路与步道');
    const [sailBase, secondBase, gateBase, routeBase] = [sail, secondSail, gate, route].map(
      (mesh) => mesh.matrix.clone(),
    );
    book.setRegionFolded('canopy', true);
    assert.equal(book.update(0.2), true);
    assert.ok(!sail.matrix.equals(sailBase));
    assert.ok(!secondSail.matrix.equals(secondBase));
    assert.ok(gate.matrix.equals(gateBase));
    assert.ok(route.matrix.equals(routeBase));
    const mid = sail.matrix.clone();
    book.setRegionFolded('canopy', false);
    assert.ok(sail.matrix.equals(mid), 'reversing starts from the current pose');
    book.update(1);
    assert.ok(sail.matrix.equals(sailBase));
    assert.ok(secondSail.matrix.equals(secondBase));
    assert.equal(book.update(1), false);

    const uprightHeight = new THREE.Box3().setFromObject(sail).getSize(new THREE.Vector3()).y;
    book.setRegionFolded('canopy', true, true);
    const foldedHeight = new THREE.Box3().setFromObject(sail).getSize(new THREE.Vector3()).y;
    assert.ok(foldedHeight < uprightHeight * 0.25, 'the folded roof lies flat against the page');
  } finally {
    dispose(farm);
  }
});

test('the raised cabin roof comes down to the page with the rest of its region', () => {
  const farm = createFarmScene();
  try {
    const house = farm.interactables.find(({ userData }) => userData.id === 'treehouse');
    const book = createFoldBook(farm.group);
    book.setRegionFolded('treehouse', true, true);
    const folded = new THREE.Box3().setFromObject(house);
    assert.ok(folded.max.y < house.position.y + 0.8);
  } finally {
    dispose(farm);
  }
});

test('regional batches stay folded when the page-opening animation finishes', () => {
  const farm = createFarmScene();
  try {
    const book = createFoldBook(farm.group);
    const flowers = farm.group.getObjectByName('花田花瓣');
    const lawn = farm.group.getObjectByName('草地花瓣');
    const before = flowers.instanceMatrix.array.slice();
    const lawnBefore = lawn.instanceMatrix.array.slice();
    const house = farm.group.getObjectByName('entranceCabin');
    const houseBase = house.matrix.clone();
    book.start();
    assert.ok(!house.matrix.equals(houseBase), 'the introductory fold still runs');
    book.setRegionFolded('flowerGarden', true, true);
    book.update(10);
    assert.notDeepEqual(flowers.instanceMatrix.array, before);
    assert.deepEqual(lawn.instanceMatrix.array, lawnBefore);
    assert.ok(house.matrix.equals(houseBase));
    book.setRegionFolded('flowerGarden', false, true);
    assert.deepEqual(flowers.instanceMatrix.array, before);
  } finally {
    dispose(farm);
  }
});

test('the entrance is centered and its adjoining timber fence stays connected', () => {
  assert.equal(FARM_CONFIG.landmarks.find(({ id }) => id === 'entrance').at[0], 0);

  const arrival = FARM_REFERENCE_AREAS.find(({ id }) => id === 'arrival');
  const [leftFence, rightFence] = arrival.fences;
  assert.equal(arrival.fences.length, 2, 'each gatepost has one continuous fence');
  assert.deepEqual(leftFence.at(-1), [-9.06, 3.7], 'retain the fence beside the cabin and bench');
  assert.deepEqual(rightFence.at(-1), [15.3, 13.2], 'retain the far end of the garden boundary');

  for (const [fence, side] of [
    [leftFence, -1],
    [rightFence, 1],
  ]) {
    const [[postX, postZ], [wingX, wingZ]] = fence;
    assert.ok(
      side * (wingX - postX) > Math.abs(wingZ - postZ),
      'the fence extends away from the gate opening',
    );
    assert.ok(
      fence.every(([x]) => side * (x - postX) >= 0),
      'the fence stays outside the entry lane',
    );
    for (let i = 1; i < fence.length; i++) {
      const distance = Math.hypot(fence[i][0] - fence[i - 1][0], fence[i][1] - fence[i - 1][1]);
      assert.ok(distance <= 3.3, `oversized fence span between ${fence[i - 1]} and ${fence[i]}`);
    }
  }

  const farm = createFarmScene();
  try {
    farm.group.updateMatrixWorld(true);
    const gate = farm.group.getObjectByName('entranceGate');
    assert.ok(gate);
    const gateCenter = gate.getWorldPosition(new THREE.Vector3());
    assert.equal(gateCenter.x, 0);
    const frame = gate.getObjectByName('gate-frame');
    const posts = frame.children.filter(({ name }) => name === 'gate-post');
    assert.equal(posts.length, 2);
    for (const [post, fence] of [
      [posts[0], leftFence],
      [posts[1], rightFence],
    ]) {
      const { x, z } = post.getWorldPosition(new THREE.Vector3());
      assert.deepEqual(fence[0], [x, z]);
    }
    const camera = new THREE.PerspectiveCamera();
    camera.position.set(...FARM_CONFIG.overview.camera);
    camera.lookAt(new THREE.Vector3(...FARM_CONFIG.overview.look));
    camera.updateMatrixWorld();
    assert.ok(
      Math.abs(gateCenter.project(camera).x) < 0.01,
      'the gate is centered in the overview',
    );
  } finally {
    dispose(farm);
  }
});
