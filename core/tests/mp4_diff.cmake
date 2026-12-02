# Differential test with FFmpeg for our MP4 reader and fast-start muxer.
# FFmpeg makes small test files (moov at the end, as most cameras and
# encoders write it). We remux each one (all tracks copied, moov moved to the
# front), then check with FFmpeg that:
#   1. the output decodes with no errors,
#   2. every video and audio frame is the same as in the input (framemd5),
#   3. moov now comes before mdat.
find_program(FFMPEG ffmpeg REQUIRED)
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

function(run)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    string(REPLACE ";" " " cmd "${ARGN}")
    message(FATAL_ERROR "failed: ${cmd}\n${out}\n${err}")
  endif()
  set(run_out "${out}" PARENT_SCOPE)
  set(run_err "${err}" PARENT_SCOPE)
endfunction()

set(V -f lavfi -i testsrc2=size=320x240:rate=30:duration=3)
set(A -f lavfi -i sine=frequency=440:duration=3:sample_rate=48000)
# Each case: FFmpeg arguments, and the streams to compare.
set(args_bframes_aac ${V} ${A} -c:v libx264 -bf 2 -g 30 -c:a aac -ac 2)
set(streams_bframes_aac v a)
set(args_baseline_video_only ${V} -c:v libx264 -profile:v baseline -g 15)
set(streams_baseline_video_only v)
set(args_aac_m4a ${A} -c:a aac -b:a 64k)
set(streams_aac_m4a a)
set(args_opus_in_mp4 ${A} -c:a libopus -b:a 48k)
set(streams_opus_in_mp4 a)

foreach(name bframes_aac baseline_video_only aac_m4a opus_in_mp4)
  set(args ${args_${name}})
  set(streams ${streams_${name}})
  set(in ${WORK}/${name}.mp4)
  set(out ${WORK}/${name}.fast.mp4)
  run(${FFMPEG} -v error -y ${args} ${in})
  run(${CLI} remux ${in} ${out})
  run(${CLI} mp4-info ${out} -)
  string(REGEX MATCH "moov at ([0-9]+)" _ "${run_out}")
  if(NOT CMAKE_MATCH_1 OR CMAKE_MATCH_1 GREATER 64)
    message(FATAL_ERROR "${name}: moov is not at the front (${run_out})")
  endif()

  run(${FFMPEG} -v error -i ${out} -f null -)
  if(NOT run_err STREQUAL "")
    message(FATAL_ERROR "${name}: ffmpeg reported errors on our file:\n${run_err}")
  endif()
  foreach(s IN LISTS streams)
    run(${FFMPEG} -v error -i ${in} -map 0:${s} -f framemd5 -)
    string(REGEX REPLACE "#[^\n]*\n" "" want "${run_out}")
    run(${FFMPEG} -v error -i ${out} -map 0:${s} -f framemd5 -)
    string(REGEX REPLACE "#[^\n]*\n" "" got "${run_out}")
    if(NOT want STREQUAL got OR want STREQUAL "")
      message(FATAL_ERROR "${name}: stream ${s} frames differ after remux")
    endif()
  endforeach()
  message(STATUS "${name}: frames match, moov first")
endforeach()
