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
const { createFarmScene } = await import('../web/scene/garden-scene.js');
const { flowerGeometries } = await import('../web/scene/garden-flowers.js');

function dispose(farm) {
  const resources = new Set(Object.values(farm.materials));
  farm.group.traverse((object) => {
    if (object.geometry) resources.add(object.geometry);
    const materials = Array.isArray(object.material) ? object.material : [object.material];
    for (const material of materials) if (material) resources.add(material);
  });
  for (const resource of resources) {
    for (const value of Object.values(resource)) if (value?.isTexture) value.dispose();
  }
  for (const resource of resources) resource.dispose();
}

test('a flower head is a ring of petals with a separate pollen core', () => {
  const { daisy, zinnia, core, stem } = flowerGeometries();
  assert.ok(daisy.getAttribute('position').count > 300, 'the daisy carries a ring of petals');
  assert.ok(zinnia.getAttribute('position').count > daisy.getAttribute('position').count);
  assert.ok(core.getAttribute('position').count > 20);
  assert.ok(stem.getAttribute('position').count > 6);
  daisy.computeBoundingBox();
  const size = daisy.boundingBox.getSize(new THREE.Vector3());
  assert.ok(size.z > size.x * 0.8, 'the petals spread sideways');
  assert.ok(size.y < size.z * 0.6, 'the petals stay close to the flower plane');
});

test('the flower garden is built from hundreds of individual blooms', () => {
  const farm = createFarmScene();
  try {
    const garden = farm.interactables.find((node) => node.userData.id === 'flowerGarden');
    assert.ok(garden, 'the flower garden is a landmark');
    const petals = garden.getObjectByName('花田花瓣');
    const doubles = garden.getObjectByName('花田重瓣花瓣');
    const cores = garden.getObjectByName('花田花心');
    const stems = garden.getObjectByName('花田花茎');
    const leaves = garden.getObjectByName('花田花叶');
    assert.ok(petals.isInstancedMesh);
    assert.ok(petals.count > 400, 'the white mounds and magenta mat carry hundreds of blooms');
    assert.ok(doubles.count > 100, 'the scarlet and orange clusters carry their own blooms');
    assert.equal(cores.count, petals.count, 'every daisy has a pollen core');
    assert.ok(stems.count > 300);
    assert.ok(leaves.count > 500);
  } finally {
    dispose(farm);
  }
});

test('the lawn and the pots keep their flowers as real blooms', () => {
  const farm = createFarmScene();
  try {
    assert.equal(farm.group.getObjectByName('草地花丛'), undefined, 'the old blobs are gone');
    const lawn = farm.group.getObjectByName('草地花瓣');
    assert.ok(lawn.isInstancedMesh);
    assert.ok(lawn.count > 150, 'the lawn keeps its scattered flowers');
    const pots = farm.interactables
      .find((node) => node.userData.id === 'garden')
      .getObjectByName('盆栽花瓣');
    assert.ok(pots.isInstancedMesh);
    assert.ok(pots.count >= 24 * 5);
  } finally {
    dispose(farm);
  }
});
