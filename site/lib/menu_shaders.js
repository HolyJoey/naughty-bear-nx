// The menus' shaders, written for the port. The game's menu library (Scaleform GFx) compiles its shaders while the game
// runs, so no file of the game holds them compiled, and shaders.js can't find them. They are simple: a colour (from a
// texture, the vertices or a constant), a fade, and one of four ways to blend. Each is known by the hash of the shader the
// game makes, which is what the renderer asks for.
//
// The colour's sources
const TEXTURE = 'texture', COLOR = 'color', CONSTANT = 'constant', PLAIN = 'plain';  // PLAIN: the vertices' colour as it is
const ALPHA_TEXTURE = 'alpha', TEXTURE_OVER_COLOR = 'over color', TWO_TEXTURES = 'two';
// How it blends: as it is, its colour times its alpha, or towards white for a multiplying blend (and both of them)
const NORMAL = 0, PREMULTIPLIED = 1, MULTIPLY = 2, MULTIPLY_PREMULTIPLIED = 3;

// hash: source, whether the second vertex colour's alpha fades it, blend
const PIXEL = {
  '2A2507D6A2D05BAE': [COLOR, 0, NORMAL], '8346E28701432F22': [COLOR, 0, PREMULTIPLIED],
  'CFF53916128D56E9': [COLOR, 0, MULTIPLY], '7E6363D62E470073': [COLOR, 0, MULTIPLY_PREMULTIPLIED],
  'B3056214D98A5341': [COLOR, 1, NORMAL], 'EA3B90226F4784E7': [COLOR, 1, PREMULTIPLIED],
  'FDD6A2BFA4449667': [COLOR, 1, MULTIPLY], '4C12DAE656F1B59B': [COLOR, 1, MULTIPLY_PREMULTIPLIED],
  'B8CB7037B914063C': [TEXTURE, 0, NORMAL], '6EC368D9EDC013D0': [TEXTURE, 0, PREMULTIPLIED],
  'CAB54DFABDFC414C': [TEXTURE, 0, MULTIPLY], '16BF1D07E4A4B458': [TEXTURE, 0, MULTIPLY_PREMULTIPLIED],
  '7CF36E41D302BBD5': [ALPHA_TEXTURE, 0, NORMAL], '7DD97AD6FD41C8C4': [ALPHA_TEXTURE, 0, PREMULTIPLIED],
  '8CAFC0AD34A7BF26': [TEXTURE_OVER_COLOR, 1, NORMAL], 'D96E75643054953F': [TEXTURE_OVER_COLOR, 1, PREMULTIPLIED],
  '00AEAFFD13033847': [TEXTURE_OVER_COLOR, 1, MULTIPLY], '81854B6B16E220A1': [TEXTURE_OVER_COLOR, 1, MULTIPLY_PREMULTIPLIED],
  '46108B7D774ACD4B': [TWO_TEXTURES, 0, NORMAL], 'DB66A7193CE9A039': [TWO_TEXTURES, 0, PREMULTIPLIED],
  '4582098F8B5CA882': [TWO_TEXTURES, 0, MULTIPLY], '8450E861B062020B': [TWO_TEXTURES, 0, MULTIPLY_PREMULTIPLIED],
  'EFD6DA608EE4BEFC': [CONSTANT, 0, NORMAL], '4FDE36EAF38F2BC4': [CONSTANT, 0, PREMULTIPLIED],
  'E75E8B4450136CB3': [PLAIN, 0, NORMAL],
};

// hash: the vertices' values passed on ([] none), and how many texture places are made from the position
const VERTEX = {
  '2C986FF34DF389BC': { pass: [], made: 1 },
  '1D1F1CFE78532CFA': { pass: ['Color0'], made: 1 },
  '2CA36F0D78036276': { pass: ['Color0', 'Color1'], made: 1 },
  'CF0960BD92024259': { pass: ['Color0', 'Color1'], made: 2 },
  '207B0B3768720339': { pass: ['TexCoord0', 'Color0'], made: 0, glyphs: true },  // letters: their colour is BGRA
  'D355831D884ACEF7': { pass: ['Color0'], made: 0, whole: true },  // a whole 4x4 matrix
};
// The vertex inputs: where the translator puts them, and their D3D usage and index
const INPUTS = { Position0: [0, 0, 0], TexCoord0: [8, 5, 0], Color0: [12, 10, 0], Color1: [13, 10, 1] };

