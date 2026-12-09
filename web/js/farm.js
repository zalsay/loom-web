import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { createFarmScene, FARM_CONFIG } from '../scene/farm-scene.js';
import { createFoldBook } from '../scene/farm-fold.js';
import { createPaperPost } from './paper-post.js';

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
  const compact = matchMedia('(max-width: 640px)');
  function setPanelCollapsed(collapsed) {
    const returnFocus = collapsed && panelBody.contains(document.activeElement);
    panel.classList.toggle('is-collapsed', collapsed);
    panelBody.hidden = collapsed;
    panelToggle.setAttribute('aria-expanded', String(!collapsed));
    panelToggleLabel.textContent = collapsed ? '展开漫花园导览' : '收起漫花园导览';
    if (returnFocus) panelToggle.focus({ preventScroll: true });
  }
  panelToggle.addEventListener('click', () => {
    const collapsed = !panelBody.hidden;
    if (!collapsed && compact.matches) card.hidden = true;
    setPanelCollapsed(collapsed);
  });
  compact.addEventListener('change', ({ matches }) => {
    if (matches && !card.hidden) setPanelCollapsed(true);
  });
  // 导览面板默认收起，只留一枚展开按钮，把画面让给场景。
  setPanelCollapsed(true);
  const renderer = new THREE.WebGLRenderer({ antialias: true });
  renderer.setPixelRatio(Math.min(devicePixelRatio, 1.6));
  // The paper lens tone maps and grades the linear HDR frame itself.
  renderer.toneMapping = THREE.NoToneMapping;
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
  // The page opens like a pop-up book: everything lies flat and swings up.
  const fold = createFoldBook(farm.group);
  const post = createPaperPost({ renderer, scene, camera });
  const bufferSize = new THREE.Vector2();
  const raycaster = new THREE.Raycaster(),
    mouse = new THREE.Vector2();
  let pointerStart,
    transition,
    ready = false,
    visible = true,
    selectedRegionId,
    opener,
    lastFrame;

  const regionControls = [];
  if (!embedded) {
    const bounds = new THREE.Box3();
    for (const region of farm.interactables) {
      const { id, title, look } = region.userData;
      bounds.setFromObject(region);
      const anchor = new THREE.Vector3(...look);
      anchor.y = Math.min(bounds.max.y + 0.45, look[1] + 2.1);
      const button = document.createElement('button');
      button.type = 'button';
      button.className = 'region-fold-button';
      button.hidden = true;
      button.innerHTML = `<svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
        <path d="M5 19h14" />
        <path class="region-fold-arrow" d="M12 4v11m-4-4 4 4 4-4" />
      </svg>`;
      let folded = false;
      function label() {
        button.title = `${folded ? '展开' : '折叠'}${title}`;
        button.setAttribute('aria-label', button.title);
        button.setAttribute('aria-expanded', String(!folded));
      }
      label();
      button.addEventListener('click', () => {
        folded = !folded;
        label();
        fold.setRegionFolded(id, folded, reducedMotion.matches);
        renderer.shadowMap.needsUpdate = true;
      });
      container.appendChild(button);
      regionControls.push({ id, anchor, button });
    }
  }
  const projected = new THREE.Vector3();
  function positionRegionControls() {
    const width = container.clientWidth;
    const height = container.clientHeight;
    const size = compact.matches ? 44 : 34;
    for (const { id, anchor, button } of regionControls) {
      if (id !== selectedRegionId) {
        button.hidden = true;
        continue;
      }
      projected.copy(anchor).project(camera);
      const x = Math.round(((projected.x + 1) * width) / 2);
      const y = Math.round(((1 - projected.y) * height) / 2);
      const left = x - size / 2;
      const top = y - size - 4;
      button.hidden =
        projected.z < -1 ||
        projected.z > 1 ||
        left < 1 ||
        left + size > width - 1 ||
        top < 0 ||
        y > height;
      if (!button.hidden) button.style.transform = `translate(${left}px, ${top}px)`;
    }
  }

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
    renderer.getDrawingBufferSize(bufferSize);
    post.setSize(bufferSize.x, bufferSize.y);
  }
  window.addEventListener('resize', resize);
  resize();

  const buttons = [...document.querySelectorAll('[data-view]')];
  function pressed(button) {
    selectedRegionId = button.dataset.landmark;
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
    if (compact.matches) setPanelCollapsed(true);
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
    const focusTarget = panelBody.hidden && opener ? panelToggle : opener;
    focusTarget?.focus({ preventScroll: true });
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
    const elapsed = lastFrame === undefined ? 0 : (time - lastFrame) / 1000;
    const dt = Math.min(elapsed, 0.05);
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
    // the opening keeps its own clock so a slow first frame cannot skip it
    if (fold.update(Math.min(elapsed, 0.1))) renderer.shadowMap.needsUpdate = true;
    post.render();
    if (regionControls.length) positionRegionControls();
    if (!ready) {
      ready = true;
      loading.hidden = true;
      notify('loom-world-ready');
    }
  }
  if (!reducedMotion.matches) fold.start();
  requestAnimationFrame(animate);
}

try {
  init();
} catch (error) {
  console.error(error);
  $('#scene-loading').textContent = '暂时无法打开三维场景，请刷新页面再试。';
  notify('loom-world-error');
}
