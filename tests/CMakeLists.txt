# World file parser tests: run with "make test" or "ctest".
FILE( GLOB worldfile_tests "${CMAKE_CURRENT_SOURCE_DIR}/worldfile/*.world" )
FOREACH( world ${worldfile_tests} )
  GET_FILENAME_COMPONENT( name ${world} NAME_WE )
  ADD_TEST( NAME worldfile/${name}
            COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/worldfile/run_test.sh
                    $<TARGET_FILE:stagebinary> ${world} )
  # a hang is a failure, not a stuck test run
  SET_TESTS_PROPERTIES( worldfile/${name} PROPERTIES TIMEOUT 30 )
ENDFOREACH( world )

# Parser fuzzer: "make worldfile_fuzz" (see the comment at the top of the file).
ADD_EXECUTABLE( worldfile_fuzz EXCLUDE_FROM_ALL worldfile/fuzz_worldfile.cc )
TARGET_LINK_LIBRARIES( worldfile_fuzz stage )
