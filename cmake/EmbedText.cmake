# Text file as a list of numbers for C++ (const char name[] = { #include "file.inc" };), with a null at the end.
# Usage: cmake -DIN=file -DOUT=file.inc -P EmbedText.cmake
file(READ "${IN}" hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
file(WRITE "${OUT}" "${bytes}0\n")
