-- Says into the log what the rules read of the template: when they need it, a copy made at the top, and a copy that is
-- taken again in the event
local copy, own = template.property("Drill", "damage"), template.property("Drill", "damage")

local function say(when)
    print(when, "now", template.property("Drill", "damage"), "copy", copy, "own", own, template.text("Drill", "label"),
        "next", template.property(template.link("Drill", "next"), "damage"))
end

on("match_start", function() say("start") end)

on("templates_changed", function()
    own = template.property("Drill", "damage")
    say("changed")
end)
