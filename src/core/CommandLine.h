#pragma once

#include <string>
#include <vector>

// Program arguments as UTF-8 (argv of main is in the ANSI code page on Windows, umlauts in names would otherwise be
// lost). Element 0 is the program name.
std::vector<std::string> utf8Arguments();
