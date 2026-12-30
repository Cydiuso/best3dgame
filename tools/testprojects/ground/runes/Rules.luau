-- Does one thing at a time, so that a test can look at each: API "variable Do N", where the last digit of N says which
-- thing. The same N again does nothing (a tool that got no answer asks once more)
var "Do"     { value = 0 }
var "A"      { value = 0 }
var "B"      { value = 0 }
var "C"      { value = 0 }
var "Result" { value = 0 }
var "Frame"  { value = 0 }
var "Done"   { value = 0 }

local function number(truth) return truth and 1 or 0 end

local things = {
    function() Result = match.stamp_picture(A, B, 4, 4, C) end,
    function() Result = match.stamp_ground(A, B, C, C, true) end,
    function() Result = match.carve_ground(vector.create(A, B, 0), C) end,
    function() Result = number(match.keep_ground(A)) end,
    function() Result = number(match.show_ground(A)) end,
    function() match.forget_ground(A) end,
    function() Result = number(match.has_ground(A)) end,
    function()
        local removed, frame = match.remove_picture(A, B)
        Result, Frame = number(removed), frame
    end,
    function() Result = match.loosen_ground(A, B) end, -- what comes loose falls with C metres per second until it lies on something
}

on("match_start", function() flow.start_timer("Look", .05, true) end)
on("player_joined", function() flow.start_timer("Look", .05, true) end) -- (a match that is continued has no timers yet)

on("timer", { name = "Look" }, function()
    for n = 1, 24 do
        if match.ground_piece(n) then
            local _, _, blocked = match.move_ground_piece(n, 0, -C * .05)
            if blocked then match.set_ground_piece(n, true) end
        end
    end
    if Do == Done then return end
    things[Do % 10]()
    Done = Do
end)
