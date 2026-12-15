import * as THREE from 'three';
import { paperMaterial } from './paper.js';

// Microduck（Pollen Robotics 开源双足鸭子机器人），用真机 STL 网格和运动学层级搭建。
// 数据由 tools/build-microduck.py 生成到 web/assets/microduck/。
// 真机约 0.13 m 高，放大到约 1 m；MuJoCo 的 Z 轴朝上、+X 朝前，这里转换成 Y 轴朝上、面朝 -Z，脚底在 y = 0。
const SCALE = 8; // 初始放大倍数，加载后会按 TARGET_HEIGHT 重新缩放
const TARGET_HEIGHT = 1.01;
const BASE = new URL('../assets/microduck/', import.meta.url);

export function createMicroduck() {
  const mat = (color) => paperMaterial({ color, flatShading: true });
  const M = {
    white: mat(0xf1efe8),
    black: mat(0x23262a),
    orange: mat(0xf0722e),
    yellow: mat(0xf6c33a),
  };
  const colorOf = (mesh) => {
    // 眼睛：外圈镜头座橙色，中间镜头白色。
    if (/^m12_lens_holder/.test(mesh)) return M.orange;
    if (/^lens/.test(mesh)) return M.white;
    // 面板上的眼眶也是橙色，和外圈镜头座连成一圈。
    if (/^noenoeil/.test(mesh)) return M.orange;
    if (/^(xl330|face_part|neck_pitch|trunk_base)/.test(mesh)) return M.black;
    if (/^sole_/.test(mesh)) return M.yellow;
    if (/^(foot_|ankle_|jaw|soft_mouth|bottom_head_shell)/.test(mesh)) return M.orange;
    return M.white;
  };

  const root = new THREE.Group();
  root.name = 'Microduck';
  root.visible = false;
  const body = new THREE.Group();
  root.add(body);

  const shadow = new THREE.Mesh(
    new THREE.CircleGeometry(0.32, 14).rotateX(-Math.PI / 2),
    new THREE.MeshBasicMaterial({
      color: 0x000000,
      transparent: true,
      opacity: 0.2,
      depthWrite: false,
    }),
  );
  shadow.position.y = 0.012;
  root.add(shadow);

  const J = {};
  let wantVisible = true;
  let ready = false;

  async function load() {
    const [manifest, buffer] = await Promise.all([
      fetch(new URL('parts.json', BASE)).then((r) => r.json()),
      fetch(new URL('parts.bin', BASE)).then((r) => r.arrayBuffer()),
    ]);
    const geos = {};
    for (const [name, m] of Object.entries(manifest.meshes)) {
      const q = new Int16Array(buffer, m.offset, m.count);
      const p = new Float32Array(m.count);
      for (let i = 0; i < m.count; i++)
        p[i] = ((q[i] + 32768) / 65535) * m.size[i % 3] + m.min[i % 3];
      const g = new THREE.BufferGeometry();
      g.setAttribute('position', new THREE.BufferAttribute(p, 3));
      g.computeVertexNormals();
      geos[name] = g;
    }

    const outer = new THREE.Group();
    outer.rotation.y = Math.PI / 2; // MuJoCo +X（前）转到 -Z
    outer.scale.setScalar(SCALE);
    const zUp = new THREE.Group();
    zUp.rotation.x = -Math.PI / 2; // Z 朝上转成 Y 朝上
    outer.add(zUp);
    const quat = (q) => new THREE.Quaternion(q[1], q[2], q[3], q[0]);
    const frames = {};
    for (const b of manifest.bodies) {
      const frame = new THREE.Group();
      frame.position.fromArray(b.pos);
      frame.quaternion.copy(quat(b.quat));
      (b.parent ? frames[b.parent] : zUp).add(frame);
      const joint = new THREE.Group(); // 关节绕局部 Z 轴转
      frame.add(joint);
      frames[b.name] = joint;
      if (b.joint) J[b.joint] = joint;
      for (const g of b.geoms) {
        const mesh = new THREE.Mesh(geos[g.mesh], colorOf(g.mesh));
        mesh.position.fromArray(g.pos);
        mesh.quaternion.copy(quat(g.quat));
        mesh.castShadow = true;
        joint.add(mesh);
      }
    }
    body.add(outer);
    // 按实际包围盒缩放到原来的高度（约 1.01 m），脚底贴地。
    outer.updateMatrixWorld(true);
    let box = new THREE.Box3().setFromObject(outer);
    outer.scale.multiplyScalar(TARGET_HEIGHT / (box.max.y - box.min.y));
    outer.updateMatrixWorld(true);
    box = new THREE.Box3().setFromObject(outer);
    outer.position.y = -box.min.y;
    ready = true;
    root.visible = wantVisible;
  }
  if (typeof fetch === 'function' && typeof window !== 'undefined') {
    load().catch((err) => console.error('Microduck 模型加载失败', err));
  }

  // 走路动画：两腿交替迈步、屈膝，脚掌保持水平；身体左右晃、轻微起伏，头点一下。
  // 左右腿的关节轴是镜像的，所以右腿取反号。
  const SIDES = [
    { hip: 'left_hip_pitch', knee: 'left_knee', ankle: 'left_ankle', sign: 1 },
    { hip: 'right_hip_pitch', knee: 'right_knee', ankle: 'right_ankle', sign: -1 },
  ];
  let phase = 0;
  let amp = 0;
  function update(speed, dt) {
    const target = Math.min(Math.abs(speed), 1);
    amp += (target - amp) * (1 - Math.exp(-dt / 0.15));
    if (amp > 0.01) phase += dt * (5 + 3 * target);
    if (!ready) return;
    const s = Math.sin(phase);
    SIDES.forEach((leg, i) => {
      const w = i ? -s : s;
      const hip = w * 0.45 * amp;
      const knee = -Math.max(0, w) * 0.8 * amp;
      J[leg.hip].rotation.z = hip * leg.sign;
      J[leg.knee].rotation.z = knee * leg.sign;
      J[leg.ankle].rotation.z = -(hip + knee) * leg.sign;
    });
    body.rotation.z = s * 0.07 * amp;
    body.position.y = Math.abs(Math.cos(phase)) * 0.02 * amp;
    if (J.head_pitch) J.head_pitch.rotation.z = Math.sin(phase * 2) * 0.04 * amp;
  }

  return {
    group: root,
    update,
    setVisible(value) {
      wantVisible = value;
      root.visible = value && ready;
    },
  };
}
