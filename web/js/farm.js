import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { createFarmScene, FARM_CONFIG } from '../scene/farm-scene.js';

const $ = (selector) => document.querySelector(selector);
const embedded = new URLSearchParams(location.search).has('embedded');
const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)');
document.body.classList.toggle('embedded', embedded);

// Midday overcast-clearing light: the reference footage keeps a saturated blue sky,
// blown-out sunlit fabric and shaded foliage that still holds detail. The old rig
// pushed sunlit surfaces to 93% luminance while crushing shaded hills to 10%.
// Garden-afternoon light: warm sun, clean blue sky and enough colour in the
// foliage to read as a tended garden rather than a dusty brown field.
const LIGHT = {
  day: {
    sky: 0x8ec6f2,
    sun: 0xfff1c9,
    top: 0xe9f4ff,
    direct: 2.3,
    ambient: 1.32,
    position: [-26, 32, 9],
  },
  dusk: {
    sky: 0xe8a882,
    sun: 0xffc27e,
    top: 0xe6d5e0,
    direct: 1.55,
    ambient: 0.95,
    position: [-31, 12, 10],
  },
  night: {
    sky: 0x24365c,
    sun: 0xbcd0ff,
    top: 0xa8bdea,
    direct: 0.38,
    ambient: 0.72,
    position: [-24, 30, 12],
  },
};

function notify(type) {
  if (embedded) parent.postMessage({ type }, location.origin);
}

