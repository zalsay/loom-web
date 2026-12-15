import * as THREE from 'three';

// Matte cardstock for the whole farm: no specular at all, a paper fibre grain
// that sticks to each piece, wrapped diffuse so a card never falls to black,
// and warm back-lit translucency through thin card.
export const paperUniforms = {
  // 1 / grain scale, tooth (fine grain), cloud (broad mottling), normal strength
  uPaperFibre: { value: new THREE.Vector4(0.42, 0.13, 0.1, 0.3) },
  // wrap, translucency
  uPaperLight: { value: new THREE.Vector4(0.3, 0.3, 0, 0) },
  uPaperTransTint: { value: new THREE.Color('#ffb478') },
};

const PARS = /* glsl */ `
uniform vec4 uPaperFibre;
uniform vec4 uPaperLight;
uniform vec3 uPaperTransTint;
varying vec3 vPaperPos;
float paperHash( vec3 p ) {
  p = fract( p * 0.3183099 + vec3( 0.1, 0.17, 0.23 ) );
  p *= 17.0;
  return fract( p.x * p.y * p.z * ( p.x + p.y + p.z ) );
}
float paperNoise( vec3 x ) {
  vec3 i = floor( x );
  vec3 f = fract( x );
  f = f * f * ( 3.0 - 2.0 * f );
  return mix(
    mix( mix( paperHash( i ), paperHash( i + vec3( 1.0, 0.0, 0.0 ) ), f.x ),
      mix( paperHash( i + vec3( 0.0, 1.0, 0.0 ) ), paperHash( i + vec3( 1.0, 1.0, 0.0 ) ), f.x ), f.y ),
    mix( mix( paperHash( i + vec3( 0.0, 0.0, 1.0 ) ), paperHash( i + vec3( 1.0, 0.0, 1.0 ) ), f.x ),
      mix( paperHash( i + vec3( 0.0, 1.0, 1.0 ) ), paperHash( i + vec3( 1.0, 1.0, 1.0 ) ), f.x ), f.y ),
    f.z );
}
`;

// Same contract as three's lights_lambert_pars_fragment, with the diffuse term
// wrapped around the terminator and a glow for light arriving from behind.
const LIGHT = /* glsl */ `
varying vec3 vViewPosition;
struct LambertMaterial {
  vec3 diffuseColor;
  float specularStrength;
};
void RE_Direct_Lambert( const in IncidentLight directLight, const in vec3 geometryPosition, const in vec3 geometryNormal, const in vec3 geometryViewDir, const in vec3 geometryClearcoatNormal, const in LambertMaterial material, inout ReflectedLight reflectedLight ) {
  float dotNL = dot( geometryNormal, directLight.direction );
  float wrapped = saturate( ( dotNL + uPaperLight.x ) / ( 1.0 + uPaperLight.x ) );
  reflectedLight.directDiffuse += wrapped * directLight.color * BRDF_Lambert( material.diffuseColor );
  float through = saturate( - dotNL ) * uPaperLight.y;
  reflectedLight.directDiffuse += through * directLight.color * uPaperTransTint * BRDF_Lambert( material.diffuseColor );
}
void RE_IndirectDiffuse_Lambert( const in vec3 irradiance, const in vec3 geometryPosition, const in vec3 geometryNormal, const in vec3 geometryViewDir, const in vec3 geometryClearcoatNormal, const in LambertMaterial material, inout ReflectedLight reflectedLight ) {
  reflectedLight.indirectDiffuse += irradiance * BRDF_Lambert( material.diffuseColor );
}
#define RE_Direct RE_Direct_Lambert
#define RE_IndirectDiffuse RE_IndirectDiffuse_Lambert
`;

const FIBRE = /* glsl */ `
{
  // the fine tooth is faded out with distance: past a few metres it only aliases
  float near = 1.0 / ( 1.0 + dot( vViewPosition, vViewPosition ) * 0.0009 );
  vec3 fibreAt = vPaperPos * uPaperFibre.x;
  float tooth = paperNoise( fibreAt * 9.0 );
  float cloud = paperNoise( fibreAt * 1.7 + 11.0 );
  diffuseColor.rgb *= 1.0 + ( tooth - 0.5 ) * uPaperFibre.y * near + ( cloud - 0.5 ) * uPaperFibre.z;
}
`;

const GRAIN = /* glsl */ `
{
  float near = 1.0 / ( 1.0 + dot( vViewPosition, vViewPosition ) * 0.0009 );
  vec3 grainAt = vPaperPos * uPaperFibre.x * 9.0;
  vec3 grain = vec3( paperNoise( grainAt ), paperNoise( grainAt + 31.7 ), paperNoise( grainAt + 67.3 ) ) - 0.5;
  normal = normalize( normal + grain * uPaperFibre.w * near );
}
`;

/**
 * A cardstock material. Takes the same options as MeshLambertMaterial; the
 * paper shading is patched in, so maps, vertex colours, instancing, alpha test
 * and both sides all keep working.
 */
export function paperMaterial(options = {}) {
  const material = new THREE.MeshLambertMaterial(options);
  material.onBeforeCompile = (shader) => {
    Object.assign(shader.uniforms, paperUniforms);
    shader.vertexShader = shader.vertexShader
      .replace('#include <common>', '#include <common>\nvarying vec3 vPaperPos;')
      .replace('#include <begin_vertex>', '#include <begin_vertex>\nvPaperPos = transformed;');
    shader.fragmentShader = shader.fragmentShader
      .replace('#include <common>', `#include <common>\n${PARS}`)
      .replace('#include <lights_lambert_pars_fragment>', LIGHT)
      .replace('#include <color_fragment>', `#include <color_fragment>\n${FIBRE}`)
      .replace('#include <normal_fragment_begin>', `#include <normal_fragment_begin>\n${GRAIN}`);
  };
  material.customProgramCacheKey = () => 'paper';
  return material;
}
