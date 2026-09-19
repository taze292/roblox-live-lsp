import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import fs from 'node:fs/promises';
const root = path.dirname(fileURLToPath(import.meta.url));
const require = createRequire(path.join(root, '../code/package.json'));
const { build } = require('esbuild');
const dist = path.join(root, 'dist');
await fs.mkdir(dist, { recursive: true });
await build({
  entryPoints: [path.join(root, 'bridge/main.mjs')],
  outfile: path.join(dist, 'bridge.cjs'),
  bundle: true, platform: 'node', format: 'cjs', target: 'node22',
  nodePaths: [path.join(root, '../code/node_modules')],
  alias: {
    vscode: path.join(root, 'bridge/editor.mjs'),
    'vscode-languageclient/node': path.join(root, 'bridge/editor.mjs'),
  },
});
await fs.copyFile(path.join(root, '../code/Connect.luau'), path.join(dist, 'Connect.luau'));
await fs.copyFile(path.join(root, '../../scripts/globalTypes.d.luau'), path.join(dist, 'globalTypes.d.luau'));
if (process.argv[2]) {
  const binary = path.resolve(process.argv[2]);
  const target = path.join(dist, process.platform === 'win32' ? 'server.exe' : 'server');
  await fs.copyFile(binary, target);
  if (process.platform !== 'win32') await fs.chmod(target, 0o755);
}
console.log(`Zed bridge built in ${dist}`);