function init() {
  const container = $('#canvas-container');
  const loading = $('#scene-loading');
  const card = $('#info-card');
  const rotate = $('#toggle-autorotate');
  const panel = $('#farm-panel');
  const panelToggle = $('#panel-toggle');
  const panelBody = $('#farm-panel-body');
  const panelToggleLabel = $('#panel-toggle-label');
  function setPanelCollapsed(collapsed) {
    panel.classList.toggle('is-collapsed', collapsed);
    panelBody.hidden = collapsed;
    panelToggle.setAttribute('aria-expanded', String(!collapsed));
    panelToggleLabel.textContent = collapsed ? '展开农场导览' : '收起农场导览';
  }
  panelToggle.addEventListener('click', () => {
    setPanelCollapsed(!panel.classList.contains('is-collapsed'));
  });
  // 导览面板默认收起，只留一枚展开按钮，把画面让给场景。
  setPanelCollapsed(true);
  const renderer = new THREE.WebGLRenderer({ antialias: true });
  renderer.setPixelRatio(Math.min(devicePixelRatio, 1.6));
  // Neutral keeps the garden palette saturated; ACES washed every surface grey.
  renderer.toneMapping = THREE.NeutralToneMapping;
  renderer.toneMappingExposure = 0.95;
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = THREE.PCFSoftShadowMap;
  container.appendChild(renderer.domElement);

  const scene = new THREE.Scene();
  scene.background = new THREE.Color();
  scene.fog = new THREE.FogExp2(0xbcdcf2, 0.0026);
  const camera = new THREE.PerspectiveCamera(43, 1, 0.15, 315);
  const controls = new OrbitControls(camera, renderer.domElement);
  controls.enableDamping = true;
  controls.dampingFactor = 0.12;
  controls.minDistance = 2;
  controls.maxDistance = 86;
  controls.maxPolarAngle = Math.PI / 2 - 0.045;
  controls.enabled = !embedded;
  controls.autoRotateSpeed = embedded ? 0.23 : 0.5;
  const hemi = new THREE.HemisphereLight(0xffffff, 0xc09a63, 1.32);
  const sun = new THREE.DirectionalLight();
  sun.castShadow = true;
  sun.shadow.mapSize.set(2048, 2048);
  Object.assign(sun.shadow.camera, {
    left: -33,
    right: 33,
    top: 33,
    bottom: -33,
    near: 1,
    far: 103,
  });
  sun.shadow.normalBias = 0.036;
  sun.shadow.bias = -0.00015;
  scene.add(hemi, sun);

  const farm = createFarmScene();
  scene.add(farm.group);
  const raycaster = new THREE.Raycaster(),
    mouse = new THREE.Vector2();
  let pointerStart,
    transition,
    ready = false,
    visible = true,
    opener,
    lastFrame;

  function setLight(key) {
    const light = LIGHT[key];
    scene.background.set(light.sky);
    scene.fog.color.set(light.sky);
    sun.position.fromArray(light.position);
    sun.color.set(light.sun);
    sun.intensity = light.direct;
    hemi.color.set(light.top);
    hemi.intensity = light.ambient;
    renderer.shadowMap.needsUpdate = true;
  }
  renderer.shadowMap.autoUpdate = false;
  setLight('day');
  function updateRotation() {
    controls.autoRotate = !transition && !reducedMotion.matches && (embedded || rotate.checked);
  }
  reducedMotion.addEventListener('change', updateRotation);
  rotate.addEventListener('change', updateRotation);

  function moveTo(preset, instant = reducedMotion.matches) {
    const position = new THREE.Vector3(...preset.camera);
    const target = new THREE.Vector3(...preset.look);
    if (instant) {
      transition = null;
      camera.position.copy(position);
      controls.target.copy(target);
      controls.update(0);
    } else {
      transition = {
        position,
        target,
        from: camera.position.clone(),
        fromTarget: controls.target.clone(),
        start: performance.now(),
      };
    }
    updateRotation();
  }
  moveTo(FARM_CONFIG.overview, true);
  controls.addEventListener('start', () => {
    transition = null;
    updateRotation();
  });

  function resize() {
    const width = container.clientWidth,
      height = container.clientHeight;
    if (!width || !height) return;
    camera.aspect = width / height;
    camera.zoom = Math.min(1, camera.aspect / 1.02);
    camera.updateProjectionMatrix();
    renderer.setSize(width, height, false);
  }
  window.addEventListener('resize', resize);
  resize();

  const buttons = [...document.querySelectorAll('[data-view]')];
  function pressed(button) {
    buttons.forEach((other) => {
      other.classList.toggle('active', other === button);
      other.setAttribute('aria-pressed', String(other === button));
    });
  }
  for (const button of buttons)
    button.addEventListener('click', () => {
      pressed(button);
      card.hidden = true;
      moveTo(FARM_CONFIG[button.dataset.view]);
    });
  const byId = new Map();
  function select(landmark, button) {
    opener = document.activeElement === button ? button : null;
    pressed(button);
    $('#card-title').textContent = landmark.title;
    $('#card-description').textContent = landmark.description;
    card.hidden = false;
    moveTo(landmark);
  }
  for (const site of FARM_CONFIG.landmarks) {
    const button = document.createElement('button');
    button.type = 'button';
    button.className = 'btn-ctrl';
    button.dataset.landmark = site.id;
    button.setAttribute('aria-pressed', 'false');
    button.textContent = site.title;
    button.addEventListener('click', () => select(site, button));
    buttons.push(button);
    byId.set(site.id, button);
    $('#farm-landmarks').append(button);
  }
  function closeCard() {
    card.hidden = true;
    opener?.focus({ preventScroll: true });
  }
  $('#card-close').addEventListener('click', closeCard);
  $('#select-light').addEventListener('change', (event) => setLight(event.target.value));
  document.addEventListener('keydown', (event) => {
    if (event.key === 'Escape' && !card.hidden) closeCard();
  });

  renderer.domElement.addEventListener('pointerdown', (event) => {
    pointerStart = event.button === 0 && event.isPrimary ? [event.clientX, event.clientY] : null;
  });
  renderer.domElement.addEventListener('pointermove', (event) => {
    if (
      pointerStart &&
      Math.hypot(event.clientX - pointerStart[0], event.clientY - pointerStart[1]) >= 6
    )
      pointerStart = null;
  });
  renderer.domElement.addEventListener('pointercancel', () => {
    pointerStart = null;
  });
  renderer.domElement.addEventListener('pointerup', (event) => {
    const start = pointerStart;
    pointerStart = null;
    if (embedded || !start || Math.hypot(event.clientX - start[0], event.clientY - start[1]) >= 6)
      return;
    const rect = renderer.domElement.getBoundingClientRect();
    mouse.set(
      (2 * (event.clientX - rect.left)) / rect.width - 1,
      1 - (2 * (event.clientY - rect.top)) / rect.height,
    );
    raycaster.setFromCamera(mouse, camera);
    const hit = raycaster.intersectObjects(farm.interactables, true)[0];
    if (!hit) return;
    let object = hit.object;
    while (object && object.userData.type !== 'landmark') object = object.parent;
    if (object) select(object.userData, byId.get(object.userData.id));
  });

  window.addEventListener('message', (event) => {
    if (!embedded || event.source !== parent || event.origin !== location.origin) return;
    if (event.data?.type === 'loom-world-visibility') visible = Boolean(event.data.visible);
    if (event.data?.type === 'loom-world-mode') controls.enabled = Boolean(event.data.interactive);
  });
  function animate(time) {
    requestAnimationFrame(animate);
    const dt = lastFrame === undefined ? 0 : Math.min((time - lastFrame) / 1000, 0.05);
    lastFrame = time;
    if ((!visible && ready) || document.hidden) return;
    if (transition) {
      const p = Math.min(Math.max(0, (time - transition.start) / 720), 1);
      const ease = 1 - (1 - p) ** 3;
      camera.position.lerpVectors(transition.from, transition.position, ease);
      controls.target.lerpVectors(transition.fromTarget, transition.target, ease);
      if (p === 1) {
        transition = null;
        updateRotation();
      }
    }
    controls.update(dt);
    renderer.render(scene, camera);
    if (!ready) {
      ready = true;
      loading.hidden = true;
      notify('loom-world-ready');
    }
  }
  requestAnimationFrame(animate);
}

try {
  init();
} catch (error) {
  console.error(error);
  $('#scene-loading').textContent = '暂时无法打开三维场景，请刷新页面再试。';
  notify('loom-world-error');
}
