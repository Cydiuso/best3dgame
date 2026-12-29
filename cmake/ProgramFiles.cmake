# What the programs read beside themselves, into the folder OUT of a build (target program_files, at every build): the
# standard pictures of the ground, the examples, the licences and further languages. A folder that is only a copy is made
# the same as its source: a file that is gone there goes here too, otherwise an exported game would carry it along.
# Usage: cmake -DASSETS=.../assets -DOUT=... -P ProgramFiles.cmake
function(mirror from to)
  file(GLOB_RECURSE there RELATIVE "${OUT}/${to}" "${OUT}/${to}/*")
  foreach(file IN LISTS there)
    if(NOT EXISTS "${ASSETS}/${from}/${file}")
      file(REMOVE "${OUT}/${to}/${file}")
      get_filename_component(folder "${OUT}/${to}/${file}" DIRECTORY)
      file(GLOB rest "${folder}/*")
      if(NOT rest)
        file(REMOVE_RECURSE "${folder}")
      endif()
    endif()
  endforeach()
  file(COPY "${ASSETS}/${from}/" DESTINATION "${OUT}/${to}") # (only what is newer)
endfunction()

mirror(terrain textures/terrain)
mirror(projects examples)
mirror(licences licences)

# German is part of the programs; a file of that name here would replace it. Others may lie here already
file(REMOVE "${OUT}/lang/de.txt")
file(GLOB languages "${ASSETS}/lang/*.txt")
list(REMOVE_ITEM languages "${ASSETS}/lang/de.txt")
if(languages)
  file(COPY ${languages} DESTINATION "${OUT}/lang")
endif()

# (what earlier builds put here: the engine has no models of its own any more)
file(REMOVE_RECURSE "${OUT}/models/bed" "${OUT}/models/bett")
