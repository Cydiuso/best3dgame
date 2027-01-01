--!screen
-- Shows the castle of runes/Rules.luau from one of these places: units per metre, middle of the picture (m)
local views = { { 15, 60, 27 }, { 38, 57, 26 }, { 38, 79, 38 }, { 8, 62, 28 }, { 24, 76, 30 } }
local lamps = { { 46, 21 }, { 57, 21 }, { 66, 21.5 }, { 50.3, 29 }, { 66, 29 }, { 76, 22 }, { 76, 30 }, { 75.5, 39 } }
local since = -1 -- s since the tower broke

on("screen.frame", function(delta, time)
    local night = screen.value("Night") == 1
    local view = views[screen.value("View")] or views[1]
    local ppm, x, y = view[1], view[2], view[3]
    screen.box({ width = 3000, height = 2000, anchor = 5, color = night and "141c30" or "8fb4c8" })
    screen.ground({ x = (64 - x) * ppm, y = (y - 32) * ppm, width = 128 * ppm, height = 64 * ppm, material = 1, fill_scale = 2, relief = 1.65,
        sun_angle = 60, daylight = night and 0 or 1, light_strength = 0 })
    screen.ground_skin({ skin = 1, pattern = "courses", block_width = 1.5, block_height = 0.7, rock = 0x9a8f7c, rock_low = 0x6f675c, groove = 0x35312c, roughness = 0.5, edges = 1, cover_share = 0.35, variety = 0.5, blades = 14, leaves = 3 })
    screen.ground_skin({ skin = 2, pattern = "planks", block_width = 1.1, block_height = 0.3, rock = 0x8a5f38, rock_low = 0x5c3d24, groove = 0x21160e, roughness = 0.4, edges = 1, cover_share = 0.2, variety = 0.5 })
    screen.ground_skin({ skin = 3, pattern = "tiles", block_width = 0.55, block_height = 0.5, rock = 0x8c4a34, rock_low = 0x5e3330, groove = 0x2a1a1a, roughness = 0.5, edges = 0.8, cover_share = 0.35, variety = 0.6, blades = 8, leaves = 2 })
    screen.ground_skin({ skin = 4, pattern = "courses", block_width = 1.9, block_height = 0.95, rock = 0x7c7a66, rock_low = 0x57584c, groove = 0x2c2e26, roughness = 0.9, edges = 0.8, cover_share = 0.8, variety = 0.6, blades = 20, leaves = 5 })
    screen.ground_skin({ skin = 5, pattern = "plaster", rock = 0xc9b48c, rock_low = 0x9c8666, groove = 0x3a3028, roughness = 0.5, edges = 1, cover_share = 0, variety = 0.5 })
    if night then
        for _, lamp in lamps do screen.light({ x = lamp[1], y = lamp[2], radius = 7, strength = 1.5, color = "ffa04c" }) end
    end
    screen.ground_relief({ blades = 14, leaves = 3, eye_x = x, eye_y = y, distance = 60, waterline = 4, time = time, wind = .3 })
    if screen.value("Turn") ~= 0 then screen.ground_camera({ x = x, y = y, yaw = screen.value("Turn"), pitch = 14 }) end
    if screen.value("Break") == 1 then since = math.max(since, 0) + delta end
    screen.ground_debris({ event = 1, elapsed = since, x = 73, y = 24, radius = 2.6, count = 30, lifetime = 3, smallest = .2, largest = 1.6 })
end)
