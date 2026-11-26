function(compile_fixture name source)
    set(directory "${WORK_DIR}/${name}")
    file(MAKE_DIRECTORY "${directory}")
    set(source_file "${directory}/${name}.txt")
    file(WRITE "${source_file}" "${source}")
    set(assembly "${directory}/${name}.hlib")
    file(REMOVE "${assembly}")
    execute_process(COMMAND "${COMPILER}" -o "${assembly}" --entry-point main
        --option Inliner.InlineExtern=false "${source_file}"
        WORKING_DIRECTORY "${directory}"
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 15)
    if(NOT status STREQUAL "0" OR NOT EXISTS "${assembly}")
        message(FATAL_ERROR "Compilation failed (${status})\n${output}\n${error}")
    endif()
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

function(check_result argument expected)
    execute_process(COMMAND "${INTERPRETER}" "${assembly}" "${argument}"
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error
        OUTPUT_STRIP_TRAILING_WHITESPACE TIMEOUT 10)
    if(NOT status STREQUAL "0" OR NOT output STREQUAL expected)
        message(FATAL_ERROR "Entry point (${argument}): expected ${expected}, got '${output}' (${status})\n${error}")
    endif()
endfunction()

compile_fixture(branch [=[
namespace Test
{
    float main(float x)
    {
        if (x > 3) { return x * 3; }
        return x * 2;
    }
}
]=])
check_result(2 4)
check_result(5 15)

compile_fixture(call [=[
namespace Test
{
    int main(int n)
    {
        if (n <= 1) { return 1; }
        return n * main(n - 1);
    }
}
]=])
check_result(5 120)

execute_process(COMMAND "${COMPILER}" --help
    RESULT_VARIABLE status OUTPUT_VARIABLE help TIMEOUT 10)
if(NOT status STREQUAL "0" OR NOT help MATCHES "Inliner[.]InlineExtern=<true[|]false>")
    message(FATAL_ERROR "Compiler help did not list the registered option and its type.\n${help}")
endif()

foreach(option IN ITEMS "Inliner.InlineExtren=true" "Inliner.InlineExtern=maybe")
    execute_process(COMMAND "${COMPILER}" --option "${option}"
        RESULT_VARIABLE status ERROR_VARIABLE error TIMEOUT 10)
    if(NOT status STREQUAL "2" OR NOT error MATCHES "(Unknown compiler option|Invalid value)")
        message(FATAL_ERROR "Expected an option validation error for '${option}' (${status})\n${error}")
    endif()
endforeach()
