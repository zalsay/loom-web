import * as THREE from 'three';

const VERT = /* glsl */ `
varying vec2 vUv;
void main() {
  vUv = position.xy * 0.5 + 0.5;
  gl_Position = vec4( position.xy, 0.0, 1.0 );
}
`;

const COMMON = /* glsl */ `
varying vec2 vUv;
uniform sampler2D tDepth;
uniform vec2 uNearFar;
uniform vec2 uTan;
float viewDist( float d ) {
  return ( uNearFar.x * uNearFar.y ) / ( uNearFar.y - d * ( uNearFar.y - uNearFar.x ) );
}
vec3 viewPos( vec2 uv ) {
  float dist = viewDist( texture2D( tDepth, uv ).r );
  return vec3( ( uv * 2.0 - 1.0 ) * uTan * dist, - dist );
}
`;

const AO_FRAG = /* glsl */ `
${COMMON}
uniform vec2 uTexel;
uniform vec4 uAo;  // radius (world), strength, -, -
void main() {
  vec3 p = viewPos( vUv );
  float dist = - p.z;
  vec3 dx = viewPos( vUv + vec2( uTexel.x, 0.0 ) ) - p;
  vec3 dy = viewPos( vUv + vec2( 0.0, uTexel.y ) ) - p;
  vec3 n = normalize( cross( dx, dy ) );
  if ( n.z < 0.0 ) n = - n;
  float occlusion = 0.0;
  for ( int i = 0; i < 10; i ++ ) {
    float fi = float( i );
    float angle = fi * 2.39996323;
    float ring = sqrt( ( fi + 0.5 ) / 10.0 );
    vec2 uv = vUv + vec2( cos( angle ), sin( angle ) ) * ring * uAo.x / ( dist * uTan * 2.0 );
    vec3 d = viewPos( uv ) - p;
    float len = length( d );
    occlusion += max( 0.0, dot( n, d ) / max( len, 1e-4 ) - 0.14 ) * smoothstep( uAo.x * 2.6, uAo.x * 0.4, len );
  }
  // 远处深度精度不够，AO 会量化成条纹，所以随距离淡出。
  float aoFade = 1.0 - smoothstep( 15.0, 40.0, dist );
  float ao = 1.0 - clamp( occlusion / 10.0 * uAo.y * aoFade, 0.0, 1.0 );
  gl_FragColor = vec4( ao, ao, ao, 1.0 );
}
`;

const COMPOSITE_FRAG = /* glsl */ `
${COMMON}
uniform sampler2D tScene;
uniform sampler2D tAo;
uniform vec2 uTexel;
uniform vec4 uTone;   // exposure, contrast, saturation, shadow lift
uniform vec4 uLens;   // vignette, grain, grain size, rim strength (negative = dark edge)
uniform vec3 uRimColor;
uniform vec3 uAoTint;
uniform float uAspect;
uniform float uSeed;
vec3 aces( vec3 x ) {
  return clamp( ( x * ( 2.51 * x + 0.03 ) ) / ( x * ( 2.43 * x + 0.59 ) + 0.14 ), 0.0, 1.0 );
}
vec3 toSRGB( vec3 c ) {
  return mix( c * 12.92, 1.055 * pow( max( c, vec3( 0.0 ) ), vec3( 1.0 / 2.4 ) ) - 0.055, step( 0.0031308, c ) );
}
float luma( vec3 c ) { return dot( c, vec3( 0.2126, 0.7152, 0.0722 ) ); }
float hash12( vec2 p ) {
  vec3 p3 = fract( vec3( p.xyx ) * 0.1031 );
  p3 += dot( p3, p3.yzx + 33.33 );
  return fract( ( p3.x + p3.y ) * p3.z );
}
void main() {
  float dist = viewDist( texture2D( tDepth, vUv ).r );
  vec3 col = texture2D( tScene, vUv ).rgb;
  col *= mix( uAoTint, vec3( 1.0 ), texture2D( tAo, vUv ).r );

  // the pale core of a cut card shows where this pixel sits on a depth silhouette
  vec2 ox = vec2( uTexel.x * 1.5, 0.0 );
  vec2 oy = vec2( 0.0, uTexel.y * 1.5 );
  // 二阶差分：平面（包括贴地远看的草坪）上深度线性变化，结果接近 0，
  // 只有真正的轮廓（当前像素比两侧平均更近）才会被描亮，远处不再出现成排条纹。
  float lapX = 0.5 * ( viewDist( texture2D( tDepth, vUv - ox ).r ) + viewDist( texture2D( tDepth, vUv + ox ).r ) ) - dist;
  float lapY = 0.5 * ( viewDist( texture2D( tDepth, vUv - oy ).r ) + viewDist( texture2D( tDepth, vUv + oy ).r ) ) - dist;
  float edge = max( lapX, lapY );
  // 远处深度精度不够，二阶差分也会偶尔超过阈值形成零星白线：
  // 阈值随距离放大，并在 20–40 m 之间把描边淡出。
  float step0 = 0.004 * dist * ( 1.0 + dist * 0.05 );
  float rimFade = 1.0 - smoothstep( 20.0, 40.0, dist );
  float rim = smoothstep( step0, step0 * 2.6, edge ) * abs( uLens.w ) * rimFade;
  if ( rim > 0.0 ) {
    float brightest = max( col.r, max( col.g, col.b ) );
    vec3 target = uLens.w < 0.0
      ? col * uRimColor
      : max( uRimColor * clamp( brightest * 1.7 + 0.012, 0.0, 0.95 ), col );
    col = mix( col, target, clamp( rim, 0.0, 1.0 ) );
  }

  vec2 vc = ( vUv - 0.5 ) * vec2( uAspect / 1.7778, 1.0 ) * vec2( 1.0, 1.12 );
  col *= 1.0 - uLens.x * smoothstep( 0.12, 1.25, dot( vc, vc ) * 2.4 ) * 1.25;
  col = aces( col * uTone.x );
  float l = luma( col );
  col = mix( vec3( l ), col, uTone.z );
  col = toSRGB( max( col, 0.0 ) );
  col = ( col - 0.42 ) * uTone.y + 0.42;
  col += vec3( 0.09, 0.06, 0.05 ) * uTone.w * ( 1.0 - smoothstep( 0.0, 0.45, l ) );

  vec2 gp = gl_FragCoord.xy / uLens.z;
  vec2 gi = floor( gp );
  vec2 gf = fract( gp );
  vec2 so = vec2( uSeed * 0.618, uSeed * 0.377 );
  float grain = mix(
    mix( hash12( gi + so ), hash12( gi + vec2( 1.0, 0.0 ) + so ), gf.x ),
    mix( hash12( gi + vec2( 0.0, 1.0 ) + so ), hash12( gi + vec2( 1.0, 1.0 ) + so ), gf.x ),
    gf.y ) + hash12( gl_FragCoord.xy + so * 1.7 ) * 0.5 - 0.75;
  float gl = luma( col );
  col += grain * uLens.y * 2.2 * ( 0.35 + 1.3 * sqrt( clamp( gl, 0.0, 1.0 ) ) * ( 1.0 - 0.6 * gl ) );
  gl_FragColor = vec4( col, 1.0 );
}
`;

