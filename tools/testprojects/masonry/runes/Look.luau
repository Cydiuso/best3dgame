--!screen
-- Shows the castle of runes/Rules.luau from one of these places: units per metre, middle of the picture (m)
local views = { { 15, 60, 27 }, { 38, 57, 26 }, { 38, 79, 38 }, { 8, 62, 28 }, { 24, 76, 30 } }
for n = 6, 12 do views[n] = { 70, 12.5 + (n - 6) * 17, 16 } end -- (the seven samples)
views[13] = { 38, 30, 16 } views[14] = { 38, 64, 16 } views[15] = { 38, 98, 16 } views[16] = { 12, 64, 16 } -- (two or three of them each, all)
local lamps = { { 46, 21 }, { 57, 21 }, { 66, 21.5 }, { 50.3, 29 }, { 66, 29 }, { 76, 22 }, { 76, 30 }, { 75.5, 39 } }
local stone = {
    { skin = 1, pattern = "courses", block_width = 1.5, block_height = 0.7, rock = 0x9a8f7c, rock_low = 0x6f675c, groove = 0x35312c, roughness = 0.5, edges = 1, cover_share = 0.35, variety = 0.5, blades = 14, leaves = 3 },
    { skin = 2, pattern = "planks", block_width = 1.1, block_height = 0.3, rock = 0x8a5f38, rock_low = 0x5c3d24, groove = 0x21160e, roughness = 0.4, edges = 1, cover_share = 0.2, variety = 0.5 },
    { skin = 3, pattern = "tiles", block_width = 0.55, block_height = 0.5, rock = 0x8c4a34, rock_low = 0x5e3330, groove = 0x2a1a1a, roughness = 0.5, edges = 0.8, cover_share = 0.35, variety = 0.6, blades = 8, leaves = 2 },
    { skin = 4, pattern = "courses", block_width = 1.9, block_height = 0.95, rock = 0x7c7a66, rock_low = 0x57584c, groove = 0x2c2e26, roughness = 0.9, edges = 0.8, cover_share = 0.8, variety = 0.6, blades = 20, leaves = 5 },
    { skin = 5, pattern = "plaster", rock = 0xc9b48c, rock_low = 0x9c8666, groove = 0x3a3028, roughness = 0.5, edges = 1, cover_share = 0, variety = 0.5 },
}
-- The same castle of plates, catwalks and pipes (Style = 1)
local metal = {
    { skin = 1, pattern = "panels", block_width = 2.8, block_height = 2, rock = 0x7d9aa0, rock_low = 0x4f6b75, groove = 0x1d2a31, roughness = 0.55, edges = 0.9, cover_share = 0, variety = 0.45, blades = 0, leaves = 0, rim = 0xa8603a },
    { skin = 2, pattern = "grating", block_width = 1.3, block_height = 0.17, rock = 0x7c8b90, rock_low = 0x4f5d64, groove = 0x10181d, roughness = 0.5, edges = 0.9, cover_share = 0, variety = 0.4, blades = 0, leaves = 0, rim = 0xa8693a },
    { skin = 3, pattern = "casing", block_width = 3, block_height = 0.17, rock = 0x3f464c, rock_low = 0x262c33, groove = 0x0c0f13, roughness = 0.5, edges = 0.8, cover_share = 0, variety = 0.4, blades = 0, leaves = 0, rim = 0xa86a3a },
    { skin = 4, pattern = "plaster", rock = 0x9aa3a6, rock_low = 0x6f7a80, groove = 0x2b3238, roughness = 0, edges = 0.7, cover_share = 0.2, variety = 0.4, blades = 6, leaves = 3 },
    { skin = 5, pattern = "panels", block_width = 0.7, block_height = 0.7, rock = 0xcdbd96, rock_low = 0xa39472, groove = 0x6b6350, roughness = 0.12, edges = 0.8, cover_share = 0, variety = 0.35, blades = 0, leaves = 0 },
}
-- ... of what toys are made of (Style = 2), and a high-rise (Style = 3)
local toys = {
    { skin = 1, pattern = "cardboard", block_width = 3.4, block_height = 2.6, rock = 0xc2965f, rock_low = 0x9a7145, groove = 0x3d2a1a, roughness = 0.4, edges = 1, variety = 0.5 },
    { skin = 2, pattern = "blocks", block_width = 2.4, block_height = 0.8, rock = 0xc4543c, rock_low = 0x3f7f9a, groove = 0x2a1a14, roughness = 0.4, edges = 1, variety = 0.6, rim = 0xd9a93e },
    { skin = 3, pattern = "studs", block_width = 2, block_height = 0.9, rock = 0xc94a38, rock_low = 0xa83a35, groove = 0x3a1414, roughness = 0.2, edges = 1, variety = 0.6, rim = 0xd97f3a },
    { skin = 4, pattern = "paper", block_width = 7, block_height = 1.3, rock = 0x8fb7a0, rock_low = 0x4e8588, groove = 0x22393f, roughness = 0.2, edges = 1, variety = 0.6, rim = 0xd9c58c },
    { skin = 5, pattern = "board", block_width = 1.5, block_height = 1.5, rock = 0xe2cfa4, rock_low = 0x9c5f3c, groove = 0x3a2216, roughness = 0.4, edges = 1, variety = 0.4, rim = 0x6e3b24 },
    { skin = 6, pattern = "felt", block_width = 4.5, block_height = 3.2, rock = 0x7fa653, rock_low = 0x587f42, groove = 0x22301a, roughness = 0.5, edges = 1, variety = 0.5, rim = 0xe6dcb0 },
    { skin = 7, pattern = "board", block_width = 1, block_height = 1, rock = 0xefe9dc, rock_low = 0x3b3f4a, groove = 0x1c1e26, roughness = 0, edges = 1, variety = 0.2, rim = 0xb98a3c },
}
local city = {
    { skin = 1, pattern = "glazing", block_width = 1.5, block_height = 3.2, rock = 0x59677c, rock_low = 0x3d495e, groove = 0x101a2b, roughness = 0.4, edges = 1, variety = 0.5, rim = 0xffb463 },
    { skin = 2, pattern = "grating", block_width = 1.3, block_height = 0.17, rock = 0x6a7688, rock_low = 0x414d61, groove = 0x0d131c, roughness = 0.5, edges = 0.9, variety = 0.4, rim = 0x3d8f99 },
    { skin = 3, pattern = "panels", block_width = 2.8, block_height = 2, rock = 0x4f5f78, rock_low = 0x35425a, groove = 0x111a28, roughness = 0.5, edges = 0.8, variety = 0.4, rim = 0x8a4a78 },
    { skin = 4, pattern = "plaster", rock = 0x6d7888, rock_low = 0x4a5567, groove = 0x1c2431, roughness = 0, edges = 0.7, variety = 0.4 },
    { skin = 5, pattern = "glazing", block_width = 2.4, block_height = 4, rock = 0x6f6a78, rock_low = 0x4b4757, groove = 0x141526, roughness = 0.5, edges = 1, variety = 0.25, rim = 0xff9a5c },
    { skin = 6, pattern = "casing", block_width = 3, block_height = 0.17, rock = 0x3f464c, rock_low = 0x262c33, groove = 0x0c0f13, roughness = 0.5, edges = 0.8, variety = 0.4, rim = 0x8a4a78 },
    { skin = 7, pattern = "glazing", block_width = 1.1, block_height = 3, rock = 0x35404f, rock_low = 0x252e3d, groove = 0x0c1422, roughness = 0.2, edges = 1, variety = 0.8, rim = 0xffc27a },
}
for _, set in { toys, city } do for _, skin in set do skin.cover_share, skin.blades, skin.leaves = 0, 0, 0 end end
local styles = { stone, metal, toys, city }
local since = -1 -- s since the tower broke

