# Generates a C++ translation unit embedding a binary file as an unsigned char array.
# Usage: cmake -DINPUT=<path> -DOUTPUT=<path> -DSYMBOL=<name> -P cmake/EmbedCivilSeed.cmake

if(NOT DEFINED INPUT OR NOT DEFINED OUTPUT OR NOT DEFINED SYMBOL)
  message(FATAL_ERROR "EmbedCivilSeed.cmake requires INPUT, OUTPUT, and SYMBOL")
endif()

file(READ "${INPUT}" _hex HEX)
string(LENGTH "${_hex}" _hex_len)
math(EXPR _byte_len "${_hex_len} / 2")

# Convert hex pairs to 0xNN, chunks (~64 bytes per line for fast MSVC parsing)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){32})" "\\1\n" _formatted "${_bytes}")

get_filename_component(_out_dir "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${_out_dir}")

file(WRITE "${OUTPUT}"
"// Auto-generated from ${INPUT} by cmake/EmbedCivilSeed.cmake. Do not edit.\n"
"#include <cstddef>\n"
"namespace libredwgcivil {\n"
"extern const unsigned char ${SYMBOL}[] = {\n"
"${_formatted}\n"
"};\n"
"extern const std::size_t ${SYMBOL}Size = ${_byte_len}u;\n"
"}  // namespace libredwgcivil\n"
)