const numbered = (n, f) => Array.from({ length: n }, (_, i) => f(i));
const SHARED = ['Normal0', 'Normal1', 'Normal2', 'Tangent0', 'Binormal0', 'Fog0', 'Position2'];
const BETWEEN = [...numbered(16, (i) => `TexCoord${i}`), 'Color0', 'Color1', ...SHARED];

export function pixelBody([source, fade, blend]) {
  const lines = [], t = (i) => `tfetch2D(TEXTURE${i}, SAMPLER${i}, iTexCoord${i}.xy, float2(0, 0))`;
  if (source === CONSTANT) lines.push('float4 c = g_C(0);');
  else if (source === TEXTURE) lines.push(`float4 c = ${t(0)};`);
  else if (source === TEXTURE_OVER_COLOR) lines.push('float4 under = iColor0;', `float4 c = renutXMul(${t(0)} - under, iColor1.zzzz) + under;`);
  else if (source === TWO_TEXTURES) lines.push(`float4 under = ${t(1)};`, `float4 c = renutXMul(${t(0)} - under, iColor1.zzzz) + under;`);
  else lines.push('float4 c = iColor0;');
  if (source === ALPHA_TEXTURE) lines.push(`c.w = renutXMul(c.w, ${t(0)}.w);`);
  if (source !== CONSTANT && source !== PLAIN) lines.push('c = renutXMul(c, g_C(2)) + g_C(3);');
  if (fade) lines.push('c.w = renutXMul(c.w, iColor1.w);');
  if (blend & MULTIPLY) lines.push('c = renutXMul(c - 1.0, c.wwww) + 1.0;');
  if (blend & PREMULTIPLIED) lines.push('c.xyz = renutXMul(c.xyz, c.www);');
  return lines;
}

function pixel(hash, spec, wrapper) {
  const [source, fade] = spec, slot = (i, kind) => {
    const m = new RegExp(`^#define (\\w+_${kind}DescriptorIndex) RENUT_SHARED_UINT\\(${(kind === 'Sampler' ? 384 : 0) + 4 * i}\\)$`, 'm').exec(wrapper);
    if (!m) throw new Error('menu shaders: the translator names its textures in another way');
    return m[1];
  };
  const centroid = { Color0: [COLOR, PLAIN, ALPHA_TEXTURE, TEXTURE_OVER_COLOR].includes(source), Color1: fade || source === TWO_TEXTURES };
  const body = pixelBody(spec).join('\n\t').replace(/(TEXTURE|SAMPLER)([01])\b/g, (_, k, i) => slot(Number(i), k === 'SAMPLER' ? 'Sampler' : 'Texture2D'));
  const textures = { [TEXTURE]: 1, [ALPHA_TEXTURE]: 1, [TEXTURE_OVER_COLOR]: 1, [TWO_TEXTURES]: 3 }[source] ?? 0;
  const constants = source === CONSTANT ? 1 : source === PLAIN ? 0 : 0xC;
  return {
    name: `ps_${hash}`,
    hlsl: `${wrapper}#ifndef __spirv__
[shader("pixel")]
#endif
void main(
	in float4 iPos : SV_Position,
${BETWEEN.map((n) => `	in ${centroid[n] ? 'centroid ' : ''}float4 i${n} : ${n.toUpperCase()},\n`).join('')}	in float2 iPointCoord : POINTCOORD,
#ifdef __spirv__
	in bool iFace : SV_IsFrontFace
#else
	in uint iFace : SV_IsFrontFace
#endif
,
	out float4 oC0 : SV_Target0)
{
	${body}
	oC0 = c;
	alphaTest(oC0.w, g_AlphaTestFunc, g_AlphaThreshold);
	banjoBlendSkip(oC0);
	oC0 = banjoTrim(oC0, 0u);
}
`,
    numbers: numbers(hash, textures, constants, []),
  };
}

