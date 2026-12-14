# A file as a string literal for C++ (const char name[] = { #include "file.inc" };): one "\xHH" per byte, so any
# file fits, also an image with zero bytes; the literal brings the null at the end, sizeof counts it like before.
# Why a string and not a list of numbers ("0x41,0x42,..."): the optimizer of MSVC needs minutes for a list of a few
# hundred thousand numbers (assets/lang/de.txt: about 150 s in Release), a string of the same bytes takes a second.
# Pieces of 4000 bytes, one per line: MSVC allows at most 16380 characters in one literal before adjacent ones are joined.
# Usage: cmake -DIN=file -DOUT=file.inc -P EmbedText.cmake
file(READ "${IN}" hex HEX)
string(LENGTH "${hex}" length)
set(pieceHex 8000) # two hex digits per byte
set(text "")
set(at 0)
while(at LESS length)
  string(SUBSTRING "${hex}" ${at} ${pieceHex} piece)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "\\\\x\\1" piece "${piece}")
  string(APPEND text "\"${piece}\"\n")
  math(EXPR at "${at} + ${pieceHex}")
endwhile()
if(text STREQUAL "")
  set(text "\"\"\n")
endif()
file(WRITE "${OUT}" "${text}")
