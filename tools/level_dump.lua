-- Dumps the loaded level's actors and components as JSON, for `tools/level_compare.py dump-diff`.
--
-- Run it in the game through Tsuchi's Dev Server, for example with the game MCP's run_lua or with
-- `devclient.py eval`. The first run reads every actor and keeps the JSON in the console's globals, then
-- returns how many pages it has. Each later `return level_dump.page(n)` returns page n, from 1. Join the pages
-- in order into one .json file. `level_dump.run()` reads the level again, for example after a reload.
--
-- For each actor: its level (P, or a sublevel's suffix such as Objects), name, class, placement number and
-- world transform. For each of its components: name, class, world transform and the fields below that it
-- has. Objects come as their paths. A field the component lacks is left out.
--
-- Settings, as globals set before the run: LEVEL_DUMP_PAGE (characters per page, default 20000),
-- LEVEL_DUMP_FILTER (only actors whose name or class contains this text).

local ACTOR_FIELDS = {
    "bHidden", "bActorEnableCollision", "bCanBeDamaged", "Tags", "InitialLifeSpan",
}
local COMPONENT_FIELDS = {
    -- What it is and whether it moves
    "Mobility", "bVisible", "bHiddenInGame", "bAutoActivate", "ComponentTags",
    -- The game's stencil and drawing
    "C4Stencil", "CustomDepthStencilValue", "bRenderCustomDepth", "TranslucencySortPriority",
    "LDMaxDrawDistance", "CachedMaxDrawDistance", "bNeverDistanceCull", "BoundsScale",
    -- Meshes and materials
    "StaticMesh", "SkeletalMesh", "OverrideMaterials", "ForcedLodModel", "MinLOD",
    -- Lighting
    "CastShadow", "bCastDynamicShadow", "bCastStaticShadow", "bAffectDynamicIndirectLighting",
    "bAffectDistanceFieldLighting", "LightmapType", "bOverrideLightMapRes", "OverriddenLightMapRes",
    "LightingChannels", "bReceivesDecals", "IndirectLightingCacheQuality",
    -- Lights
    "Intensity", "LightColor", "AttenuationRadius", "SourceRadius", "bAffectsWorld", "CastShadows",
    "IndirectLightingIntensity", "VolumetricScatteringIntensity", "LightFunctionMaterial", "SourceType",
    "Cubemap", "bLowerHemisphereIsBlack",
    -- Collision
    "BodyInstance.CollisionEnabled", "BodyInstance.ObjectType", "BodyInstance.CollisionProfileName",
    "BodyInstance.CollisionResponses", "bGenerateOverlapEvents", "CanCharacterStepUpOn",
    "bCanEverAffectNavigation", "bFillCollisionUnderneathForNavmesh",
    -- Shapes
    "BoxExtent", "SphereRadius", "CapsuleHalfHeight", "CapsuleRadius",
}
-- Functions to call on a component, with no arguments, when it has them.
local COMPONENT_CALLS = {"GetNumMaterials", "GetInstanceCount", "GetCollisionEnabled", "GetCollisionProfileName"}

level_dump = level_dump or {}

local function round(value)
    if math.type and math.type(value) == "integer" then return value end
    local text = string.format("%.3f", value)
    if text == "-0.000" then text = "0.000" end
    return tonumber(text)
end

-- A value as plain data: numbers rounded, objects as their paths, tables walked.
local function plain(value, depth)
    depth = depth or 0
    local kind = type(value)
    if kind == "number" then return round(value) end
    if kind == "string" or kind == "boolean" or kind == "nil" then return value end
    -- A handle is userdata or a table with a metatable: say which object it is.
    if kind == "userdata" or (kind == "table" and getmetatable(value) ~= nil) then
        local ok, path = pcall(reflection.path, value)
        if ok and path then return path end
    end
    if kind == "table" and depth < 8 then
        local out = {}
        for k, v in pairs(value) do out[k] = plain(v, depth + 1) end
        return out
    end
    return tostring(value)
end

-- A string as JSON in ASCII, so that a page can end anywhere.
local ESCAPES = {['"'] = '\\"', ['\\'] = '\\\\', ['\n'] = '\\n', ['\r'] = '\\r', ['\t'] = '\\t'}
local function quote(text)
    local out = {'"'}
    local ok = pcall(function()
        for _, code in utf8.codes(text) do
            local c = code < 128 and string.char(code) or nil
            if c and ESCAPES[c] then out[#out + 1] = ESCAPES[c]
            elseif code >= 32 and code < 127 then out[#out + 1] = c
            elseif code < 0x10000 then out[#out + 1] = string.format("\\u%04x", code)
            else
                code = code - 0x10000
                out[#out + 1] = string.format("\\u%04x\\u%04x", 0xD800 + (code >> 10), 0xDC00 + (code & 0x3FF))
            end
        end
    end)
    if not ok then return '"' .. text:gsub("[^%w%p ]", "?"):gsub('[\\"]', "?") .. '"' end
    out[#out + 1] = '"'
    return table.concat(out)
end

local function encode(value, out)
    local kind = type(value)
    if kind == "nil" then out[#out + 1] = "null"
    elseif kind == "boolean" then out[#out + 1] = value and "true" or "false"
    elseif kind == "number" then
        if value ~= value or value == math.huge or value == -math.huge then out[#out + 1] = "null"
        elseif math.type and math.type(value) == "integer" then out[#out + 1] = string.format("%d", value)
        else out[#out + 1] = string.format("%.6g", value) end
    elseif kind == "string" then
        out[#out + 1] = quote(value)
    elseif kind == "table" then
        local n = #value
        local is_list = n > 0 or next(value) == nil
        if is_list then
            for k in pairs(value) do
                if math.type(k) ~= "integer" or k < 1 or k > n then is_list = false break end
            end
        end
        if is_list then
            out[#out + 1] = "["
            for i = 1, n do
                if i > 1 then out[#out + 1] = "," end
                encode(value[i], out)
            end
            out[#out + 1] = "]"
        else
            local keys = {}
            for k in pairs(value) do keys[#keys + 1] = tostring(k) end
            table.sort(keys)
            out[#out + 1] = "{"
            for i, k in ipairs(keys) do
                if i > 1 then out[#out + 1] = "," end
                encode(k, out)
                out[#out + 1] = ":"
                local v = value[k]
                if v == nil then v = value[tonumber(k)] end
                encode(v, out)
            end
            out[#out + 1] = "}"
        end
    else
        encode(tostring(value), out)
    end
end

local function try(fn, ...)
    local ok, value, why = pcall(fn, ...)
    if not ok or (value == nil and why ~= nil) then return nil end
    return value
end

-- The level an object is in: P for the persistent level, or the sublevel's name after the world's stem.
local function level_of(object, stem)
    local path = try(reflection.path, object) or ""
    local package = path:match("^([^%.]+)") or ""
    local short = package:match("([^/]+)$") or package
    if short == stem .. "_P" then return "P" end
    if short:sub(1, #stem + 1) == stem .. "_" then return short:sub(#stem + 2) end
    return short
end

local function fields_of(object, names)
    local out = {}
    for _, name in ipairs(names) do
        local value = try(reflection.get, object, name)
        if value ~= nil then out[name] = plain(value) end
    end
    return out
end

local function world_transform(component)
    local value = try(reflection.call, component, "K2_GetComponentToWorld")
    return value and plain(value) or nil
end

function level_dump.run()
    local world = game.world() or ""
    local stem = world:gsub("_P$", "")
    local filter = LEVEL_DUMP_FILTER
    local objects = {}
    local actors = actor.list() or {}
    for _, a in ipairs(actors) do
        local name = try(reflection.name, a) or "?"
        local class = try(function() return reflection.name(reflection.class_of(a)) end) or "?"
        if not filter or name:find(filter, 1, true) or class:find(filter, 1, true) then
            local level = level_of(a, stem)
            local placement = try(entity.placement, a)
            local label = nil
            if placement and placement ~= 0 then label = class .. "#" .. tostring(placement) end
            local item = {level = level, actor = name, actor_label = label, actor_class = class, component = "",
                          class = class, placement = placement, path = try(reflection.path, a),
                          transform = plain(try(actor.transform, a)), fields = fields_of(a, ACTOR_FIELDS)}
            objects[#objects + 1] = item
            for _, c in ipairs(try(component.list, a) or {}) do
                local fields = fields_of(c, COMPONENT_FIELDS)
                for _, call in ipairs(COMPONENT_CALLS) do
                    local value = try(reflection.call, c, call)
                    if value ~= nil then fields[call] = plain(value) end
                end
                local count = fields.GetNumMaterials
                if type(count) == "number" and count > 0 then
                    local materials = {}
                    for slot = 0, math.min(count, 32) - 1 do
                        local m = try(component.material, c, slot)
                        materials[#materials + 1] = m and (try(reflection.path, m) or "?") or "none"
                    end
                    fields.Materials = materials
                end
                local parent = try(reflection.get, c, "AttachParent")
                objects[#objects + 1] = {
                    level = level, actor = name, actor_label = label, actor_class = class,
                    component = try(reflection.name, c) or "?",
                    class = try(function() return reflection.name(reflection.class_of(c)) end) or "?",
                    path = try(reflection.path, c), transform = world_transform(c),
                    attach_parent = parent and (try(reflection.name, parent) or "?") or nil, fields = fields,
                }
            end
        end
    end
    local out = {}
    encode({world = world, world_path = try(function()
        for _, a in ipairs(actors) do
            local p = reflection.path(a)
            local package = p and p:match("^([^%.]+)")
            if package and package:match("/" .. stem .. "_P$") then return package end
        end
    end), stage = try(game.stage), objects = objects}, out)
    LEVEL_DUMP = table.concat(out)
    local size = LEVEL_DUMP_PAGE or 20000
    return {world = world, objects = #objects, chars = #LEVEL_DUMP, pages = math.ceil(#LEVEL_DUMP / size)}
end

function level_dump.page(n)
    local size = LEVEL_DUMP_PAGE or 20000
    if not LEVEL_DUMP then return nil end
    return LEVEL_DUMP:sub((n - 1) * size + 1, n * size)
end

return level_dump.run()
