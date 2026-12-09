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
const { REFERENCE_MODEL_LABELS, createReferenceModelSet } = await import(
  '../web/scene/garden-reference-models.js'
);

test('each model can be constructed without the farm scene or a DOM', () => {
  const { create } = createReferenceModelSet();
  for (const id of Object.keys(REFERENCE_MODEL_LABELS)) {
    const model = create(id);
    assert.equal(model.parent, null);
    assert.equal(model.userData.referenceModel, id);
    assert.deepEqual(model.position.toArray(), [0, 0, 0]);
    const bounds = new THREE.Box3().setFromObject(model);
    assert.ok(!bounds.isEmpty(), `${id} has no geometry`);
    assert.ok([...bounds.min.toArray(), ...bounds.max.toArray()].every(Number.isFinite), id);
  }
  assert.throws(() => create('toString'), RangeError);
});

test('gates and signposts keep their separate parts and new placements do not move previous models', () => {
  const { create } = createReferenceModelSet();
  const entrance = create('entranceGate');
  const gateLeaf = entrance.getObjectByName('gate-leaf');
  assert.ok(gateLeaf.getObjectByName('gate-net'), 'the net stays a separate part of the leaf');
  assert.equal(
    entrance.getObjectByName('gate-frame').children.filter(({ name }) => name === 'gate-post')
      .length,
    2,
  );
  assert.ok(create('petGate').getObjectByName('pet gate leaf').children.length > 0);
  assert.equal(
    create('signCluster').children.filter((part) => part.name === 'painted direction sign').length,
    4,
  );
  const newGate = create('entranceGate', { open: 0 });
  newGate.position.set(3, 0, 0);
  assert.equal(newGate.getObjectByName('gate-leaf').rotation.y, 0);
  assert.notEqual(entrance.getObjectByName('gate-leaf').rotation.y, 0);
  assert.deepEqual(entrance.position.toArray(), [0, 0, 0]);
});
