// deko3d_shaders.bin: the shaders compiled for the Switch's GPU, so that the console doesn't have to. Without it a first
// start compiles each one when it is first drawn, and the largest (277 KB of GLSL) takes the Switch minutes.
// variants.txt (tools/builder/shader_variants.txt) lists the forms of each shader that the game was seen to ask for, by
// the shaders' hashes and numbers; each shader is compiled as it is too.
//
// shaders: [{ name, glsl }]; tools: lib/build.js, lib/pool.js and lib/variants.js of the shader tools, and variants (the
// list's text); compilers: workers running uam. Returns { cache, compiled }.
export async function makeShaderCache(shaders, tools, compilers, progress = () => {}) {
  const { variantJobs, compileVariants, parseVariants, workerPool, uamCompile, variants } = tools;
  const { jobs, skipped } = variantJobs(parseVariants(variants), new Map(shaders.map((s) => [s.name, s.glsl])));
  if (skipped) throw new Error(`${skipped} of the listed shaders are not in this copy of the game.`);
  // the large ones first, so that no worker is left alone with one at the end
  const order = jobs.map((j) => [j.text.length, j]).sort((a, b) => b[0] - a[0]).map(([, j]) => j);
  let done = 0;
  progress(0, order.length);
  const { cache, compiled, failures } = await compileVariants(order, uamCompile(workerPool(compilers)), compilers.length,
    () => progress(++done, order.length));
  if (failures.length) throw new Error(`${failures.length} shaders could not be compiled:\n${failures.slice(0, 5).map((f) => f.error).join('\n')}`);
  return { cache, compiled };
}
