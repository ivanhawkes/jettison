# The test_content_cooked test: the test content was cooked by the cook and the texture code as they are now built,
# by what its record names, so none of it is left from before a change to either.
file(SHA256 "${TEXTURE_CODE}" texture_code)
execute_process(COMMAND "${READELF}" -n "${COOK}" OUTPUT_VARIABLE notes COMMAND_ERROR_IS_FATAL ANY)
if(NOT notes MATCHES "Build ID: ([0-9a-f]+)")
	message(FATAL_ERROR "${COOK} has no build ID")
endif()
set(cook "${CMAKE_MATCH_1}")
file(STRINGS "${RECORD}" named REGEX "^(cook|textureCode): ")
if(NOT named STREQUAL "cook: ${cook};textureCode: ${texture_code}")
	message(FATAL_ERROR "${RECORD} is of another cook: ${named}, where this tree's is cook: ${cook};textureCode: ${texture_code}")
endif()
