import { test, expect } from '@playwright/test';

test.use({ reducedMotion: 'reduce' });

async function rendered(page) {
  await page.evaluate(
    () => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))),
  );
}

async function openFarm(page, url = '/farm.html') {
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

test('mobile guide and full-height embedded preview fit on a narrow screen', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await openFarm(page);
  await expandGuide(page);
  expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(390);
  await page.getByRole('button', { name: '石边菜畦' }).click();
  await expect(page.locator('#card-title')).toHaveText('石边菜畦');
  await page.getByRole('button', { name: '关闭地标介绍' }).click();
  await expect(page.locator('#info-card')).toBeHidden();
  await openFarm(page, '/farm.html?embedded=1');
  await expect(page.locator('.hud-panel')).toBeHidden();
  await expect(page.locator('.top-bar')).toBeHidden();
  const bounds = await page.locator('#canvas-container canvas').boundingBox();
  expect(bounds.width).toBe(390);
  expect(bounds.height).toBe(844);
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

test('the guide panel starts collapsed and toggles open and closed', async ({ page }) => {
  await openFarm(page);
  const panel = page.locator('#farm-panel');
  const toggle = page.locator('#panel-toggle');
  const body = page.locator('#farm-panel-body');
  await expect(panel).toHaveClass(/is-collapsed/);
  await expect(body).toBeHidden();
  await expect(toggle).toHaveAttribute('aria-expanded', 'false');
  await expect(toggle).toHaveAccessibleName('展开农场导览');
  await toggle.click();
  await expect(panel).not.toHaveClass(/is-collapsed/);
  await expect(body).toBeVisible();
  await expect(toggle).toHaveAttribute('aria-expanded', 'true');
  await expect(toggle).toHaveAccessibleName('收起农场导览');
  await toggle.click();
  await expect(panel).toHaveClass(/is-collapsed/);
  await expect(body).toBeHidden();
  await expect(toggle).toHaveAttribute('aria-expanded', 'false');
});
