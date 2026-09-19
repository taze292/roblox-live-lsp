import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.dirname(fileURLToPath(import.meta.url));
const temporary = mkdtempSync(path.join(tmpdir(), 'zed-highlighting-'));
const file = path.join(temporary, 'test.luau');
const regular = '[[\nlocal untouched = true\n]]';
const checked = '[[\n--!check\nlocal highlighted = true\n]]';
const equals = '[==[\r\n\t--!check\r\nreturn "hello"\r\n]==]';
const quoted = '"--!check"';
const invalid = '[[\n--!checked\nlocal untouched = true\n]]';
writeFileSync(file, [regular, checked, equals, quoted, invalid].map((value, i) => `local v${i} = ${value}`).join('\n'));
try {
  const query = (name) => execFileSync(process.argv[2] || 'tree-sitter', ['query', path.join(root, 'languages/luau', name), file, '--captures'], {
    cwd: path.join(root, 'grammars/luau'), encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'],
  });
  const injections = query('injections.scm');
  assert.equal([...injections.matchAll(/- injection\.content,/g)].length, 2);
  assert.match(injections, /local highlighted = true/);
  assert.match(injections, /return "hello"/);
  const highlights = query('highlights.scm');
  const strings = [...highlights.matchAll(/- string,.*?text: `([\s\S]*?)`/g)].map((match) => match[1]);
  for (const value of [regular, quoted, invalid]) assert.ok(strings.includes(value), `Ordinary string lost highlighting: ${value}`);
  for (const value of [checked, equals]) assert.ok(!strings.includes(value), 'Checked code inherited whole-string coloring');
  console.log('PASS: checked-string injections, equal delimiters, CRLF, ordinary strings, and directive boundaries');
} finally {
  rmSync(temporary, { recursive: true, force: true });
}
