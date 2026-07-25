--// Constants \\--
local Host = ...
local BaseURL = `http://{Host}`

--// Services \\--
local cloneref = cloneref or ((function(value: any) return value end :: any) :: typeof(cloneref))

local HttpService = cloneref(game:GetService("HttpService"))
local NetworkClient = cloneref(game:GetService("NetworkClient"))

--// ClientReplicator \\--
local ClientReplicator = NetworkClient:FindFirstChildOfClass("ClientReplicator")
if not ClientReplicator then
    repeat task.wait()
        ClientReplicator = NetworkClient:FindFirstChildOfClass("ClientReplicator")
    until ClientReplicator
end

ClientReplicator = cloneref(ClientReplicator)

--// Utils \\--
function EncodeDataForTransit(data: string)
    if typeof(data) == "table" then
        data = HttpService:JSONEncode(data)
    end

    local compressed = lz4compress(data)
    return compressed, tostring(#data)
end

function GetInstanceInformation(inst: Instance)
    local children = {}
    for _, child in inst:GetChildren() do
        table.insert(children, GetInstanceInformation(child))
    end
    
    local info = {
        name = inst.Name,
        className = inst.ClassName,
        children = children,
        debugId = inst:GetDebugId()
    }
    
    if inst.ClassName == "ModuleScript" then
        local ok, bc = pcall(getscriptbytecode, inst)
        if ok and bc and #bc > 0 then
            info.bytecode = base64encode(bc)
        end
    end
    
    return info
end

--// Server \\--
local Validator
do
    repeat task.wait()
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

function SendToServer(data)
    local body, originalSize = EncodeDataForTransit(data)
    request({
        Url = `{BaseURL}/data`,
        Method = "POST",
        Headers = {
            ["Content-Type"] = "application/octet-stream",
            ["X-Content-Encoding"] = "lz4",
            ["X-Uncompressed-Size"] = originalSize,
        },
        Body = body,
    })
end

--// Cleanup on leave \\--
ClientReplicator.Destroying:Connect(function()
    request({
        Url = `{BaseURL}/disconnect`,
        Method = "POST",
        Headers = {
            ["Content-Type"] = "application/json",
        },
        Body = "{}",
    })
end)

--// Initial sync \\--
local DataModelInfo = GetInstanceInformation(game)
SendToServer({
    type = "initialize",
    datamodelInfo = DataModelInfo
})

--// Watch for changes \\--
local debounceTime = 1
local pendingDiffs = {}
local isDirty = false

local function queueDiff(diff)
    table.insert(pendingDiffs, diff)
    isDirty = true
end

local function flushDiffs()
    if not isDirty or #pendingDiffs == 0 then return end
    
    local diffs = pendingDiffs
    pendingDiffs = {}
    isDirty = false
    
    SendToServer({
        type = "update",
        diff = diffs
    })
end

-- Listen for instance changes
local function watchContainer(container: Instance)
    container.ChildAdded:Connect(function(child)
        queueDiff({
            type = "add",
            parentDebugId = container:GetDebugId(),
            info = GetInstanceInformation(child)
        })
    end)
    
    container.ChildRemoved:Connect(function(child)
        queueDiff({
            type = "remove",
            debugId = child:GetDebugId(),
            parentDebugId = container:GetDebugId()
        })
    end)
    
    for _, child in container:GetChildren() do
        watchContainer(cloneref(child))
    end
end

-- Watch top-level services
for _, service in game:GetChildren() do
    pcall(watchContainer, cloneref(service))
end

-- Flush diffs periodically
while task.wait(debounceTime) do
    pcall(flushDiffs)
end
