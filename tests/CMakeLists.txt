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

# World tests: run stage on a world and check its exit status and output.
FILE( GLOB world_tests "${CMAKE_CURRENT_SOURCE_DIR}/world/*.world" )
FOREACH( world ${world_tests} )
  GET_FILENAME_COMPONENT( name ${world} NAME_WE )
  ADD_TEST( NAME world/${name}
            COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/world/run_test.sh
                    $<TARGET_FILE:stagebinary> ${world} )
  SET_TESTS_PROPERTIES( world/${name} PROPERTIES TIMEOUT 30 )
ENDFOREACH( world )

# Worldfile unit tests: one CTest per test name.
ADD_EXECUTABLE( worldfile_unit worldfile/worldfile_unit.cc )
TARGET_LINK_LIBRARIES( worldfile_unit stage )
FOREACH( test stagepath_unchanged property_lookup_per_file tuple_too_short
                non_numeric_values empty_value save_round_trip )
  ADD_TEST( NAME worldfile_unit/${test} COMMAND worldfile_unit ${test}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/worlds )
  SET_TESTS_PROPERTIES( worldfile_unit/${test} PROPERTIES TIMEOUT 30 )
ENDFOREACH( test )

# Parser fuzzer: "make worldfile_fuzz" (see the comment at the top of the file).
ADD_EXECUTABLE( worldfile_fuzz EXCLUDE_FROM_ALL worldfile/fuzz_worldfile.cc )
TARGET_LINK_LIBRARIES( worldfile_fuzz stage )

# libstage unit tests: one CTest per test name.
ADD_EXECUTABLE( model_unit libstage/model_unit.cc )
TARGET_LINK_LIBRARIES( model_unit stage )
FOREACH( test dummy_model_global_pose callback_order remove_callback_with_arg
                callback_add_remove_while_calling set_parent_null
                energy_uses_sim_interval odometry_sideways omni_goto_any_heading
                goto_speed_limits blobfinder_single_sample blobfinder_adjacent_blobs )
  ADD_TEST( NAME model_unit/${test} COMMAND model_unit ${test} )
  # colour names are looked up in assets/rgb.txt
  SET_TESTS_PROPERTIES( model_unit/${test} PROPERTIES TIMEOUT 30
                        ENVIRONMENT "STAGEPATH=${CMAKE_SOURCE_DIR}/assets" )
ENDFOREACH( test )
