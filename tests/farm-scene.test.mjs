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
const { createFarmScene, FARM_CONFIG } = await import('../web/scene/farm-scene.js');
const { FARM_REFERENCE_AREAS } = await import('../web/scene/farm-reference-layout.js');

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
    assert.ok(worldPosition('petGate').z > worldPosition('brickRing').z);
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
