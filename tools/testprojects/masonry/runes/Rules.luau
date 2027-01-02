-- Builds a small castle; with Break = 1 the foot of its tower is blown away and the upper part falls
var "View"  { value = 1, show = true } -- of runes/Look.luau
var "Night" { value = 0, show = true }
var "Turn"  { value = 0, show = true } -- degrees
var "Break" { value = 0, show = true }
var "Style" { value = 0, show = true } -- of what it is built: 0 stone and timber, 1 plates, gratings and pipes, 2 toys, 3 a high-rise
var "Samples" { value = 0, show = true } -- 1: no castle but one large piece of every skin side by side, each with a hole and a wall behind

local F = 14

local function outline(points) for _, p in points do match.outline_point(p[1], p[2], p[3] ~= false) end end
local function rect(x0, y0, x1, y1) return { { x0, y0 }, { x0, y1 }, { x1, y1 }, { x1, y0 } } end
local function arch(x, y, w, h) -- window with a round top
    local p = { { x - w / 2, y }, { x - w / 2, y + h - w / 2 } }
    for a = 150, 30, -30 do table.insert(p, { x + w / 2 * math.cos(math.rad(a)), y + h - w / 2 + w / 2 * math.sin(math.rad(a)) }) end
    table.insert(p, { x + w / 2, y + h - w / 2 }) table.insert(p, { x + w / 2, y })
    return p
end
local function solid(points, skin) outline(points) match.fill_outline(true, 0, 1) outline(points) match.skin_outline(skin, 1) end
local function hollow(points) outline(points) match.fill_outline(false, 0, 1) end
local function back(points, skin) outline(points) match.back_outline(true, skin, 0, 1) end
local function window(points) outline(points) match.back_outline(false, 0, 0, 1) end

local function build()
    -- the hill
    outline({ { 22, 0 }, { 22, 15, false }, { 30, 18, false }, { 36, 17.6 }, { 98, 17.3 }, { 104, 17, false }, { 110, 14, false }, { 112, 0 } })
    match.fill_outline(true, 0.4, 3)
    -- old foundation, curtain wall with battlements
    solid(rect(38, 15, 96, 18), 4)
    solid(rect(30, 16, 34, 29), 1)
    for x = 30, 33, 2 do solid(rect(x, 29, x + 1.1, 30.2), 1) end
    solid(rect(34, 24, 42, 25.2), 1)
    hollow({ { 35, 18 }, { 35, 22 }, { 38, 24 }, { 41, 22 }, { 41, 18 } })
    -- the hall: walls, two floors of timber, a roof
    solid(rect(42, 18, 70, 34), 1)
    hollow(rect(43.8, 18, 68.2, 24))
    hollow(rect(43.8, 25.2, 68.2, 32.8))
    outline(rect(43.8, 24, 68.2, 25.2)) match.skin_outline(2, 1)
    outline(rect(43.8, 32.8, 68.2, 34)) match.skin_outline(2, 1)
    solid({ { 41, 34 }, { 56, 43 }, { 71, 34 } }, 3)
    hollow({ { 46, 34 }, { 56, 40.6 }, { 66, 34 } })
    outline({ { 45.5, 34.1 }, { 56, 40.8 }, { 66.5, 34.1 } })
    match.skin_outline(3, 1)
    back(rect(43, 18, 69, 24.6), 1)
    back(rect(43, 24.6, 69, 33.4), 5)
    back({ { 44, 33.4 }, { 56, 41.4 }, { 68, 33.4 } }, 2)
    window(arch(48, 20, 1.8, 3)) window(arch(54, 20, 1.8, 3)) window(arch(60, 20, 1.8, 3))
    window(arch(47.5, 27, 2, 4)) window(arch(53, 27, 2, 4)) window(arch(64, 27, 2, 4))
    hollow(rect(42, 18, 44, 21.4)) -- a door
    hollow(rect(60, 23.9, 63, 25.3)) -- a stair hole
    -- the tower
    solid(rect(72, 18, 84, 46), 1)
    hollow(rect(74, 18, 82, 25)) hollow(rect(74, 26.2, 82, 34)) hollow(rect(74, 35.2, 82, 43))
    outline(rect(74, 25, 82, 26.2)) match.skin_outline(2, 1)
    outline(rect(74, 34, 82, 35.2)) match.skin_outline(2, 1)
    solid(rect(71, 45, 85, 46.4), 1)
    for x = 71, 84, 2.4 do solid(rect(x, 46.4, x + 1.3, 47.9), 1) end
    back(rect(73, 18, 83, 45), 1)
    window(arch(78, 20.5, 1.6, 3)) window(arch(78, 28.5, 1.6, 3.4)) window(arch(78, 37, 2.2, 4))
    solid(rect(77.4, 26.2, 77.9, 31), 2) -- a post
    -- an older ruin, and another roof
    solid(rect(88, 17, 90, 30), 4)
    solid(rect(88, 25, 96, 26), 4)
    solid(rect(94.4, 17, 96, 27), 4)
    back(rect(88.5, 17, 95.5, 27), 4)
    window(arch(92, 19, 2, 4))
    -- holes
    local function shot(x, y, r)
        match.stamp_ground(x, y, r, r, false, 0.25, 5)
        match.carve_back(x, y, r * 0.7, 0.4, 7)
    end
    shot(71, 29, 2.4) shot(33.5, 27, 1.8) shot(65, 33.5, 2.2) shot(50, 17.5, 1.6) shot(84, 40, 2.2) shot(57, 24.6, 1.3) shot(90, 27, 2)
    match.carve_back(57.5, 29.5, 2.2, 0.5, 9)
end

-- Seven pieces of 15 m: a block with a step and a hole shot through it, beside it a room with the same wall behind
local function samples()
    match.reset_ground()
    solid(rect(4, 0, 124, 8), 1)
    for skin = 1, 7 do
        local x = 5 + (skin - 1) * 17
        solid(rect(x, 8, x + 9, 24), skin)
        solid(rect(x + 9, 8, x + 15.5, 13), skin)
        solid(rect(x + 9, 22.4, x + 15.5, 24), skin)
        back(rect(x + 8, 12, x + 15.5, 23), skin)
        match.stamp_ground(x + 3.6, 19.5, 2, 2, false, .25, 5)
        match.stamp_ground(x + 9.4, 24, 1.3, 1.3, false, .25, 6)
        match.carve_back(x + 12.6, 17.6, 1.2, .4, 7)
    end
end

local broken, shown, speed = false, 0, {}
on("match_start", function()
    build()
    flow.start_timer("Look", .05, true)
end)
on("timer", { name = "Look" }, function()
    if Samples ~= shown then
        shown = Samples
        if shown == 1 then samples() else match.reset_ground() build() end
    end
    if Break == 1 and not broken then
        broken = true
        for _, x in { 73, 83 } do match.stamp_ground(x, 24, 2.6, 2.6, false, .25, 5) end
        match.stamp_ground(78, 25.6, 6, 1.4, false, .25, 5)
        match.carve_back(73, 24, 1.9, .4, 7)
        match.loosen_ground(4, .3)
    end
    for n = 1, 24 do
        if match.ground_piece(n) then
            speed[n] = (speed[n] or 0) + 20 * .05
            local _, _, blocked = match.move_ground_piece(n, 0, -speed[n] * .05)
            if blocked then speed[n] = 0 match.set_ground_piece(n, true) end
        end
    end
end)
