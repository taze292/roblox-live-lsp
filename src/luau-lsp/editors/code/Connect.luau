--// Constants \\--
local Options = ...
assert(type(Options) == "table", "Roblox Live LSP connector expects an options table")
local Host = assert(Options.host, "Roblox Live LSP connector requires options.host")
local BaseURL = `http://{Host}`
local BytecodeEnabled = Options.syncBytecode ~= false
local INITIAL_HIERARCHY_DEPTH = math.max(0, math.floor(tonumber(Options.initialHierarchyDepth) or 2))
local LAZY_HIERARCHY_DEPTH = math.max(1, math.floor(tonumber(Options.lazyHierarchyDepth) or 2))

--// Services \\--
local cloneref = cloneref or ((function(value: any)
	return value
end :: any) :: typeof(cloneref))

local HttpService = cloneref(game:GetService("HttpService"))
local NetworkClient = cloneref(game:GetService("NetworkClient"))
local Environment = if getgenv then getgenv() else _G
local SessionKey = `__ROBLOX_LIVE_LSP_SESSION_{Host}`
local SessionId = HttpService:GenerateGUID(false)

local previousCleanup = Environment[SessionKey]
if type(previousCleanup) == "function" then
	pcall(previousCleanup)
end

local sessionActive = true
local sessionConnections = {}
local characterConnections = {}
local cleanupSession

local function trackConnection(connection)
	table.insert(sessionConnections, connection)
	return connection
end

cleanupSession = function()
	if not sessionActive then
		return
	end
	sessionActive = false
	for _, connection in sessionConnections do
		connection:Disconnect()
	end
	table.clear(sessionConnections)
	for _, connection in characterConnections do
		connection:Disconnect()
	end
	table.clear(characterConnections)
	if Environment[SessionKey] == cleanupSession then
		Environment[SessionKey] = nil
	end
end

Environment[SessionKey] = cleanupSession

--// ClientReplicator \\--
local ClientReplicator = NetworkClient:FindFirstChildOfClass("ClientReplicator")
if not ClientReplicator then
	repeat
		task.wait()
		ClientReplicator = NetworkClient:FindFirstChildOfClass("ClientReplicator")
	until ClientReplicator
end

ClientReplicator = cloneref(ClientReplicator)

