# Differential test with the reference FLAC tool (xiph flac):
#   1. `flac -t` accepts our .flac (it checks every CRC and the MD5).
#   2. `flac -d` of our file gives exactly the WAV's samples.
#   3. Our decoder reads `flac -8` output and gives exactly the WAV's samples.
#   4. Our file is at most 2 % larger than `flac -8` (no padding, no seek table).
# Test audio comes from `shrinkr-cli test-wav`, so nothing large is in git.
find_program(FLAC flac REQUIRED)
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

function(run)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    string(REPLACE ";" " " cmd "${ARGN}")
    message(FATAL_ERROR "failed: ${cmd}\n${err}")
  endif()
endfunction()

function(same a b what)
  execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files ${a} ${b} RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${what}: ${a} and ${b} differ")
  endif()
endfunction()

foreach(kind music noise silence mono8 hires24 surround short odd)
  set(w ${WORK}/${kind})
  run(${CLI} test-wav ${kind} ${w}.wav)
  run(${CLI} wav-pcm ${w}.wav ${w}.pcm)
  run(${CLI} flac ${w}.wav ${w}.flac)

  run(${FLAC} --test --silent ${w}.flac)
  run(${FLAC} --decode --silent --force --force-raw-format --endian=little --sign=signed -o ${w}.ref-decoded.pcm ${w}.flac)
  same(${w}.pcm ${w}.ref-decoded.pcm "flac -d of our ${kind}.flac")

  run(${FLAC} -8 --silent --force --no-padding --no-seektable -o ${w}.ref.flac ${w}.wav)
  run(${CLI} unflac ${w}.ref.flac ${w}.our-decoded.pcm)
  same(${w}.pcm ${w}.our-decoded.pcm "our decoder on flac -8 ${kind}.flac")

  file(SIZE ${w}.flac ours)
  file(SIZE ${w}.ref.flac ref)
  math(EXPR limit "${ref} + ${ref} / 50 + 64")
  message(STATUS "${kind}: ours ${ours} bytes, flac -8 ${ref} bytes")
  if(ours GREATER limit)
    message(FATAL_ERROR "${kind}: ours (${ours}) is more than 2 % larger than flac -8 (${ref})")
  endif()
endforeach()