function vertex(hash, { pass, made, glyphs, whole }, wrapper) {
  const inputs = ['Position0', ...['TexCoord0', 'Color0', 'Color1'].filter((n) => pass.includes(n))];
  const body = whole
    ? ['oPos = renutXMul(p.wwww, g_C(3)) + renutXMul(p.zzzz, g_C(2));', 'oPos = renutXMul(p.yyyy, g_C(1)) + oPos;', 'oPos = renutXMul(p.xxxx, g_C(0)) + oPos;']
    : ['oPos = float4(renutXDot(p, g_C(0)), renutXDot(p, g_C(1)), p.z, p.w);'];
  for (const n of pass) body.push(n === 'TexCoord0' ? 'oTexCoord0.xy = iTexCoord0.xy;' : `o${n} = i${n}${glyphs ? '.zyxw' : ''};`);
  for (let i = 0; i < made; i++) body.push(`oTexCoord${i}.x = renutXDot(p, g_C(${4 + 2 * i}));`, `oTexCoord${i}.y = renutXDot(p, g_C(${5 + 2 * i}));`);
  return {
    name: `vs_${hash}`,
    hlsl: `${wrapper}#ifndef __spirv__
[shader("vertex")]
#endif
void main(
${inputs.map((n) => `	[[vk::location(${INPUTS[n][0]})]] in float4 i${n} : ${n.toUpperCase()},\n`).join('')}	in uint iVertexId : SV_VertexID,
	in uint iInstanceId : SV_InstanceID,
	out float4 oPos : SV_Position,
${BETWEEN.map((n) => `	out float4 o${n} : ${n.toUpperCase()},\n`).join('')}	out float2 oPointCoord : POINTCOORD,
	out float oPointSize : POINTSIZE
	, out float oUserClip0 : SV_ClipDistance0
)
{
${BETWEEN.map((n) => `	o${n} = 0.0;\n`).join('')}	oPointCoord = 0.0;
	float4 p = iPosition0;
	${body.join('\n\t')}
	oUserClip0 = dot(oPos, g_UserClipPlane);
	if (g_ScreenSpace != 0)
	{
		float2 pixel = oPos.xy * g_ScreenScale + g_ScreenOffset * oPos.w;
		oPos.xy = pixel * float2(2.0, -2.0) / g_ViewportSize + float2(-1.0, 1.0) * oPos.w;
	}
	if (g_DepthRemap.x != 0.0)
		oPos.z = oPos.z * g_DepthRemap.x + oPos.w * g_DepthRemap.y;
	oPointSize = 0.0;
}
`,
    numbers: numbers(hash, 0, whole ? 0xF : [0x3, 0x33, 0xF3][made], inputs.map((n) => [INPUTS[n][1], INPUTS[n][2], 95, 0, 0, 0, 0])),
  };
}

const numbers = (hash, textures, constants, vertexInputs) => ({
  hash: BigInt(`0x${hash}`), specConstantsMask: 0, vertexFetchMemoryMask: 0, textureFetchMask: textures, shaderFlags: 0,
  memExportConstants: Array(8).fill(0), floatConstants: [constants, 0, 0, 0, 0, 0, 0, 0], vertexInputs, literals: [],
});

// translated: { name: 'ps_...' or 'vs_...', hlsl } of the game's own shaders, as the translator writes them. What comes
// before a shader's main is the translator's, the same for every plain one: ours go behind it.
export function menuShaders(translated) {
  const wrapper = (kind, mark) => {
    for (const { name, hlsl } of translated) {
      const at = name.startsWith(kind) ? hlsl.lastIndexOf(`#ifndef __spirv__\n[shader("${mark}")]`) : -1;
      if (at > 0 && (kind === 'vs_' || /specConstants=0x0\n/.test(hlsl.slice(0, 200)))) return hlsl.slice(0, at).replace(/^\/\/ pixel shader .*\n/, '');
    }
    throw new Error(`menu shaders: no ${mark} shader to take the translator's text from`);
  };
  const ps = wrapper('ps_', 'pixel'), vs = wrapper('vs_', 'vertex');
  return [...Object.entries(PIXEL).map(([h, s]) => pixel(h, s, ps)), ...Object.entries(VERTEX).map(([h, s]) => vertex(h, s, vs))];
}