export function createPaperPost({ renderer, scene, camera }) {
  const quad = new THREE.Mesh(
    new THREE.PlaneGeometry(2, 2),
    new THREE.ShaderMaterial({
      vertexShader: VERT,
      fragmentShader: AO_FRAG,
      uniforms: {},
      depthTest: false,
      depthWrite: false,
      toneMapped: false,
    }),
  );
  quad.frustumCulled = false;
  const postScene = new THREE.Scene();
  postScene.add(quad);
  const postCamera = new THREE.Camera();

  const shared = {
    tDepth: { value: null },
    uNearFar: { value: new THREE.Vector2(0.1, 100) },
    uTan: { value: new THREE.Vector2(1, 1) },
    uTexel: { value: new THREE.Vector2(1, 1) },
  };
  const material = (fragmentShader, uniforms) =>
    new THREE.ShaderMaterial({
      vertexShader: VERT,
      fragmentShader,
      uniforms: { ...shared, ...uniforms },
      depthTest: false,
      depthWrite: false,
      toneMapped: false,
    });
  const ao = material(AO_FRAG, { uAo: { value: new THREE.Vector4(0.55, 1.5, 0, 0) } });
  const composite = material(COMPOSITE_FRAG, {
    tScene: { value: null },
    tAo: { value: null },
    uTone: { value: new THREE.Vector4(1, 1.04, 1.05, 0.5) },
    uLens: { value: new THREE.Vector4(0.3, 0.035, 1, 0.55) },
    uRimColor: { value: new THREE.Color('#fff4dc') },
    uAoTint: { value: new THREE.Color('#6b4a3a') },
    uAspect: { value: 1 },
    uSeed: { value: 0 },
  });

  const sceneTarget = new THREE.WebGLRenderTarget(1, 1, {
    type: THREE.HalfFloatType,
    samples: 4,
    depthTexture: new THREE.DepthTexture(1, 1),
  });
  shared.tDepth.value = sceneTarget.depthTexture;
  const aoTarget = new THREE.WebGLRenderTarget(1, 1, { type: THREE.HalfFloatType });

  function setSize(width, height) {
    const w = Math.max(1, Math.floor(width));
    const h = Math.max(1, Math.floor(height));
    sceneTarget.setSize(w, h);
    aoTarget.setSize(Math.max(1, w >> 1), Math.max(1, h >> 1));
    shared.uTexel.value.set(1 / w, 1 / h);
    composite.uniforms.uAspect.value = w / h;
    composite.uniforms.uLens.value.z = Math.max(1, h / 900);
  }

  function pass(material, target) {
    quad.material = material;
    renderer.setRenderTarget(target);
    renderer.render(postScene, postCamera);
  }

  function render() {
    const tan = Math.tan(THREE.MathUtils.degToRad(camera.fov) / 2);
    shared.uNearFar.value.set(camera.near, camera.far);
    shared.uTan.value.set(tan * camera.aspect, tan);
    composite.uniforms.uSeed.value = (composite.uniforms.uSeed.value + 1) % 1024;

    renderer.setRenderTarget(sceneTarget);
    renderer.render(scene, camera);
    pass(ao, aoTarget);
    composite.uniforms.tScene.value = sceneTarget.texture;
    composite.uniforms.tAo.value = aoTarget.texture;
    pass(composite, null);
  }

  return { setSize, render };
}
