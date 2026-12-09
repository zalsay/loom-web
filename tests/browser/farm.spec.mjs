import { test, expect } from '@playwright/test';

test.use({ reducedMotion: 'reduce' });

async function rendered(page) {
  await page.evaluate(
    () => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))),
  );
}

async function openFarm(page, url = '/garden.html') {
  await page.goto(url);
  await expect(page.locator('#canvas-container canvas')).toBeVisible();
  await expect(page.locator('#scene-loading')).toBeHidden();
  await rendered(page);
}

// 导览面板默认收起，交互前先展开。
async function expandGuide(page) {
  const toggle = page.locator('#panel-toggle');
  await toggle.click();
  await expect(toggle).toHaveAttribute('aria-expanded', 'true');
  await expect(page.locator('#farm-panel-body')).toBeVisible();
}

test('video landmarks and camera views are available without simulated records', async ({
  page,
}, testInfo) => {
  const errors = [];
  page.on('pageerror', (error) => errors.push(error.message));
  await openFarm(page);
  await expandGuide(page);
  await page.screenshot({ path: testInfo.outputPath('farm-overview.png') });
  for (const name of [
    '木门入口',
    '中央草地',
    '架高木屋',
    '石边菜畦',
    '花园',
    '遮阳棚',
    '淡绿坡顶屋',
    '宠物围栏',
    '外侧草坪',
  ]) {
    const button = page.getByRole('button', { name, exact: true });
    await button.click();
    await expect(page.locator('#info-card')).toBeVisible();
    await expect(page.locator('#card-title')).toHaveText(name);
    await expect(button).toHaveAttribute('aria-pressed', 'true');
  }
  await expect(page.getByText(/3m×3m|土壤湿度|共用控制室/)).toHaveCount(0);
  for (const view of ['plan', 'overview']) {
    const button = page.locator(`[data-view="${view}"]`);
    await button.click();
    await expect(button).toHaveAttribute('aria-pressed', 'true');
    await expect(page.locator('#info-card')).toBeHidden();
  }
  expect(errors).toEqual([]);
});

test('only the selected region shows an outlined fold button', async ({ page }) => {
  await page.setViewportSize({ width: 800, height: 600 });
  await openFarm(page);
  const visibleControls = page.locator('.region-fold-button:visible');
  await expect(visibleControls).toHaveCount(0);
  await expandGuide(page);
  const canopy = page.getByRole('button', { name: '遮阳棚', exact: true });
  await canopy.click();
  const fold = page.getByRole('button', { name: '折叠遮阳棚', exact: true });
  await expect(fold).toBeVisible();
  await expect(visibleControls).toHaveCount(1);
  await expect(fold).toHaveCSS('background-color', 'rgba(245, 246, 233, 0.65)');
  await expect(fold).toHaveCSS('border-top-style', 'solid');
  await fold.press('Enter');
  const unfold = page.getByRole('button', { name: '展开遮阳棚', exact: true });
  await expect(unfold).toBeFocused();
  await expect(unfold).toHaveAttribute('aria-expanded', 'false');
  await expect(unfold).toHaveCSS('background-color', 'rgba(245, 246, 233, 0.65)');
  await expect(page.locator('#card-title')).toHaveText('遮阳棚');
  await page.getByRole('button', { name: '宠物围栏', exact: true }).click();
  await expect(page.getByRole('button', { name: '折叠宠物围栏', exact: true })).toBeVisible();
  await expect(unfold).toBeHidden();
  await expect(visibleControls).toHaveCount(1);
  await canopy.click();
  await unfold.click();
  await expect(fold).toHaveAttribute('aria-expanded', 'true');
  await page.getByRole('button', { name: '从上面看' }).click();
  await expect(visibleControls).toHaveCount(0);
});

