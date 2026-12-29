const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const root = path.resolve(__dirname, '..');
const clang = process.env.DIHOS_TEST_CLANG || (process.platform === 'win32' &&
  fs.existsSync('C:\\Program Files\\LLVM\\bin\\clang.exe')
  ? 'C:\\Program Files\\LLVM\\bin\\clang.exe' : 'clang');
const base = ['-target', 'wasm32-unknown-unknown', '-nostdlib', '-O1',
  '-ffreestanding', '-fno-builtin', '-Iinclude', '-Ikernel/include', '-Imesart/include'];

function build(flags) {
  const run = spawnSync(clang, [...base, ...flags], { cwd: root, stdio: 'inherit' });
  if (run.error) throw run.error;
  assert.equal(run.status, 0, 'clang must build the test');
}

function instantiate(wasm) {
  const module = new WebAssembly.Module(fs.readFileSync(path.resolve(root, wasm)));
  const env = Object.fromEntries(WebAssembly.Module.imports(module).map(({ name }) => [name, () => {
    if (name === 'terminal_capture_begin' || name === 'terminal_capture_end') return;
    if (name === 'kdir_open' || name === 'kfile_open') return -1;
    if (name === 'dihos_script_release_gui' || name === 'dihos_shell_mode_close' ||
        name === 'dihos_shell_clear_tables' ||
        name === 'kwindow_style_default') return;
    if (name === 'kwindow_ui_text_scale' || name === 'kwindow_ui_scale_i32') return 1;
    if (name === 'dihos_time_ticks' || name === 'dihos_time_monotonic_ms') return 0n;
    throw new Error('Unexpected kernel call: ' + name);
  }]));
  const { exports } = new WebAssembly.Instance(module, { env });
  return exports;
}

function run(name, files, flags = []) {
  const wasm = 'build/' + name + '.wasm';
  build([...flags, ...files,
    '-Wl,--no-entry,--import-undefined,--export=' + name + ',-z,stack-size=2097152', '-o', wasm]);
  const exports = instantiate(wasm);
  if (name === 'sac_examples') {
    for (const [i, file] of examples.entries()) {
      const rc = exports.sac_examples(i);
      const bytes = new Uint8Array(exports.memory.buffer, exports.example_output());
      const log = new TextDecoder().decode(bytes.subarray(0, bytes.indexOf(0)));
      console.log(file, rc, log);
      if (rc) process.exitCode = 1;
    }
    return;
  }
  if (name === 'sac_bench') {
    console.log("WASM runner bytes", exports.sac_runner_bytes());
    const baseline = process.argv.indexOf('--compare');
    const builds = baseline < 0 ? [exports] : [instantiate(process.argv[baseline+1]), exports];
    const names = ['startup', 'branches', 'calls', 'stream', 'device script', 'bundled example'];
    console.log('Host WASM including load, median ms', builds.length > 1 ? '(baseline, current)' : '');
    for (const [id, label] of names.entries()) {
      const samples = builds.map(() => []);
      for (let round = 0; round < 12; ++round) {
        for (let j = 0; j < builds.length; ++j) {
          const index = (round+j) % builds.length;
          const start = performance.now();
          const result = builds[index].sac_bench(id);
          const elapsed = performance.now() - start;
          assert.equal(result, 0, label + ' failed');
          if (round >= 3) samples[index].push(elapsed);
        }
      }
      const medians = samples.map(values => values.sort((a,b) => a-b)[4].toFixed(3));
      console.log(label.padEnd(18), ...medians);
    }
    return;
  }
  assert.equal(exports[name](), 0, name + ' failed at the numbered check');
  console.log('PASS ' + name);
}

fs.mkdirSync(path.join(root, 'build'), { recursive: true });
build(['-std=c11', '-c', 'kernel/kwrappers/kstring.c', '-o', 'build/terminal-tools-string.o']);
const bench = process.argv.includes('--bench');
const showcase = process.argv.includes('--examples');
const examples = ['fruit', 'signal', 'forecast', 'workers', 'score', 'lights'];
const source = name => JSON.stringify(fs.readFileSync(path.join(root, 'OS/System/Programs', name), 'utf8'));
fs.writeFileSync(path.join(root, 'build/sac_test_sources.h'),
  '#define DEVICE_BENCH ' + source('sac_bench.sac') + '\n#define SAC_EXAMPLE ' + source('sac2_example.sac') +
  '\n#define GUESSING_GAME ' + source('guessing_game.sac') + '\n');
if (showcase) {
  const entries = [...examples, 'lib/weather'].map(name => {
    const file = 'Examples/' + name + '.sac';
    return '{"0:/' + file + '", ' + source(file) + '},';
  });
  fs.writeFileSync(path.join(root, 'build/sac_examples.inc'), entries.join('\n'));
}
run(showcase ? 'sac_examples' : bench ? 'sac_bench' : 'terminal_shell_checks', ['tools/terminal_shell_tests.c', 'kernel/shell/dihos_shell.c',
  'kernel/shell/dihos_script.c', 'kernel/filesystem/dihos_path.c', 'build/terminal-tools-string.o',
  'third_party/BearSSL/src/hash/sha2small.c', 'third_party/BearSSL/src/codec/dec32be.c',
  'third_party/BearSSL/src/codec/enc32be.c'],
  [...(showcase ? ['-DSAC_EXAMPLES', '-Wl,--export=example_output'] : []), ...(bench ? ['-DSAC_BENCH', '-Wl,--export=sac_runner_bytes'] : []), '-std=c11', '-DDIHOS_TLS_MODERN=1', '-Ithird_party/BearSSL/inc', '-Ithird_party/BearSSL/src']);
if (bench || showcase) return;
run('terminal_apps_checks', ['tools/terminal_apps_tests.cpp'],
  ['-std=c++17', '-fno-exceptions', '-fno-rtti', '-Isdk/sacx/include']);
run('terminal_save_checks', ['tools/terminal_save_tests.cpp', 'build/terminal-tools-string.o'],
  ['-std=c++17', '-fno-exceptions', '-fno-rtti', '-fno-threadsafe-statics']);
run('terminal_input_checks', ['tools/terminal_input_tests.c', 'kernel/kwrappers/ktext.c',
  'build/terminal-tools-string.o'], ['-std=c11']);
