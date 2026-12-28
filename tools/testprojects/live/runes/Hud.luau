--!screen pointer
-- Left what is read for every picture, right a copy made at the top
local first = template.property("Drill", "damage")
local changes = 0

on("screen.templates_changed", function() changes += 1 end)

on("screen.frame", function()
    for i = 1, template.count("tool") do
        local tool = template.number("tool", i)
        local y = 60 + 90 * i
        screen.box({ x = 40, y = y, width = 6 * template.property(tool, "damage"), height = 40, color = template.text(tool, "color") })
        screen.image({ image = template.text(tool, "picture"), x = 660, y = y, width = 40, height = 40, anchor = 7 })
        screen.text({ text = template.text(tool), x = 40, y = y - 30 })
        screen.text({ text = template.text(tool, "label"), x = 200, y = y - 30 })
        screen.text({ text = "{}", number = template.property(tool, "damage"), x = 400, y = y - 30 })
    end
    screen.text({ text = "copy of the first: {}", number = first, x = 40, y = 380 })
    screen.text({ text = "changes: {}", number = changes, x = 40, y = 420 })
end)
