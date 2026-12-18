# Ninja's tool mode reads the graph without running any build commands.
execute_process(COMMAND "${ninja}" -t commands "${target}"
    OUTPUT_FILE "${output}" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${metadata}" facts)
string(JSON runner GET "${facts}" runner)
file(SHA256 "${runner}" binaryHash)
file(SHA256 "${output}" commandsHash)
string(JSON facts SET "${facts}" commandsHash "\"${commandsHash}\"")
string(JSON source GET "${facts}" flowUiSource)
execute_process(COMMAND git -C "${source}" rev-parse --verify HEAD
    RESULT_VARIABLE status OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(status EQUAL 0 AND revision MATCHES "^[0-9a-f]+$")
    string(JSON facts SET "${facts}" sourceRevision "\"${revision}\"")
else()
    string(JSON facts SET "${facts}" sourceRevision null)
endif()
string(JSON facts SET "${facts}" binaryHash "\"${binaryHash}\"")
file(WRITE "${record}.tmp" "${facts}\n")
file(RENAME "${record}.tmp" "${record}")
