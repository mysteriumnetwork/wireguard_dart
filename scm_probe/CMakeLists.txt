cmake_minimum_required(VERSION 3.16)
project(scm_probe CXX)
set(CMAKE_CXX_STANDARD 17)
add_executable(scm_probe scm_probe.cpp)
target_compile_definitions(scm_probe PRIVATE UNICODE _UNICODE)
target_link_libraries(scm_probe PRIVATE advapi32)

# The plugin's own sources, built the way Flutter builds plugins.
add_executable(create_test create_test.cpp ../windows/service_control.cpp ../windows/connection_status.cpp
                           ../windows/connection_status_observer.cpp ../windows/utils.cpp)
target_include_directories(create_test PRIVATE ../windows
                           "${FLUTTER_ROOT}/bin/cache/artifacts/engine/windows-x64/cpp_client_wrapper/include")
target_compile_definitions(create_test PRIVATE UNICODE _UNICODE _HAS_EXCEPTIONS=0)
target_compile_options(create_test PRIVATE /EHsc)
target_link_libraries(create_test PRIVATE advapi32)
