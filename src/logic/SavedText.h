#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>

// Saving the text files of a project (logic/Project.h: project.txt, templates.txt, runes, scripts, languages) so that only
// the lines of what was changed are written anew: comments, blank lines, the order, the spelling (quotes, the number of an
// option instead of its key, values left out because they are the standard) and the line ends of a file stay. A diff then
// shows at once what was changed.
//
// The program knows only what a file says, not how. So the files are compared in the form the program would write itself:
//   base   what the files on the disk say, read and written again
//   mine   what is to be saved
// Where both are the same the file stays as it is. What differs is carried over line by line: a line has a key (a property:
// its template and its name) by which it is found in the file, however it is written there. Then the proof: the result is read
// again and has to say exactly what is to be saved. If it does not after a few rounds, or if a file cannot be read, that file
// is written in the form of the program, comments and all replaced - no value is ever lost for the sake of a small diff.

using TextFiles = std::map<std::string, std::string>; // path below the folder ("runes/Rules.rune"), its text

// The files of `mine` as they are to be written. onDisk: what is there now (not all of them need to be). reread: these files
// read and written again by the program; nothing if they cannot be read
TextFiles keepWritten(const TextFiles& onDisk, const TextFiles& mine,
                      const std::function<std::optional<TextFiles>(const TextFiles&)>& reread);
