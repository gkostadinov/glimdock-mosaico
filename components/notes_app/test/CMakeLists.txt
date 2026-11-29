# Host tests for the Notes app's pure parts (test_notes_model.cpp): the same
# source as the board's.
cmake_minimum_required(VERSION 3.16)
project(notes_test CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(NOTES "${CMAKE_CURRENT_LIST_DIR}/..")
set(ARDUINOJSON "${NOTES}/../../managed_components/bblanchon__arduinojson/src" CACHE PATH "")
add_executable(notes-test test_notes_model.cpp "${NOTES}/src/notes_model.cpp")
target_include_directories(notes-test PRIVATE "${NOTES}/src" "${ARDUINOJSON}")
target_compile_definitions(notes-test PRIVATE ARDUINOJSON_ENABLE_ARDUINO_STRING=0 ARDUINOJSON_ENABLE_ARDUINO_STREAM=0)
target_compile_options(notes-test PRIVATE -Wall -Wextra -Werror -O2)
enable_testing()
add_test(NAME notes COMMAND notes-test)
