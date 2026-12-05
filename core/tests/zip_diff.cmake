# Differential test for ZIP, both ways:
# 1. shrinkr-cli zip / zip-max: Info-ZIP `unzip -t` accepts the archive and
#    Python's zipfile extracts the same bytes.
# 2. Python's zipfile writes archives (DEFLATE and stored): our reader
#    (shrinkr-cli unzip) extracts the same bytes.
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/in)

file(WRITE ${WORK}/in/empty.bin "")
file(WRITE ${WORK}/in/text.txt "Shrinkr ZIP. The quick brown fox jumps over the lazy dog.\n")
string(REPEAT "0123456789abcdefghijklmnopqrstuvwxyz" 5556 big)
file(WRITE ${WORK}/in/big.txt "${big}")
string(RANDOM LENGTH 40000 RANDOM_SEED 7 noise)
file(WRITE ${WORK}/in/noise.txt "${noise}")
set(names empty.bin text.txt big.txt noise.txt)
set(inputs "")
foreach(name ${names})
  list(APPEND inputs ${WORK}/in/${name})
endforeach()

function(run)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "failed: ${ARGN}\n${out}${err}")
  endif()
endfunction()

function(same_files dir)
  foreach(name ${names})
    execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files ${WORK}/in/${name} ${dir}/${name} RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
      message(FATAL_ERROR "${dir}/${name} differs from the original")
    endif()
  endforeach()
endfunction()

foreach(mode zip zip-max)
  run(${CLI} ${mode} ${WORK}/ours-${mode}.zip ${inputs})
  run(unzip -t ${WORK}/ours-${mode}.zip)
  file(MAKE_DIRECTORY ${WORK}/py-${mode})
  run(${PYTHON} ${HELPER} extract ${WORK}/ours-${mode}.zip ${WORK}/py-${mode})
  same_files(${WORK}/py-${mode})
endforeach()

foreach(method deflate store)
  run(${PYTHON} ${HELPER} make ${method} ${WORK}/py-${method}.zip ${inputs})
  file(MAKE_DIRECTORY ${WORK}/ours-${method})
  run(${CLI} unzip ${WORK}/py-${method}.zip ${WORK}/ours-${method})
  same_files(${WORK}/ours-${method})
endforeach()
