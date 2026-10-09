const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { execFileSync } = require('node:child_process');

const root = path.resolve(__dirname, '..');
const source = fs.readFileSync(path.join(root, 'src/luau-lsp/editors/code/Connect.luau'), 'utf8');
const start = source.indexOf('local function ExpandHierarchy(');
const end = source.indexOf('\ntask.spawn(function()', start);
assert.ok(start >= 0 && end > start);
const namesStart = source.indexOf('local function JsonSafeName(');
const namesEnd = source.indexOf('\nlocal function MaterializeTree(', namesStart);
const pathStart = source.indexOf('local function GetInstancePath(');
const pathEnd = source.indexOf('\nlocal function QueueBytecode(', pathStart);
const entryStart = source.indexOf('local entry = {');
const entryEnd = source.indexOf('\n\t\t\t\t\tlocal entryBytes', entryStart);
assert.ok(namesStart >= 0 && namesEnd > namesStart && pathStart >= 0 && pathEnd > pathStart && entryStart >= 0 && entryEnd > entryStart);
const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'executor-query-'));
try {
  const test = path.join(directory, 'test.luau');
  fs.writeFileSync(test, `
local sessionActive, BytecodeEnabled = true, false
local materializedInstances, completeChildren = {}, {}
local updates = {}
local task = { wait = function() end }
${source.slice(namesStart, namesEnd)}
${source.slice(pathStart, pathEnd)}
local function QueueBytecode() error("unexpected bytecode request") end
local function SendToServer(update) table.insert(updates, update) end
local function node(id, parent)
    local inst = { id = id, Name = id, ClassName = "Folder", Parent = parent, children = {} }
    function inst:GetDebugId() return self.id end
    function inst:GetChildren() return self.children end
    function inst:IsA() return false end
    if parent then table.insert(parent.children, inst) end
    return inst
end
${source.slice(start, end)}
local replacement = utf8.char(0xfffd)
for _, value in { "", "ASCII", "café 🧪", "a" .. string.char(0) .. "b" } do
    assert(JsonSafeName(value) == value)
end
for _, value in { string.char(198, 204), string.char(192, 175), string.char(240, 159), string.char(237, 160, 128) } do
    local safe = JsonSafeName(value)
    assert(safe == string.rep(replacement, #value))
    assert(utf8.len(safe))
    assert(JsonSafeName(safe) == safe)
end
game = node("game", nil)
local current = node("valid" .. string.char(198, 204) .. "é", game)
local expectedName = "valid" .. replacement .. replacement .. "é"
assert(GetInstanceSummary(current, true).name == expectedName)
local path = GetInstancePath(current)
assert(path[1] == expectedName)
local debugId, encoded = current.id, "base64"
${source.slice(entryStart, entryEnd)}
assert(entry.name == expectedName and entry.path[1] == expectedName)
current = node(string.char(198), current)
path = GetInstancePath(current)
assert(path[1] == expectedName and path[2] == replacement)
print("JSON-safe hierarchy and bytecode names passed")
local workspace = node("workspace", nil)
local rooms = node("rooms", workspace)
local room = node("room", rooms)
local assets = node("assets", room)
local key = node("key", assets)
node("hitbox", key)
node("sign", key)
node("unrelated", workspace)
materializedInstances.workspace = workspace
completeChildren.workspace = false
function workspace:QueryDescendants(selector)
    assert(selector == "#KeyObtain")
    return { key }
end
ExpandHierarchy(workspace, 2, "#KeyObtain")
assert(#updates == 1 and #updates[1].diff == 6)
local expected = { "rooms", "room", "assets", "key", "hitbox", "sign" }
for i, diff in updates[1].diff do
    assert(diff.info.debugId == expected[i])
    assert(materializedInstances[diff.parentDebugId])
end
assert(not materializedInstances.unrelated)
assert(not completeChildren.workspace and not completeChildren.assets)
assert(completeChildren.key)
ExpandHierarchy(workspace, 2, "#KeyObtain")
assert(#updates[2].diff == 0)
function workspace:QueryDescendants() return {} end
ExpandHierarchy(workspace, 2, "#Missing")
assert(#updates[3].diff == 0 and #updates[3].expanded == 0)
assert(not completeChildren.workspace)
ExpandHierarchy(workspace, 1)
assert(completeChildren.workspace and materializedInstances.unrelated)
print("Targeted query expansion passed")
`);
  process.stdout.write(execFileSync(process.argv[2] || path.join(root, 'build/upstream-sync/luau/luau'), [test], { encoding: 'utf8' }));
} finally {
  fs.rmSync(directory, { recursive: true, force: true });
}
