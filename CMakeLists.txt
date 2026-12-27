cmake_minimum_required(VERSION 3.16)
project(onekvm_protocol_rdp LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(ONEKVM_EXTENSION_VERSION "0.1.3" CACHE STRING "Extension version")
set(ONEKVM_EXTENSION_ARCH "unknown" CACHE STRING "Target architecture")
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)
pkg_check_modules(RDP REQUIRED IMPORTED_TARGET freerdp3 freerdp-server3 winpr3)
pkg_check_modules(JSON REQUIRED IMPORTED_TARGET json-c)
add_executable(onekvm-protocol-rdp src/main.cpp src/config.cpp src/server.cpp src/auth.cpp src/camera.cpp
  src/protocol_ipc.cpp src/admin_hid.cpp src/input.cpp src/input_dispatch.cpp src/tls.cpp
  src/transport_batch.cpp)
target_compile_options(onekvm-protocol-rdp PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(onekvm-protocol-rdp PRIVATE PkgConfig::RDP PkgConfig::JSON
  OpenSSL::SSL OpenSSL::Crypto Threads::Threads)
set(ONEKVM_RDP_RUNTIME "" CACHE PATH "Directory containing the private RDP runtime")
if(ONEKVM_RDP_RUNTIME)
  set_target_properties(onekvm-protocol-rdp PROPERTIES INSTALL_RPATH "$ORIGIN/../runtime")
  # OE splits debug symbols from executable files in private directories.
  install(PROGRAMS
    "${ONEKVM_RDP_RUNTIME}/libfreerdp-server3.so.3"
    "${ONEKVM_RDP_RUNTIME}/libfreerdp3.so.3"
    "${ONEKVM_RDP_RUNTIME}/libwinpr3.so.3"
    "${ONEKVM_RDP_RUNTIME}/liburiparser.so.1"
    DESTINATION runtime)
  install(FILES
    "${ONEKVM_RDP_RUNTIME}/FreeRDP-LICENSE"
    "${ONEKVM_RDP_RUNTIME}/uriparser-LICENSE"
    DESTINATION runtime)
endif()
set(VERSION ${ONEKVM_EXTENSION_VERSION})
set(ARCH ${ONEKVM_EXTENSION_ARCH})
configure_file(manifest.json.in manifest.json @ONLY)
install(TARGETS onekvm-protocol-rdp RUNTIME DESTINATION bin)
install(FILES web/page.json DESTINATION web)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/manifest.json LICENSE NOTICE DESTINATION .)
option(ONEKVM_BUILD_TESTS "Build protocol tests" OFF)
if(ONEKVM_BUILD_TESTS)
  enable_testing()
  add_executable(rdp-tests tests/protocol_test.cpp src/config.cpp src/input.cpp src/auth.cpp)
  target_include_directories(rdp-tests PRIVATE src)
  target_link_libraries(rdp-tests PRIVATE PkgConfig::JSON PkgConfig::RDP OpenSSL::Crypto)
  target_compile_options(rdp-tests PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
  add_test(NAME rdp-tests COMMAND rdp-tests)
  add_executable(rdp-input-tests tests/input_dispatch_test.cpp src/input_dispatch.cpp)
  target_include_directories(rdp-input-tests PRIVATE src)
  target_link_libraries(rdp-input-tests PRIVATE Threads::Threads)
  target_compile_options(rdp-input-tests PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
  add_test(NAME rdp-input-tests COMMAND rdp-input-tests)
  add_executable(rdp-transport-tests tests/transport_batch_test.cpp src/transport_batch.cpp)
  target_include_directories(rdp-transport-tests PRIVATE src)
  target_link_libraries(rdp-transport-tests PRIVATE PkgConfig::RDP Threads::Threads)
  target_compile_options(rdp-transport-tests PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
  add_test(NAME rdp-transport-tests COMMAND rdp-transport-tests)
  add_executable(rdp-camera-tests tests/camera_bridge_test.cpp src/camera.cpp src/protocol_ipc.cpp)
  target_include_directories(rdp-camera-tests PRIVATE src)
  target_link_libraries(rdp-camera-tests PRIVATE PkgConfig::RDP PkgConfig::JSON Threads::Threads)
  target_compile_options(rdp-camera-tests PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
  add_test(NAME rdp-camera-tests COMMAND rdp-camera-tests)
endif()