--// Utils \\--
local function EncodeDataForTransit(data: string)
	if typeof(data) == "table" then
		data = HttpService:JSONEncode(data)
	end

	local compressed = lz4compress(data)
	return compressed, tostring(#data)
end

local materializedInstances = {}
local completeChildren = {}
local materializedVisited = 0
local queueDiff

local function JsonSafeName(name: string): string
	local _, invalid = utf8.len(name)
	if not invalid then
		return name
	end
	local parts = {}
	local start = 1
	while invalid do
		table.insert(parts, string.sub(name, start, invalid - 1))
		table.insert(parts, "\u{FFFD}")
		start = invalid + 1
		_, invalid = utf8.len(name, start)
	end
	table.insert(parts, string.sub(name, start))
	return table.concat(parts)
end

local function GetInstanceSummary(inst: Instance, childrenComplete: boolean?)
	local debugId = inst:GetDebugId()
	local summary = {
		name = JsonSafeName(inst.Name),
		className = inst.ClassName,
		children = {},
		debugId = debugId,
		childrenComplete = childrenComplete == true,
	}
	if inst:IsA("Player") then
		summary.characterDebugId = if inst.Character then inst.Character:GetDebugId() else ""
		if not characterConnections[debugId] then
			characterConnections[debugId] = inst:GetPropertyChangedSignal("Character"):Connect(function()
				queueDiff({
					type = "character",
					debugId = debugId,
					characterDebugId = if inst.Character then inst.Character:GetDebugId() else "",
				})
			end)
		end
	end
	return summary
end

local function MaterializeTree(inst: Instance, depth: number)
	materializedVisited += 1
	if materializedVisited % 256 == 0 then
		task.wait()
	end
	local debugId = inst:GetDebugId()
	local summary = GetInstanceSummary(inst, depth > 0)
	materializedInstances[debugId] = inst
	completeChildren[debugId] = depth > 0
	if depth > 0 then
		for _, child in inst:GetChildren() do
			table.insert(summary.children, MaterializeTree(child, depth - 1))
		end
	end
	return summary
end

--// Server \\--
local Validator
do
	repeat
		task.wait()
		local Success, response = pcall(function()
			return request({
				Url = `{BaseURL}/uuid_validator`,
				Method = "GET",
			})
		end)

		if Success then
			local DecodeSuccess, RealValidator = pcall(function()
				return (HttpService:JSONDecode(response.Body)).OriginValidator
			end)

			if DecodeSuccess then
				Validator = RealValidator
				break
			end
		end
	until Validator ~= nil
end

local function SendToServer(data)
	local body, originalSize = EncodeDataForTransit(data)
	local response = request({
		Url = `{BaseURL}/data`,
		Method = "POST",
		Headers = {
			["Content-Type"] = "application/octet-stream",
			["X-Content-Encoding"] = "lz4",
			["X-Uncompressed-Size"] = originalSize,
			["X-Roblox-LSP-Session"] = SessionId,
		},
		Body = body,
	})

	local statusCode = response and tonumber(response.StatusCode or response.Status)
	if not statusCode or statusCode < 200 or statusCode >= 300 then
		error(`Roblox Live LSP request failed with HTTP {tostring(statusCode)}`)
	end

	return response
end

--// Cleanup on leave \\--
trackConnection(ClientReplicator.Destroying:Connect(function()
	cleanupSession()
	request({
		Url = `{BaseURL}/disconnect`,
		Method = "POST",
		Headers = {
			["Content-Type"] = "application/json",
			["X-Roblox-LSP-Session"] = SessionId,
		},
		Body = "{}",
	})
end))

--// Initial sync \\--
-- Bytecode is intentionally loaded after the hierarchy so large games become
-- available to the LSP immediately instead of blocking the initial snapshot.
local BYTECODE_BATCH_TARGET = 512 * 1024
local bytecodeInstances = {}
local queuedBytecodes = {}
local bytecodeWorkerRunning = false

local function GetInstancePath(inst: Instance)
	local path = {}
	local current = inst

	while current and current ~= game do
		table.insert(path, 1, JsonSafeName(current.Name))
		current = current.Parent
	end

	return if current == game then path else nil
end

local function QueueBytecode(inst: Instance)
	if not sessionActive or inst.ClassName ~= "ModuleScript" then
		return
	end
	table.insert(bytecodeInstances, inst)
	if bytecodeWorkerRunning then
		return
	end

	bytecodeWorkerRunning = true
	task.spawn(function()
		local batch = {}
		local batchBytes = 0
		local visited = 0
		local sentBytecodes = false

		local function flushBytecodes(complete: boolean)
			if not sessionActive then
				return false
			end
			if #batch == 0 and (not complete or not sentBytecodes) then
				return true
			end

			local hadBatch = #batch > 0
			local ok, err = pcall(SendToServer, {
				type = "bytecode",
				modules = batch,
				complete = complete,
			})
			batch = {}
			batchBytes = 0
			if ok and hadBatch then
				sentBytecodes = true
			end

			if not ok then
				warn(`Roblox Live LSP stopped loading bytecode: {tostring(err)}`)
			end
			return ok
		end

		while sessionActive and #bytecodeInstances > 0 do
			local current = table.remove(bytecodeInstances, 1)
			local debugId = current:GetDebugId()
			if not queuedBytecodes[debugId] then
				queuedBytecodes[debugId] = true
				local path = GetInstancePath(current)
				local ok, bytecode = pcall(getscriptbytecode, current)
				if path and ok and bytecode and #bytecode > 0 then
					local encoded = base64encode(bytecode)
					local entry = {
						name = JsonSafeName(current.Name),
						debugId = debugId,
						path = path,
						bytecode = encoded,
					}
					local entryBytes = #HttpService:JSONEncode(entry)
					if #batch > 0 and batchBytes + entryBytes > BYTECODE_BATCH_TARGET then
						if not flushBytecodes(false) then
							bytecodeWorkerRunning = false
							return
						end
					end
					table.insert(batch, entry)
					batchBytes += entryBytes
				end
			end

			visited += 1
			if visited % 16 == 0 then
				task.wait()
			end
		end

		flushBytecodes(true)
		bytecodeWorkerRunning = false
		if #bytecodeInstances > 0 then
			QueueBytecode(table.remove(bytecodeInstances, 1))
		end
	end)
end

--// Watch for changes \\--
local debounceTime = 1
local pendingDiffs = {}
local isDirty = false

queueDiff = function(diff)
	table.insert(pendingDiffs, diff)
	isDirty = true
end

local function flushDiffs()
	if not isDirty or #pendingDiffs == 0 then
		return
	end

	local diffs = pendingDiffs
	pendingDiffs = {}
	isDirty = false

	SendToServer({
		type = "update",
		diff = diffs,
	})
end

-- Two global listeners replace two connections on every Instance.
trackConnection(game.DescendantAdded:Connect(function(child)
	local parent = child.Parent
	if parent then
		local parentDebugId = parent:GetDebugId()
		local debugId = child:GetDebugId()
		if
			materializedInstances[parentDebugId]
			and completeChildren[parentDebugId]
			and not materializedInstances[debugId]
		then
			materializedInstances[debugId] = child
			completeChildren[debugId] = false
			queueDiff({
				type = "add",
				parentDebugId = parentDebugId,
				info = GetInstanceSummary(child, false),
			})
			if BytecodeEnabled then
				QueueBytecode(child)
			end
		end
	end
end))

trackConnection(game.DescendantRemoving:Connect(function(child)
	local debugId = child:GetDebugId()
	if characterConnections[debugId] then
		characterConnections[debugId]:Disconnect()
		characterConnections[debugId] = nil
	end
	if materializedInstances[debugId] then
		materializedInstances[debugId] = nil
		completeChildren[debugId] = nil
		queueDiff({
			type = "remove",
			debugId = debugId,
		})
	end
end))

-- Services plus two descendant levels cover common paths immediately. Deeper
-- branches are materialized only when autocomplete asks for them.
local DataModelInfo = MaterializeTree(game, INITIAL_HIERARCHY_DEPTH + 1)
SendToServer({
	type = "initialize",
	datamodelInfo = DataModelInfo,
})

if BytecodeEnabled then
	for _, inst in materializedInstances do
		QueueBytecode(inst)
	end
end

local function ExpandHierarchy(root: Instance, depth: number, selector: string?)
	local diffs = {}
	local expanded = {}
	local queue = { { inst = root, depth = depth } }
	local function materialize(inst: Instance)
		local debugId = inst:GetDebugId()
		local parent = inst.Parent
		if materializedInstances[debugId] or not parent or not materializedInstances[parent:GetDebugId()] then
			return
		end
		materializedInstances[debugId] = inst
		completeChildren[debugId] = false
		table.insert(diffs, {
			type = "add",
			parentDebugId = parent:GetDebugId(),
			info = GetInstanceSummary(inst, false),
		})
		if BytecodeEnabled then
			QueueBytecode(inst)
		end
	end
	if selector then
		queue = {}
		for index, match in root:QueryDescendants(selector) do
			local ancestors = {}
			local ancestor = match
			while ancestor and not materializedInstances[ancestor:GetDebugId()] do
				table.insert(ancestors, ancestor)
				ancestor = ancestor.Parent
			end
			for i = #ancestors, 1, -1 do
				materialize(ancestors[i])
			end
			table.insert(queue, { inst = match, depth = depth })
			if index % 64 == 0 then
				task.wait()
			end
		end
	end
	local head = 1
	local visited = 0

	while sessionActive and head <= #queue do
		local entry = queue[head]
		head += 1
		local inst = entry.inst
		local debugId = inst:GetDebugId()
		if materializedInstances[debugId] == inst then
			completeChildren[debugId] = true
			table.insert(expanded, debugId)
			for _, child in inst:GetChildren() do
				materialize(child)
				if entry.depth > 1 then
					table.insert(queue, { inst = child, depth = entry.depth - 1 })
				end
			end
		end

		visited += 1
		if visited % 64 == 0 then
			task.wait()
		end
	end

	SendToServer({
		type = "update",
		diff = diffs,
		expanded = expanded,
	})
end

task.spawn(function()
	while sessionActive do
		local ok, response = pcall(function()
			return request({
				Url = `{BaseURL}/commands`,
				Method = "GET",
				Headers = {
					["X-Roblox-LSP-Session"] = SessionId,
				},
			})
		end)
		local statusCode = ok and response and tonumber(response.StatusCode or response.Status)
		if statusCode == 200 then
			local decoded, command = pcall(HttpService.JSONDecode, HttpService, response.Body)
			if decoded and command.type == "expand" then
				local root = materializedInstances[command.debugId]
				if root and (command.selector == nil or (type(command.selector) == "string" and #command.selector <= 1024)) then
					pcall(ExpandHierarchy, root, LAZY_HIERARCHY_DEPTH, command.selector)
				end
			end
		elseif not statusCode or statusCode ~= 204 then
			task.wait(0.25)
		end
	end
end)

-- Flush diffs periodically
while sessionActive and task.wait(debounceTime) do
	pcall(flushDiffs)
end