test('the paper lens keeps fine detail sharp even at a distance', async ({ page }) => {
  await page.route('**/paper-lens-test', (route) =>
    route.fulfill({
      contentType: 'text/html',
      body: '<script type="importmap">{"imports":{"three":"/vendor/three.module.js"}}</script>',
    }),
  );
  await page.goto('/paper-lens-test');
  const contrasts = await page.evaluate(async () => {
    const THREE = await import('three');
    const { createPaperPost } = await import('/js/paper-post.js');
    const renderer = new THREE.WebGLRenderer({ preserveDrawingBuffer: true });
    renderer.setSize(180, 120);
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera(45, 1.5, 0.1, 100);
    const stripe = new THREE.PlaneGeometry(1, 1);
    const dark = new THREE.MeshBasicMaterial({ color: '#22352a' });
    const light = new THREE.MeshBasicMaterial({ color: '#e4e1b3' });
    const rows = [
      { distance: 4, y: -0.65 },
      { distance: 40, y: 6.5 },
    ];
    for (const { distance, y } of rows) {
      const width = distance * 0.017;
      for (let i = 0; i < 52; i++) {
        const mesh = new THREE.Mesh(stripe, i % 2 ? light : dark);
        mesh.position.set((i - 25.5) * width, y, -distance);
        mesh.scale.set(width, distance * 0.19, 1);
        scene.add(mesh);
      }
    }
    const post = createPaperPost({ renderer, scene, camera });
    post.setSize(180, 120);
    post.render();
    const canvas = document.createElement('canvas');
    canvas.width = 180;
    canvas.height = 120;
    const ctx = canvas.getContext('2d');
    ctx.drawImage(renderer.domElement, 0, 0);
    const contrasts = rows.map(({ distance, y }) => {
      const { y: screenY } = new THREE.Vector3(0, y, -distance).project(camera);
      const row = ctx.getImageData(60, Math.floor((1 - screenY) * 60), 60, 1).data;
      let contrast = 0;
      for (let x = 4; x < row.length; x += 4) contrast += Math.abs(row[x] - row[x - 4]);
      return contrast / 59;
    });
    renderer.dispose();
    return contrasts;
  });
  expect(contrasts[0]).toBeGreaterThan(60);
  expect(contrasts[1]).toBeGreaterThan(60);
});

test('returning to daylight restores the rendered scene after dusk and night', async ({ page }) => {
  await openFarm(page);
  await expandGuide(page);
  const canvas = page.locator('#canvas-container canvas');
  async function pixels() {
    const png = (await canvas.screenshot()).toString('base64');
    return page.evaluate(async (bytes) => {
      const image = new Image();
      image.src = 'data:image/png;base64,' + bytes;
      await image.decode();
      const sample = document.createElement('canvas');
      sample.width = 48;
      sample.height = 32;
      const ctx = sample.getContext('2d');
      ctx.drawImage(image, 0, 0, 48, 32);
      return [...ctx.getImageData(0, 0, 48, 32).data];
    }, png);
  }
  const daylight = await pixels();
  const difference = (actual) =>
    actual.reduce((sum, value, i) => sum + Math.abs(value - daylight[i]), 0) / actual.length;
  for (const light of ['dusk', 'night']) {
    await page.locator('#select-light').selectOption(light);
    await rendered(page);
    expect(difference(await pixels())).toBeGreaterThan(4);
  }
  await page.locator('#select-light').selectOption('day');
  await rendered(page);
  expect(difference(await pixels())).toBeLessThan(0.15);
});

test('mobile garden fills the screen and swaps the guide for a landmark card', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await openFarm(page);
  const canvas = page.locator('#canvas-container canvas');
  const toggle = page.locator('#panel-toggle');
  const card = page.locator('#info-card');
  expect(await canvas.boundingBox()).toEqual({ x: 0, y: 0, width: 390, height: 844 });
  await expandGuide(page);
  expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(390);
  await page.getByRole('button', { name: '石边菜畦', exact: true }).click();
  await expect(page.locator('#card-title')).toHaveText('石边菜畦');
  await expect(toggle).toHaveAttribute('aria-expanded', 'false');
  const cardBox = await card.boundingBox();
  const guideBox = await page.locator('#farm-panel').boundingBox();
  expect(cardBox.y + cardBox.height).toBeLessThan(guideBox.y);
  expect(guideBox.height).toBeGreaterThanOrEqual(44);
  const fold = page.getByRole('button', { name: '折叠石边菜畦' });
  await expect(fold).toBeVisible();
  expect((await fold.boundingBox()).width).toBeGreaterThanOrEqual(44);
  await fold.click();
  const unfold = page.getByRole('button', { name: '展开石边菜畦' });
  await expect(unfold).toHaveAttribute('aria-expanded', 'false');
  await expandGuide(page);
  await expect(card).toBeHidden();
  await openFarm(page, '/garden.html?embedded=1');
  await expect(page.locator('.region-fold-button')).toHaveCount(0);
  await expect(page.locator('.hud-panel')).toBeHidden();
  await expect(page.locator('.top-bar')).toBeHidden();
  expect(await canvas.boundingBox()).toEqual({ x: 0, y: 0, width: 390, height: 844 });
});

