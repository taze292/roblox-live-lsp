--[[

    Connects basic DataModel stuff for simple autocomplete for Luau LSP

]]

--// Compatibility \\--
local cloneref = cloneref or function(...) return ... end
local getgenv = getgenv or getfenv

--// Services \\--
local HttpService = cloneref(game:GetService("HttpService"))
local Players = cloneref(game:GetService("Players"))
local NetworkClient = cloneref(game:GetService("NetworkClient"))

--// Variables \\--
local BaseUrl = getgenv().BaseUrl or "http://localhost:3667"

local ClientReplicator = NetworkClient:FindFirstChildOfClass("ClientReplicator")
do
    if not ClientReplicator then
        repeat task.wait()
            ClientReplicator = NetworkClient:FindFirstChildOfClass("ClientReplicator")
        until ClientReplicator
    end
end

local LocalPlayer = cloneref(Players.LocalPlayer or Players.PlayerAdded:Wait())

--// Functions \\--
local function CreateInstanceTreeSkeleton(instance: Instance)
    return {
        Name = instance.Name,
        ClassName = instance.ClassName,
        FilePaths = {},
        Children = {}
    }
end

local GlobalIndex = 0
local function CreateRatelimitedFunction(callback)
    return function(...)
        GlobalIndex += 1
        if GlobalIndex % 1000 == 0 then
            task.wait(0.05)
            GlobalIndex = 0
        end

        callback(...)
    end
end

local ConstructInstanceTree

local ClassNameOverrides = {}
do
    ClassNameOverrides["Players"] = CreateRatelimitedFunction(function(playersService: Players)
        local ServiceTree = CreateInstanceTreeSkeleton(playersService)

        for _, child in playersService:GetChildren() do
            table.insert(ServiceTree.Children, ConstructInstanceTree(child))
        end

        --// .LocalPlayer \\--
        local LPInstanceTree = ConstructInstanceTree(LocalPlayer)
        LPInstanceTree.Name = "LocalPlayer"
        table.insert(ServiceTree.Children, LPInstanceTree)

        return ServiceTree
    end)

    ClassNameOverrides["Player"] = CreateRatelimitedFunction(function(player: Player)
        local PlayerTree = CreateInstanceTreeSkeleton(player)

        for _, child in player:GetChildren() do
            table.insert(PlayerTree.Children, ConstructInstanceTree(child))
        end

        --// .Character \\--
        if player.Character then
            local CharacterInstanceTree = ConstructInstanceTree(player.Character)
            CharacterInstanceTree.Name = "Character"

            table.insert(PlayerTree.Children, CharacterInstanceTree)
        end

        return PlayerTree
    end)
end

ConstructInstanceTree = CreateRatelimitedFunction(function(targetInstance: Instance)
    local Override = ClassNameOverrides[targetInstance.ClassName]
    if Override then return Override(targetInstance) end

    local InstanceTree = CreateInstanceTreeSkeleton(targetInstance)
    for _, child in targetInstance:GetChildren() do
        table.insert(InstanceTree.Children, ConstructInstanceTree(child))
    end

    return InstanceTree
end)

function RequestLSP(options: {
    Path: string,
    [string]: any
})
    local Success, Response = pcall(function()
        local RequestData = {
            Url = `{BaseUrl}{options.Path}`,
        }

        for key, value in options do
            if key == "Path" then continue end
            
            RequestData[key] = value
        end

        return request(RequestData)
    end)

    if not Success or Response.StatusCode ~= 200 then
        return false, Response
    end

    return true, Response
end

function IsLSPAlive()
    local Success = RequestLSP{
        Path = "/get-file-paths",
        Method = "GET",
        Headers = { ["Content-Type"] = "application/json" }
    }

    return Success
end

function SyncToLSP()
    local Success, Response = RequestLSP{
        Path = "/full",
        Method = "POST",
        Headers = { ["Content-Type"] = "application/json" },
        Body = HttpService:JSONEncode({
            tree = ConstructInstanceTree(game)
        })
    }

    if not Success then
        if Response.StatusCode == 413 then
            warn("Failed to sync instance tree, please increase the `luau-lsp.studioPlugin.maximumRequestBodySize` setting.")
        else
            warn(`Failed to sync instance tree: {Response.StatusCode} {Response.StatusMessage}`)
        end

        return Success
    end

    return Success
end

function ResetLSPState()
    RequestLSP{
        Path = "/clear",
        Method = "POST",
        Headers = { ["Content-Type"] = "application/json" }
    }
end

--// Cleanup after leave \\--
ClientReplicator.Destroying:Connect(ResetLSPState)

--// Main \\--
while true do
    --// Wait for LSP to be alive \\--
    task.wait(0.1)
    if not IsLSPAlive() then
        continue
    end

    --// Sync instance tree \\--
    if not SyncToLSP() then
        continue
    end

    local IsSyncQueued = false

    local function QueueDatamodelSync()
        if IsSyncQueued then return end
        IsSyncQueued = true
    end

    --// Updates \\--
    local Connections = setmetatable({}, { __mode = "v" })
    local DescendantConn = game.DescendantAdded:Connect(function(descendant)
        table.insert(Connections, descendant:GetPropertyChangedSignal("Name"):Connect(QueueDatamodelSync))
        table.insert(Connections, descendant:GetPropertyChangedSignal("Parent"):Connect(QueueDatamodelSync))
    end)


    repeat task.wait(0.5)
        if not IsSyncQueued then continue end
        
        local Success = SyncToLSP()
        IsSyncQueued = false

        if not Success then break end
    until not IsLSPAlive()

    DescendantConn:Disconnect()
    for _, conn in Connections do
        conn:Disconnect()
    end
    table.clear(Connections)
end