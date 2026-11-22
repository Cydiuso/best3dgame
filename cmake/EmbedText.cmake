# Textdatei als Zahlenliste für C++ (const char name[] = { #include "datei.inc" };), mit Null am Ende.
# Aufruf: cmake -DIN=datei -DOUT=datei.inc -P EmbedText.cmake
file(READ "${IN}" hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
file(WRITE "${OUT}" "${bytes}0\n")
