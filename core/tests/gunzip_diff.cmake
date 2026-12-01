# Compress sample files with shrinkr-cli, open them with the system gunzip,
# and compare with the originals byte for byte.
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

# Samples: empty, one byte, text, and 200 000 bytes (more than 3 stored blocks).
file(WRITE ${WORK}/empty.bin "")
file(WRITE ${WORK}/one.bin "x")
file(WRITE ${WORK}/text.txt "Shrinkr walking skeleton. The quick brown fox jumps over the lazy dog.\n")
string(REPEAT "0123456789abcdefghijklmnopqrstuvwxyz" 5556 big)
file(WRITE ${WORK}/big.txt "${big}")

foreach(name empty.bin one.bin text.txt big.txt)
  execute_process(COMMAND ${CLI} gzip ${WORK}/${name} ${WORK}/${name}.gz RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "shrinkr-cli failed on ${name}")
  endif()
  execute_process(COMMAND gunzip -c ${WORK}/${name}.gz OUTPUT_FILE ${WORK}/${name}.out RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "gunzip rejected ${name}.gz")
  endif()
  execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files ${WORK}/${name} ${WORK}/${name}.out RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "gunzip output differs for ${name}")
  endif()
endforeach()