test('dragging orbits without selecting and clicking a visible landmark opens its card', async ({
  page,
}) => {
  await openFarm(page);
  const canvas = page.locator('#canvas-container canvas');
  const bounds = await canvas.boundingBox();
  const x = bounds.x + bounds.width / 2,
    y = bounds.y + bounds.height / 2;
  const treehouse = page.getByRole('button', { name: '架高木屋' });
  await treehouse.click();
  await page.locator('#card-close').click();
  await rendered(page);
  await page.mouse.move(x, y);
  await page.mouse.down();
  await page.mouse.move(x + 85, y + 30, { steps: 8 });
  await page.mouse.up();
  await expect(page.locator('#info-card')).toBeHidden();
  await treehouse.click();
  await page.locator('#card-close').click();
  await rendered(page);
  await page.mouse.click(x, y);
  await expect(page.locator('#card-title')).toHaveText('架高木屋');
  await expect(page.locator('#info-card')).toBeVisible();
});

test('the garden title and guide use the new public name', async ({ page }) => {
  await openFarm(page);
  await expect(page).toHaveTitle('织界 · 漫花园');
  await expect(page.getByRole('heading', { level: 1 })).toHaveText('织界 · 漫花园');
  await expect(page.getByRole('heading', { level: 2 })).toHaveText('逛逛漫花园');
});

test('the bottom pills match the brand pill height without overlapping', async ({ page }) => {
  await page.goto('/garden.html');
  for (const width of [1440, 641, 390]) {
    await page.setViewportSize({ width, height: 844 });
    const brand = await page.locator('.brand-badge').boundingBox();
    const guide = await page.locator('#farm-panel').boundingBox();
    const hint = await page.locator('.hint-pill').boundingBox();
    expect(guide.height).toBeCloseTo(brand.height, 0);
    if (width > 640) {
      expect(hint.height).toBeCloseTo(brand.height, 0);
      expect(guide.y).toBeCloseTo(hint.y, 0);
      expect(guide.x + guide.width).toBeLessThan(hint.x);
    } else {
      expect(hint).toBeNull();
    }
  }
  await expect(page.locator('#farm-panel-body')).toBeHidden();
  const title = await page.getByRole('heading', { level: 2 }).boundingBox();
  await page.mouse.click(title.x + title.width / 2, title.y + title.height / 2);
  await expect(page.locator('#farm-panel-body')).toBeVisible();
});

test('the guide panel starts collapsed and toggles open and closed', async ({ page }) => {
  await openFarm(page);
  const panel = page.locator('#farm-panel');
  const toggle = page.locator('#panel-toggle');
  const body = page.locator('#farm-panel-body');
  await expect(panel).toHaveClass(/is-collapsed/);
  await expect(body).toBeHidden();
  await expect(toggle).toHaveAttribute('aria-expanded', 'false');
  await expect(toggle).toHaveAccessibleName('展开漫花园导览');
  await toggle.click();
  await expect(panel).not.toHaveClass(/is-collapsed/);
  await expect(body).toBeVisible();
  await expect(toggle).toHaveAttribute('aria-expanded', 'true');
  await expect(toggle).toHaveAccessibleName('收起漫花园导览');
  await toggle.click();
  await expect(panel).toHaveClass(/is-collapsed/);
  await expect(body).toBeHidden();
  await expect(toggle).toHaveAttribute('aria-expanded', 'false');
});
