#pragma once

#include <string>
#include <vector>

// Argumente des Programms als UTF-8 (argv von main ist unter Windows in der ANSI-Codepage,
// Umlaute in Namen gingen sonst verloren). Element 0 ist der Programmname.
std::vector<std::string> utf8Arguments();