on("screen.frame", function(delta, time)
    local night = screen.value("Night") == 1
    local view = views[screen.value("View")] or views[1]
    local ppm, x, y = view[1], view[2], view[3]
    screen.box({ width = 3000, height = 2000, anchor = 5, color = night and "141c30" or "8fb4c8" })
    screen.ground({ x = (64 - x) * ppm, y = (y - 32) * ppm, width = 128 * ppm, height = 64 * ppm, material = 1, fill_scale = 2, relief = 1.65,
        sun_angle = 60, daylight = night and 0 or 1, light_strength = 0 })
    for _, skin in styles[screen.value("Style") + 1] or stone do screen.ground_skin(skin) end
    if night then
        for _, lamp in lamps do screen.light({ x = lamp[1], y = lamp[2], radius = 7, strength = 1.5, color = "ffa04c" }) end
    end
    screen.ground_relief({ blades = 14, leaves = 3, eye_x = x, eye_y = y, distance = 60, waterline = 4, time = time, wind = .3 })
    if screen.value("Turn") ~= 0 then screen.ground_camera({ x = x, y = y, yaw = screen.value("Turn"), pitch = 14 }) end
    if screen.value("Break") == 1 then since = math.max(since, 0) + delta end
    screen.ground_debris({ event = 1, elapsed = since, x = 73, y = 24, radius = 2.6, count = 30, lifetime = 3, smallest = .2, largest = 1.6 })
end)
