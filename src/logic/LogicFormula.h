#pragma once

// The node "Formula" (math.formula): one line of arithmetic and comparisons in place of a tree of math nodes, e.g.
// "a*a + b*b", "clamp(a - 2, 0, b)" or "a > 0 and not b". Its inputs are the single letters a..z it uses (pins of the
// node in alphabetical order); the text is LogicNode::param. The compiler turns it into the same steps the math nodes
// would be (LogicProgram.cpp emitFormula), so a formula costs no more than the nodes it replaces.
//
// Grammar, loosest first: or (also ||), and (&&), not (!), comparisons < > <= >= == != (also = and <>), + -, * / %,
// unary -, ^ (power, right to left), then numbers (1.5, 2e-3), letters, true, false, (...) and the functions
// min max abs floor ceil round sqrt sin cos (degrees) clamp(x, from, to) lerp(a, b, share) pow(a, b) and
// if(condition, then, otherwise). Divided by 0 and the remainder by 0 give 0, as with the math nodes.
// A letter is a truth where the formula uses it as one (and, or, not, the condition of if), otherwise a number; the
// result is a truth when the formula is a comparison, and, or or not.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logic/LogicNodes.h"

struct Formula {
    // One step: a number, an input, or an operation on earlier steps (children always come before their parent)
    struct Term {
        enum class Kind : uint8_t { Number, Input, Op };
        Kind    kind = Kind::Number;
        LogicOp op = LogicOp::Move;
        double  value = 0;              // Number
        int     input = 0;              // Input: index into letters
        int     args[3] = {-1, -1, -1}; // Op: the terms it reads
        int     count = 0;              // Op: how many
        PinType type = PinType::Number; // what it gives: a number or a truth
    };
    std::vector<Term>    terms;
    int                  root = -1;
    std::vector<char>    letters; // the inputs, alphabetical ('a'..'z')
    std::vector<PinType> types;   // of each input: number or truth
    PinType              type = PinType::Number;
    std::string          error;   // empty: fine; otherwise packed text (shown with trText)
};

Formula parseFormula(std::string_view text);

// The pins of a node "Formula" with this text (keys and names are static texts, safe to keep)
std::vector<PinDef> formulaInputs(std::string_view text);
std::vector<PinDef> formulaOutputs(std::string_view text);
